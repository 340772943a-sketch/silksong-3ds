#!/usr/bin/env python3
"""Convert a Hollow Knight: Silksong scene bundle into native HK3DS .room + HKL2 .lyr files.

Usage:
    python3 ss_build_room.py <scene_id> <out_rooms_dir>
Example:
    python3 ss_build_room.py tut_01 <out_rooms_dir>
"""
import json
import math
import os
import re
import struct
import sys
import warnings
import zlib

import numpy as np
from PIL import Image, ImageFilter
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import grade as HK_GRADE
import UnityPy

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import texpack

warnings.filterwarnings('ignore')

SS_DATA = os.path.join(os.environ.get("SS_GAME_DIR", ""), "Hollow Knight Silksong_Data")
AA_DIR = os.path.join(SS_DATA, 'StreamingAssets/aa/StandaloneWindows64')
SCENES_DIR = os.path.join(AA_DIR, 'scenes_scenes_scenes')
WORK = os.environ.get("SS_WORK_DIR", os.path.join(os.getcwd(), "ss3ds_work"))

TILE = 128
S_PPU = 16  # baked px per world unit (matches HK3DS PPU=16)

# (name, parallax_F, z_lo, z_hi, front_flag)
# Note: in Unity HK/Silksong, +Z is INTO screen (background), -Z is OUT (foreground)
LAYER_DEFS = [
    ('far_bg',  0.30,  10.0,  1e9, 0),
    ('mid_bg',  0.60,   3.0, 10.0, 0),
    ('near_bg', 0.85,   0.4,  3.0, 0),
    ('main',    1.00,  -1.5,  0.4, 0),
    ('front',   1.18,  -5.5,  -1.5, 1),
]


def detect_unity_version():
    gg = open(os.path.join(SS_DATA, 'globalgamemanagers'), 'rb').read(128)
    m = re.search(rb'([0-9]{4}\.[0-9]+\.[0-9]+[a-z0-9]+|6000\.[0-9]+\.[0-9]+[a-z0-9]+)', gg)
    ver = m.group(1).decode() if m else '6000.0.61f1'
    UnityPy.config.FALLBACK_UNITY_VERSION = ver
    return ver


class AssetCache:
    def __init__(self, cab_map):
        self.cab_map = cab_map
        self.envs = {}       # bundle_rel -> env
        self.cab_obj = {}    # (cab_name, path_id) -> obj
        self.sprite_img = {} # (bundle_rel, path_id) -> (PIL.Image RGBA, ppu, pivot_x, pivot_y) or None

    def _load_bundle(self, rel):
        if rel in self.envs:
            return self.envs[rel]
        full = os.path.join(AA_DIR, rel)
        if not os.path.exists(full):
            self.envs[rel] = None
            return None
        try:
            env = UnityPy.load(full)
        except Exception as e:
            print(f'  warn load {rel}: {e}')
            self.envs[rel] = None
            return None
        self.envs[rel] = env
        # Index objects by (cab_name, path_id)
        for f in env.files.values():
            if hasattr(f, 'files'):
                for sn, ssf in f.files.items():
                    if sn.startswith('CAB-') and hasattr(ssf, 'objects'):
                        for pid, obj in ssf.objects.items():
                            self.cab_obj[(sn, pid)] = (rel, obj)
        return env

    def resolve_sprite(self, assets_file, pptr):
        fid = pptr.get('m_FileID', 0)
        pid = pptr.get('m_PathID', 0)
        if not pid or fid <= 0:
            return None
        exts = assets_file.externals
        if fid > len(exts):
            return None
        m = re.search(r'(CAB-[0-9a-f]{32})', exts[fid - 1].path)
        if not m:
            return None
        cab = m.group(1)
        rel = self.cab_map.get(cab)
        if not rel:
            return None
        key = (cab, pid)
        if key in self.sprite_img:
            return self.sprite_img[key]
        self._load_bundle(rel)
        hit = self.cab_obj.get((cab, pid))
        if not hit:
            self.sprite_img[key] = None
            return None
        _, obj = hit
        if obj.type.name != 'Sprite':
            self.sprite_img[key] = None
            return None
        try:
            sp = obj.read()
            im = sp.image.convert('RGBA')
            ppu = float(getattr(sp, 'm_PixelsToUnits', 100.0) or 100.0)
            piv = getattr(sp, 'm_Pivot', None)
            px = float(piv.x) if piv is not None else 0.5
            py = float(piv.y) if piv is not None else 0.5
            val = (im, ppu, px, py)
        except Exception:
            val = None
        self.sprite_img[key] = val
        return val


def quat_to_z_deg(q):
    # Approximate rotation around Z axis for 2D sprites
    x, y, z, w = q['x'], q['y'], q['z'], q['w']
    siny = 2.0 * (w * z + x * y)
    cosy = 1.0 - 2.0 * (y * y + z * z)
    return math.degrees(math.atan2(siny, cosy))


def build_room(scene_id, out_dir):
    detect_unity_version()
    os.makedirs(out_dir, exist_ok=True)
    cab_map = json.load(open(os.path.join(WORK, 'cab_index.json')))
    cache = AssetCache(cab_map)

    scene_path = os.path.join(SCENES_DIR, f'{scene_id}.bundle')
    print(f'Loading scene: {scene_path}')
    env = UnityPy.load(scene_path)

    # Index objects by (assets_file_id, path_id) using object id of assets_file
    go_tf = {}
    tf_map = {}
    go_active = {}
    go_name = {}
    for o in env.objects:
        if o.type.name == 'Transform':
            d = o.read_typetree()
            tf_map[o.path_id] = d
            go_tf[d['m_GameObject']['m_PathID']] = o.path_id
        elif o.type.name == 'GameObject':
            d = o.read_typetree()
            go_active[o.path_id] = bool(d.get('m_IsActive', 1))
            go_name[o.path_id] = d.get('m_Name', '')

    FORCE_ACTIVE_CONTAINERS = {"Normal World"}
    active_cache = {}
    def is_go_active(go_id):
        if go_id in active_cache:
            return active_cache[go_id]
        if go_name.get(go_id, '') in FORCE_ACTIVE_CONTAINERS:
            active_cache[go_id] = True
            return True
        if not go_active.get(go_id, False):
            active_cache[go_id] = False
            return False
        tid = go_tf.get(go_id, 0)
        d = tf_map.get(tid)
        if not d:
            active_cache[go_id] = True
            return True
        fp = d.get('m_Father', {}).get('m_PathID', 0)
        if not fp:
            active_cache[go_id] = True
            return True
        res = is_go_active(tf_map[fp]['m_GameObject']['m_PathID'])
        active_cache[go_id] = res
        return res

    world_cache = {}
    def get_world(tid):
        if tid in world_cache:
            return world_cache[tid]
        d = tf_map.get(tid)
        if not d:
            return (0.0, 0.0, 0.0, 1.0, 1.0, 0.0)
        lp = d['m_LocalPosition']
        ls = d['m_LocalScale']
        rot = quat_to_z_deg(d['m_LocalRotation'])
        x, y, z = lp['x'], lp['y'], lp['z']
        sx, sy = ls['x'], ls['y']
        fp = d.get('m_Father', {}).get('m_PathID', 0)
        if fp:
            px, py, pz, psx, psy, prot = get_world(fp)
            rad = math.radians(prot)
            ca, sa = math.cos(rad), math.sin(rad)
            rx = x * psx
            ry = y * psy
            x = px + rx * ca - ry * sa
            y = py + rx * sa + ry * ca
            z = pz + z
            sx *= psx
            sy *= psy
            rot += prot
        res = (x, y, z, sx, sy, rot)
        world_cache[tid] = res
        return res

    # Find spawn marker & room dimensions from TileMap
    spawnx, spawny = 48.0, 7.0
    rw, rh = 120, 120
    solid = np.zeros((rh, rw), dtype=np.uint8)
    for go_id, nm in go_name.items():
        if nm == 'Death Respawn Marker Init':
            x, y, z, sx, sy, rot = get_world(go_tf.get(go_id, 0))
            spawnx, spawny = float(x), float(y)

    # Extract TileMap solid grid
    tm_found = False
    for o in env.objects:
        if o.type.name == 'MonoBehaviour':
            try:
                d = o.read_typetree()
            except Exception:
                continue
            if 'layers' in d and 'width' in d and 'height' in d and 'partitionSizeX' in d:
                rw = int(d['width'])
                rh = int(d['height'])
                div_x = int(d['partitionSizeX'])
                div_y = int(d['partitionSizeY'])
                solid = np.zeros((rh, rw), dtype=np.uint8)
                lyr = d['layers'][0]
                ncols = int(lyr.get('numColumns', (rw + div_x - 1) // div_x))
                nrows = int(lyr.get('numRows', (rh + div_y - 1) // div_y))
                chunks = lyr.get('spriteChannel', {}).get('chunks', [])
                for cy in range(nrows):
                    for cx in range(ncols):
                        ci = cy * ncols + cx
                        if ci >= len(chunks):
                            continue
                        sids = chunks[ci].get('spriteIds', [])
                        for ly in range(div_y):
                            gy = cy * div_y + ly
                            if gy >= rh:
                                continue
                            for lx in range(div_x):
                                gx = cx * div_x + lx
                                if gx >= rw:
                                    continue
                                idx = ly * div_x + lx
                                if idx < len(sids) and sids[idx] >= 0:
                                    solid[gy, gx] = 1
                tm_found = True
                print(f'TileMap: {rw}x{rh}, solid tiles: {int(solid.sum())}, div={div_x}x{div_y}')
                break

    if not tm_found:
        print('WARNING: TileMap not found, falling back to BoxCollider2D solids')

    # Also add BoxCollider2Ds on static terrain layer (skip triggers)
    bc_added = 0
    for o in env.objects:
        if o.type.name == 'BoxCollider2D':
            d = o.read_typetree()
            if d.get('m_IsTrigger', 0) or not d.get('m_Enabled', 1):
                continue
            go_id = d['m_GameObject']['m_PathID']
            if not is_go_active(go_id):
                continue
            tid = go_tf.get(go_id, 0)
            wx, wy, wz, sx, sy, rot = get_world(tid)
            sz = d.get('m_Size', {'x': 0, 'y': 0})
            off = d.get('m_Offset', {'x': 0, 'y': 0})
            bw = abs(sz['x'] * sx)
            bh = abs(sz['y'] * sy)
            # Only bake reasonable solid platforms/walls if not huge bounds
            if bw > 0.2 and bh > 0.2 and bw < 60 and bh < 60:
                cx = wx + off['x'] * sx
                cy = wy + off['y'] * sy
                x0 = max(0, int(math.floor(cx - bw / 2)))
                x1 = min(rw - 1, int(math.floor(cx + bw / 2)))
                y0 = max(0, int(math.floor(cy - bh / 2)))
                y1 = min(rh - 1, int(math.floor(cy + bh / 2)))
                if not tm_found:
                    solid[y0:y1 + 1, x0:x1 + 1] = 1
                    bc_added += 1

    print(f'Spawn: ({spawnx:.2f}, {spawny:.2f}), room size: {rw}x{rh}, extra boxes: {bc_added}')

    # Write ASCII collision check around spawn
    sx_i, sy_i = int(round(spawnx)), int(round(spawny))
    print('Collision check around spawn (+=solid, H=spawn):')
    for y in range(min(rh - 1, sy_i + 8), max(-1, sy_i - 8), -1):
        row = []
        for x in range(max(0, sx_i - 20), min(rw, sx_i + 21)):
            if x == sx_i and y == sy_i:
                row.append('H')
            else:
                row.append('#' if solid[y, x] else '.')
        print(f'  y={y:3d} ' + ''.join(row))

    # Write .room (HK3DS v3 format)
    # Header: "HKRM"(4) + ver(u16=3) + w(u16) + h(u16) + nents(u16) + spawnx(f) + spawny(f)
    #         + music(32) + ambience(32) + title(32) + subtitle(32) + res(u16=1) + pad(u16=0)
    #         + solid bitmap (rowb * h, bottom-up)
    # Bit-packed solid bitmap (exact match to main.c room_solid: idx = y * w + x)
    solid_bytes = bytearray((rw * rh + 7) // 8)
    for y in range(rh):
        for x in range(rw):
            if solid[y, x]:
                idx = y * rw + x
                solid_bytes[idx >> 3] |= (1 << (idx & 7))

    def pad32(s):
        b = s.encode('utf-8')[:31]
        return b + b'\x00' * (32 - len(b))

    room_path = os.path.join(out_dir, f'{scene_id}.room')
    with open(room_path, 'wb') as f:
        f.write(b'HKRM')
        f.write(struct.pack('<HHHHff', 3, rw, rh, 0, spawnx, spawny))
        f.write(pad32(''))
        f.write(pad32(''))
        f.write(pad32('Moss Grotto'))
        f.write(pad32(''))
        f.write(struct.pack('<HH', 1, 0))
        f.write(solid_bytes)
    print(f'Wrote {room_path} ({os.path.getsize(room_path)} bytes)')

    # Extract official Unity ColorCorrectionCurves (red/green/blue Hermite curves + saturation) — exact hk3ds grade.py method!
    scene_grade = None
    for o in env.objects:
        if o.type.name == 'MonoBehaviour':
            try:
                md = o.read_typetree()
                if 'redChannel' in md and 'saturation' in md:
                    sat = float(md['saturation'])
                    if not md.get('ignorePlatformSaturationModifiers', 0):
                        sat += 0.17
                    curves = []
                    for ch in ('redChannel', 'greenChannel', 'blueChannel'):
                        ks = [(float(k['time']), float(k['value']), float(k['inSlope']), float(k['outSlope']))
                              for k in md[ch]['m_Curve']]
                        curves.append(ks)
                    scene_grade = (sat, curves)
                    print(f'Extracted official ColorCorrectionCurves: sat={sat:.2f} keys={[len(c) for c in curves]}')
                    break
            except Exception:
                pass

    # Gather SpriteRenderers for baking (skip opening faders / scene border / secret masks / water_fog shaders)
    SKIP_KW = ('sceneborder', 'feathered edge', 'black_fader', 'black_solid', 'remasker', 'soft_masker', 'water_fog', 'fader', 'vignette', 'msk_', 'temp fog', 'haze2')
    import re
    COLLECT_SKIP_RE = re.compile(
        r'(?:^|[/ _-])(?:collectable[_ ]item[_ ]pickup|moss[_ ]berry[_ ]fruit|mossberry[_ ]pickup|fruit[_ ]shine|heart[_ ]piece|mask[_ ]shard|spool[_ ]fragment|silk[_ ]spool[_ ]piece|pale[_ ]oil|shiny[_ ]item|one[_ ]way[_ ]vinewall|moss[_ ]vine[_ ]cluster|shell[_ ]shard[_ ]fossil|rosary[_ ]string_(?:small|medium|large))(?:$|[/ _\-(0-9])',
        re.I
    )
    path_cache = {}
    def get_go_path(go_id):
        if go_id in path_cache: return path_cache[go_id]
        parts, cur, seen = [], go_id, set()
        while cur and cur not in seen:
            seen.add(cur)
            parts.append(go_name.get(cur, ''))
            tid = go_tf.get(cur, 0)
            d = tf_map.get(tid)
            if not d: break
            fp = d.get('m_Father', {}).get('m_PathID', 0)
            if not fp or fp not in tf_map: break
            cur = tf_map[fp]['m_GameObject']['m_PathID']
        res = '/'.join(reversed(parts))
        path_cache[go_id] = res
        return res
    sprites = []
    skipped_inactive = 0
    skipped_nospr = 0
    for o in env.objects:
        if o.type.name != 'SpriteRenderer':
            continue
        d = o.read_typetree()
        if not d.get('m_Enabled', 1):
            continue
        go_id = d['m_GameObject']['m_PathID']
        gn = go_name.get(go_id, '').lower()
        if any(k in gn for k in SKIP_KW):
            continue
        if not is_go_active(go_id):
            skipped_inactive += 1
            continue
        if COLLECT_SKIP_RE.search(get_go_path(go_id)):
            continue
        sp_info = cache.resolve_sprite(o.assets_file, d.get('m_Sprite', {}))
        if not sp_info:
            skipped_nospr += 1
            continue
        tid = go_tf.get(go_id, 0)
        wx, wy, wz, sx, sy, rot = get_world(tid)
        if abs(sx) < 1e-4 or abs(sy) < 1e-4:
            continue
        col = d.get('m_Color', {'r': 1, 'g': 1, 'b': 1, 'a': 1})
        if col['a'] <= 0.02:
            continue
        flip_x = bool(d.get('m_FlipX', 0))
        flip_y = bool(d.get('m_FlipY', 0))
        sort_layer = int(d.get('m_SortingLayerID', 0))
        sort_order = int(d.get('m_SortingOrder', 0))
        sprites.append((wz, sort_layer, sort_order, wx, wy, sx, sy, rot, flip_x, flip_y, col, sp_info, gn))

    print(f'Resolved {len(sprites)} active sprites (inactive={skipped_inactive}, unresolved={skipped_nospr})')

    # Bake 5 parallax layers covering the playable room bounds (rw x rh at S_PPU px/unit)
    # Use world origin (0, 0) bottom-left, top-down canvas coordinates:
    #   canvas_x = wx * S_PPU
    #   canvas_y = (rh - wy) * S_PPU
    # Matching HK3DS room.c:
    #   screen_x = (ox + (x0 + px)) = -camx * F * S + 200 + x0 + px
    #   screen_y = (oy + (y0 + py)) =  camy * F * S + 120 + y0 + py
    # For a layer with parallax F, anchor around room center (rcx, rcy) or (0, 0):
    #   With x0 = 0, y0 = -rh * S_PPU, at cam=(wx, wy) on F=1: px = wx*S, py = (rh-wy)*S -> screen=(200,120).
    cw, ch = rw * S_PPU, rh * S_PPU
    tx = (cw + TILE - 1) // TILE
    ty = (ch + TILE - 1) // TILE

    # Sort far-to-near within each layer
    layer_records = []
    preview = Image.new('RGBA', (min(1920, rw * 8), min(1920, rh * 8)), (10, 16, 18, 255))
    prev_scale = preview.width / float(cw)

    # Subtle dark mossy rock fill on solid TileMap cells (sits behind sprites on main layer)
    tc_arr = np.zeros((ch, cw, 4), dtype=np.uint8)
    for y in range(rh):
        if not solid[y].any():
            continue
        py0 = (rh - 1 - y) * S_PPU
        py1 = py0 + S_PPU
        for x in range(rw):
            if solid[y, x]:
                px0 = x * S_PPU
                tc_arr[py0:py1, px0:px0 + S_PPU] = (14, 22, 18, 200)
    tile_canvas = Image.fromarray(tc_arr, 'RGBA')

    for lname, F, zlo, zhi, front in LAYER_DEFS:
        lspr = [s for s in sprites if zlo <= s[0] < zhi]
        lspr.sort(key=lambda s: (-s[0], s[1], s[2]))
        canvas = Image.new('RGBA', (cw, ch), (0, 0, 0, 0))
        # For front layer: skip large covering mask sprites (secret room covers, etc.)
        if lname == 'front':
            lspr = [s for s in lspr if not ((s[11][0].width * abs(s[5]) / s[11][1]) * (s[11][0].height * abs(s[6]) / s[11][1]) > 250)]
        drawn = 0
        for (wz, sl, so, wx, wy, sx, sy, rot, fx, fy, col, sp_info, s_name) in lspr:
            im, ppu, pivx, pivy = sp_info
            # Scale from sprite pixels to world units -> baked S_PPU px/unit
            k = S_PPU / ppu
            dw = max(1, int(round(im.width * abs(sx) * k)))
            dh = max(1, int(round(im.height * abs(sy) * k)))
            # Quick bounds check
            cx_px = wx * S_PPU
            cy_px = (rh - wy) * S_PPU
            if cx_px + dw < 0 or cx_px - dw > cw or cy_px + dh < 0 or cy_px - dh > ch:
                continue
            if dw > 2048 or dh > 2048:
                continue
            sim = im.resize((dw, dh), Image.BILINEAR)
            if (sx < 0) ^ fx:
                sim = sim.transpose(Image.FLIP_LEFT_RIGHT)
            if (sy < 0) ^ fy:
                sim = sim.transpose(Image.FLIP_TOP_BOTTOM)
            # Convert additive black-background sprites (caustics, light beams) so black is transparent!
            gn_l = s_name.lower()
            if any(k in gn_l for k in ('caustic', 'water_stream', 'glow', 'beam', 'flare', 'light_ray')):
                arr = np.asarray(sim, dtype=np.float32)
                lum = np.max(arr[..., :3], axis=-1)
                arr[..., 3] = np.minimum(arr[..., 3], lum)
                sim = Image.fromarray(np.clip(arr, 0, 255).astype(np.uint8), 'RGBA')
            # Apply vertex tint/alpha
            r_c, g_c, b_c, a_c = col['r'], col['g'], col['b'], col['a']
            if abs(r_c - 1) > 0.02 or abs(g_c - 1) > 0.02 or abs(b_c - 1) > 0.02 or abs(a_c - 1) > 0.02:
                arr = np.asarray(sim, dtype=np.float32)
                arr[..., 0] *= r_c
                arr[..., 1] *= g_c
                arr[..., 2] *= b_c
                arr[..., 3] *= a_c
                sim = Image.fromarray(np.clip(arr, 0, 255).astype(np.uint8), 'RGBA')
            # Rotate around center if rotated
            if abs(rot) > 0.5:
                sim = sim.rotate(rot, resample=Image.BILINEAR, expand=True)
            px = int(round(cx_px - sim.width * (pivx if abs(rot) <= 0.5 else 0.5)))
            py = int(round(cy_px - sim.height * ((1.0 - pivy) if abs(rot) <= 0.5 else 0.5)))
            canvas.alpha_composite(sim, (px, py))
            drawn += 1

        # Exact hk3ds pipeline: LightBlurredBackground behind BlurPlane + official Unity ColorCorrectionCurves LUT!
        if lname == 'far_bg':
            canvas = canvas.filter(ImageFilter.GaussianBlur(radius=1.8))
        elif lname == 'mid_bg':
            canvas = canvas.filter(ImageFilter.GaussianBlur(radius=0.6))
        if scene_grade is not None:
            a_arr = np.asarray(canvas, dtype=np.float32).copy()
            m = a_arr[..., 3] > 0
            if m.any():
                rgb = a_arr[m, :3] / 255.0
                a_arr[m, :3] = HK_GRADE.apply(rgb, scene_grade) * 255.0
                canvas = Image.fromarray(np.clip(a_arr, 0, 255).astype(np.uint8), 'RGBA')

        # Composite onto preview
        prev_layer = canvas.resize(preview.size, Image.BILINEAR)
        preview.alpha_composite(prev_layer)

        # Slice into 128x128 non-empty tiles and encode HKL2 (FMT_RGBA4)
        tiles = []
        arr_full = np.asarray(canvas)
        for tj in range(ty):
            for ti in range(tx):
                x0, y0 = ti * TILE, tj * TILE
                sub = arr_full[y0:y0 + TILE, x0:x0 + TILE]
                if sub.shape[0] < TILE or sub.shape[1] < TILE:
                    pad = np.zeros((TILE, TILE, 4), dtype=np.uint8)
                    pad[:sub.shape[0], :sub.shape[1]] = sub
                    sub = pad
                if not sub[..., 3].any():
                    continue
                raw = texpack.encode(Image.fromarray(sub, 'RGBA'), texpack.FMT_RGBA4)
                comp = zlib.compress(raw, level=6)
                tiles.append((ti, tj, comp))
        layer_records.append((F, 0.0, float(-rh * S_PPU), 1.0, tx, ty, texpack.FMT_RGBA4, front, tiles))
        print(f'  Layer {lname:8s} (F={F:.2f}): {drawn:4d} sprites -> {len(tiles):3d} non-empty tiles')

    # Save .lyr (HKL2)
    lyr_path = os.path.join(out_dir, f'{scene_id}.lyr')
    with open(lyr_path, 'wb') as f:
        f.write(b'HKL2')
        f.write(struct.pack('<HHH', len(layer_records), TILE, S_PPU))
        for (F, x0, y0, res, ltx, lty, fmt, front, tiles) in layer_records:
            f.write(struct.pack('<ffffHHHBB', F, x0, y0, res, ltx, lty, len(tiles), fmt, front))
            for ti, tj, comp in tiles:
                f.write(struct.pack('<HHI', ti, tj, len(comp)))
                f.write(comp)
    print(f'Wrote {lyr_path} ({os.path.getsize(lyr_path)/1024/1024:.2f} MB)')

    # Draw spawn marker on preview & save
    prev_arr = np.asarray(preview).copy()
    psx = int(round(spawnx * S_PPU * prev_scale))
    psy = int(round((rh - spawny) * S_PPU * prev_scale))
    prev_arr[max(0, psy-6):psy+6, max(0, psx-6):psx+6] = (255, 50, 50, 255)
    prev_path = os.path.join(WORK, f'{scene_id}_preview.png')
    Image.fromarray(prev_arr, 'RGBA').save(prev_path)
    print(f'Saved preview: {prev_path}')


if __name__ == '__main__':
    sid = sys.argv[1] if len(sys.argv) > 1 else 'tut_01'
    od = sys.argv[2] if len(sys.argv) > 2 else os.path.join(WORK, 'romfs', 'rooms')
    build_room(sid, od)
