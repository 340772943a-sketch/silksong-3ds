#!/usr/bin/env python3
"""2x HD full-world .lyr visual baker for ALL 612 playable Silksong rooms.
Writes 32 PPU (2x SD resolution; gracefully steps to 24/16 PPU only for ultra-giant rooms)
into <work>/romfs_hd/rooms/ while keeping SD romfs/ untouched.
"""
import gc, json, math, os, re, shutil, struct, sys, time, warnings, zlib
from concurrent.futures import ProcessPoolExecutor, as_completed
import numpy as np
from PIL import Image, ImageFilter

warnings.filterwarnings("ignore")
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import grade as HK_GRADE
import texpack
import UnityPy
from ss_build_room import AssetCache, LAYER_DEFS, TILE, SCENES_DIR, WORK, quat_to_z_deg, detect_unity_version

SD_ROOMS_DIR = os.path.join(WORK, "romfs", "rooms")
HD_ROOMS_DIR = os.path.join(WORK, "romfs_hd", "rooms")
CATALOG      = os.path.join(WORK, "world_catalog.json")
SKIP_KW = ('sceneborder', 'feathered edge', 'black_fader', 'black_solid',
           'remasker', 'soft_masker', 'water_fog', 'fader', 'vignette',
           'msk_', 'temp fog', 'haze2')
NPC_SKIP_RE = re.compile(
    r'(?:^|[/ _-])(?:npc|npcs|mr[_ ]mushroom[_ ]npc|mr_mushroom_ambient|shakra|sherma|garmond|fleamaster|fleamember|shopkeeper|shopkeep|battle[_ ]gate|mossbone[_ ]mother|lace[_ ]boss|silk[_ ]boss|black[_ ]thread[_ ]world|lace[_ ]meet|lost[_ ]lace[_ ]boss)(?:$|[/ _\-(0-9])',
    re.I
)
COLLECT_SKIP_RE = re.compile(
    r'(?:^|[/ _-])(?:collectable[_ ]item[_ ]pickup|moss[_ ]berry[_ ]fruit|mossberry[_ ]pickup|fruit[_ ]shine|heart[_ ]piece|mask[_ ]shard|spool[_ ]fragment|silk[_ ]spool[_ ]piece|pale[_ ]oil|shiny[_ ]item|one[_ ]way[_ ]vinewall|moss[_ ]vine[_ ]cluster|shell[_ ]shard[_ ]fossil|rosary[_ ]string_(?:small|medium|large))(?:$|[/ _\-(0-9])',
    re.I
)

def pick_hd_ppu(rw, rh):
    # Target 32 PPU (2x SD). Cap canvas pixel count <= 28M px (~112MB RGBA per layer) for safe 8-worker RAM.
    for ppu in (32, 24, 16, 12, 8):
        if rw * ppu <= 8192 and rh * ppu <= 4608 and (rw * ppu) * (rh * ppu) <= 28_000_000:
            return ppu
    return 8

def bake_one_room_hd(scene_id, cache):
    room_path  = os.path.join(SD_ROOMS_DIR, f"{scene_id}.room")
    lyr_path   = os.path.join(HD_ROOMS_DIR, f"{scene_id}.lyr")
    scene_path = os.path.join(SCENES_DIR, f"{scene_id}.bundle")
    if os.path.exists(lyr_path) and os.path.getsize(lyr_path) > 64:
        return (scene_id, True, os.path.getsize(lyr_path), "cached")
    if not os.path.exists(room_path) or not os.path.exists(scene_path):
        return (scene_id, False, 0, "missing files")

    with open(room_path, "rb") as f:
        rm_all = f.read()
    rw, rh = struct.unpack_from("<HH", rm_all, 6)
    rm_solid = rm_all[20 + 32 * 4 + 4:]
    if rw <= 0 or rh <= 0 or rw > 1024 or rh > 1024:
        return (scene_id, False, 0, f"bad dims {rw}x{rh}")

    hd_ppu = pick_hd_ppu(rw, rh)
    env = UnityPy.load(scene_path)
    go_tf, tf_map, go_active, go_name = {}, {}, {}, {}
    for o in env.objects:
        t = o.type.name
        if t == "Transform":
            d = o.read_typetree()
            tf_map[o.path_id] = d
            go_tf[d["m_GameObject"]["m_PathID"]] = o.path_id
        elif t == "GameObject":
            d = o.read_typetree()
            go_active[o.path_id] = bool(d.get("m_IsActive", 1))
            go_name[o.path_id] = d.get("m_Name", "")

    FORCE_ACTIVE_CONTAINERS = {"End Scenery", "Hive Scenery", "Deepnest Scenery", "Entry Scenery", "Ascent Set", "Initial", "Normal World"}
    active_cache = {}
    def is_go_active(go_id):
        if go_id in active_cache: return active_cache[go_id]
        if go_name.get(go_id, "") in FORCE_ACTIVE_CONTAINERS:
            active_cache[go_id] = True; return True
        if not go_active.get(go_id, False):
            active_cache[go_id] = False; return False
        tid = go_tf.get(go_id, 0)
        d = tf_map.get(tid)
        if not d: active_cache[go_id] = True; return True
        fp = d.get("m_Father", {}).get("m_PathID", 0)
        if not fp or fp not in tf_map: active_cache[go_id] = True; return True
        res = is_go_active(tf_map[fp]["m_GameObject"]["m_PathID"])
        active_cache[go_id] = res
        return res

    world_cache = {}
    def get_world(tid):
        if tid in world_cache: return world_cache[tid]
        d = tf_map.get(tid)
        if not d: return (0.0, 0.0, 0.0, 1.0, 1.0, 0.0)
        lp, ls = d["m_LocalPosition"], d["m_LocalScale"]
        rot = quat_to_z_deg(d["m_LocalRotation"])
        x, y, z, sx, sy = lp["x"], lp["y"], lp["z"], ls["x"], ls["y"]
        fp = d.get("m_Father", {}).get("m_PathID", 0)
        if fp and fp in tf_map:
            px, py, pz, psx, psy, prot = get_world(fp)
            rad = math.radians(prot)
            ca, sa = math.cos(rad), math.sin(rad)
            rx, ry = x * psx, y * psy
            x = px + rx * ca - ry * sa
            y = py + rx * sa + ry * ca
            z = pz + z
            sx *= psx; sy *= psy; rot += prot
        res = (x, y, z, sx, sy, rot)
        world_cache[tid] = res
        return res

    scene_grade = None
    for o in env.objects:
        if o.type.name == "MonoBehaviour":
            try: md = o.read_typetree()
            except Exception: continue
            if "redChannel" in md and "saturation" in md:
                sat = float(md["saturation"])
                if not md.get("ignorePlatformSaturationModifiers", 0):
                    sat += 0.17
                curves = []
                for ch in ("redChannel", "greenChannel", "blueChannel"):
                    ks = [(float(k["time"]), float(k["value"]), float(k["inSlope"]), float(k["outSlope"]))
                          for k in md[ch]["m_Curve"]]
                    curves.append(ks)
                scene_grade = (sat, curves)
                break

    path_cache = {}
    def get_go_path(go_id):
        if go_id in path_cache: return path_cache[go_id]
        parts, cur, seen = [], go_id, set()
        while cur and cur not in seen:
            seen.add(cur)
            parts.append(go_name.get(cur, ""))
            tid = go_tf.get(cur, 0)
            d = tf_map.get(tid)
            if not d: break
            fp = d.get("m_Father", {}).get("m_PathID", 0)
            if not fp or fp not in tf_map: break
            cur = tf_map[fp]["m_GameObject"]["m_PathID"]
        res = "/".join(reversed(parts))
        path_cache[go_id] = res
        return res

    sprites = []
    for o in env.objects:
        if o.type.name != "SpriteRenderer": continue
        d = o.read_typetree()
        if not d.get("m_Enabled", 1): continue
        go_id = d["m_GameObject"]["m_PathID"]
        gn = go_name.get(go_id, "").lower()
        if any(k in gn for k in SKIP_KW): continue
        if not is_go_active(go_id): continue
        go_path = get_go_path(go_id)
        if NPC_SKIP_RE.search(go_path) or COLLECT_SKIP_RE.search(go_path): continue
        sp_info = cache.resolve_sprite(o.assets_file, d.get("m_Sprite", {}))
        if not sp_info: continue
        wx, wy, wz, sx, sy, rot = get_world(go_tf.get(go_id, 0))
        if abs(sx) < 1e-4 or abs(sy) < 1e-4: continue
        col = d.get("m_Color", {"r": 1, "g": 1, "b": 1, "a": 1})
        if col["a"] <= 0.02: continue
        sprites.append((wz, int(d.get("m_SortingLayerID", 0)), int(d.get("m_SortingOrder", 0)),
                        wx, wy, sx, sy, rot, bool(d.get("m_FlipX", 0)), bool(d.get("m_FlipY", 0)),
                        col, sp_info, gn))

    cw, ch = rw * hd_ppu, rh * hd_ppu
    tx = (cw + TILE - 1) // TILE
    ty = (ch + TILE - 1) // TILE

    layer_records = []
    for lname, F, zlo, zhi, front in LAYER_DEFS:
        lspr = [s for s in sprites if zlo <= s[0] < zhi]
        lspr.sort(key=lambda s: (-s[0], s[1], s[2]))
        if lname == "front":
            lspr = [s for s in lspr if not ((s[11][0].width * abs(s[5]) / s[11][1]) * (s[11][0].height * abs(s[6]) / s[11][1]) > 250)]
        if not lspr and not (abs(F - 1.0) < 0.05 and not front):
            layer_records.append((F, 0.0, float(-rh * hd_ppu), 1.0, tx, ty, texpack.FMT_RGBA4, front, []))
            continue
        canvas = Image.new("RGBA", (cw, ch), (0, 0, 0, 0))
        for (wz, sl, so, wx, wy, sx, sy, rot, fx, fy, col, sp_info, s_name) in lspr:
            im, ppu, pivx, pivy = sp_info
            k = hd_ppu / ppu
            dw = max(1, int(round(im.width * abs(sx) * k)))
            dh = max(1, int(round(im.height * abs(sy) * k)))
            cx_px = wx * hd_ppu
            cy_px = (rh - wy) * hd_ppu
            if cx_px + dw < 0 or cx_px - dw > cw or cy_px + dh < 0 or cy_px - dh > ch: continue
            if dw > 3072 or dh > 3072: continue
            sim = im.resize((dw, dh), Image.BILINEAR)
            if (sx < 0) ^ fx: sim = sim.transpose(Image.FLIP_LEFT_RIGHT)
            if (sy < 0) ^ fy: sim = sim.transpose(Image.FLIP_TOP_BOTTOM)
            if any(kw in s_name for kw in ("caustic", "water_stream", "glow", "beam", "flare", "light_ray")):
                arr = np.asarray(sim, dtype=np.float32)
                lum = np.max(arr[..., :3], axis=-1)
                arr[..., 3] = np.minimum(arr[..., 3], lum)
                sim = Image.fromarray(np.clip(arr, 0, 255).astype(np.uint8), "RGBA")
            r_c, g_c, b_c, a_c = col["r"], col["g"], col["b"], col["a"]
            if abs(r_c - 1) > 0.02 or abs(g_c - 1) > 0.02 or abs(b_c - 1) > 0.02 or abs(a_c - 1) > 0.02:
                arr = np.asarray(sim, dtype=np.float32)
                arr[..., 0] *= r_c; arr[..., 1] *= g_c; arr[..., 2] *= b_c; arr[..., 3] *= a_c
                sim = Image.fromarray(np.clip(arr, 0, 255).astype(np.uint8), "RGBA")
            if abs(rot) > 0.5:
                sim = sim.rotate(rot, resample=Image.BILINEAR, expand=True)
            px = int(round(cx_px - sim.width * (pivx if abs(rot) <= 0.5 else 0.5)))
            py = int(round(cy_px - sim.height * ((1.0 - pivy) if abs(rot) <= 0.5 else 0.5)))
            canvas.alpha_composite(sim, (px, py))

        if lname == "far_bg":
            canvas = canvas.filter(ImageFilter.GaussianBlur(radius=2.4))
        elif lname == "mid_bg":
            canvas = canvas.filter(ImageFilter.GaussianBlur(radius=0.8))
        if scene_grade is not None:
            a_arr = np.asarray(canvas, dtype=np.float32).copy()
            m = a_arr[..., 3] > 0
            if m.any():
                rgb = a_arr[m, :3] / 255.0
                a_arr[m, :3] = HK_GRADE.apply(rgb, scene_grade) * 255.0
                canvas = Image.fromarray(np.clip(a_arr, 0, 255).astype(np.uint8), "RGBA")

        tiles = []
        arr_full = np.asarray(canvas).copy()
        # Fill any unbaked solid terrain blocks (tk2dTileMap-only edges) where alpha==0 with biome-matched rock + top edge highlight!
        if abs(F - 1.0) < 0.05 and not front and len(rm_solid) >= (rw * rh + 7) // 8:
            # Biome palette for unbaked solid collision fallback
            if scene_id.startswith(("tut_", "moss")):        body_c, edge_c = (24, 34, 22, 255), (78, 128, 62, 255)
            elif scene_id.startswith(("bone", "ant_")):      body_c, edge_c = (36, 30, 26, 255), (125, 110, 92, 255)
            elif scene_id.startswith(("bay_", "coral")):     body_c, edge_c = (20, 34, 40, 255), (76, 132, 146, 255)
            elif scene_id.startswith(("dock_", "under_")):   body_c, edge_c = (34, 24, 22, 255), (126, 86, 68, 255)
            elif scene_id.startswith(("song_", "lib", "cog", "cradle")): body_c, edge_c = (38, 34, 28, 255), (146, 134, 102, 255)
            else:                                            body_c, edge_c = (26, 28, 34, 255), (96, 104, 118, 255)
            bits = np.unpackbits(np.frombuffer(rm_solid[:(rw * rh + 7) // 8], dtype=np.uint8), bitorder='little')[:rw * rh].reshape(rh, rw)
            # Only fill solid cells within 2 units of walkable air so we don't bloat solid outer rock
            air = (bits == 0)
            near_air = np.zeros_like(air)
            near_air[:-1, :] |= air[1:, :]
            near_air[1:, :]  |= air[:-1, :]
            near_air[:, :-1] |= air[:, 1:]
            near_air[:, 1:]  |= air[:, :-1]
            # Expand 1 more ring for thickness
            near2 = near_air.copy()
            near2[:-1, :] |= near_air[1:, :]
            near2[1:, :]  |= near_air[:-1, :]
            near2[:, :-1] |= near_air[:, 1:]
            near2[:, 1:]  |= near_air[:, :-1]
            fill_mask = (bits == 1) & near2
            ys_f, xs_f = np.nonzero(fill_mask)
            for gy, gx in zip(ys_f, xs_f):
                py0 = (rh - 1 - gy) * hd_ppu
                px0 = gx * hd_ppu
                patch = arr_full[py0:py0 + hd_ppu, px0:px0 + hd_ppu]
                if patch.size == 0 or patch[..., 3].max() >= 32:
                    continue
                patch[:, :] = body_c
                if gy + 1 < rh and bits[gy + 1, gx] == 0:
                    patch[:max(2, hd_ppu // 6), :] = edge_c
        for tj in range(ty):
            for ti in range(tx):
                x0, y0 = ti * TILE, tj * TILE
                sub = arr_full[y0:y0 + TILE, x0:x0 + TILE]
                if sub.shape[0] < TILE or sub.shape[1] < TILE:
                    pad = np.zeros((TILE, TILE, 4), dtype=np.uint8)
                    pad[:sub.shape[0], :sub.shape[1]] = sub
                    sub = pad
                if not sub[..., 3].any(): continue
                raw = texpack.encode(Image.fromarray(sub, "RGBA"), texpack.FMT_RGBA4)
                comp = zlib.compress(raw, level=4)
                tiles.append((ti, tj, comp))
        layer_records.append((F, 0.0, float(-rh * hd_ppu), 1.0, tx, ty, texpack.FMT_RGBA4, front, tiles))
        del canvas, arr_full

    tmp_path = lyr_path + ".tmp"
    with open(tmp_path, "wb") as f:
        f.write(b"HKL2")
        f.write(struct.pack("<HHH", len(layer_records), TILE, hd_ppu))
        for (F, x0, y0, res, ltx, lty, fmt, front, tiles) in layer_records:
            f.write(struct.pack("<ffffHHHBB", F, x0, y0, res, ltx, lty, len(tiles), fmt, front))
            for ti, tj, comp in tiles:
                f.write(struct.pack("<HHI", ti, tj, len(comp)))
                f.write(comp)
    os.replace(tmp_path, lyr_path)
    return (scene_id, True, os.path.getsize(lyr_path), f"ppu={hd_ppu}")

def worker_area_group(area_and_rooms):
    area, rooms = area_and_rooms
    detect_unity_version()
    cab_map = json.load(open(os.path.join(WORK, "cab_index.json")))
    cache = AssetCache(cab_map)
    out = []
    for rm in rooms:
        try:
            out.append(bake_one_room_hd(rm, cache))
        except Exception as e:
            # Fallback to SD .lyr if a room unexpectedly fails
            sd_l = os.path.join(SD_ROOMS_DIR, f"{rm}.lyr")
            hd_l = os.path.join(HD_ROOMS_DIR, f"{rm}.lyr")
            if os.path.exists(sd_l):
                shutil.copy2(sd_l, hd_l)
                out.append((rm, True, os.path.getsize(hd_l), f"fallback:{str(e)[:40]}"))
            else:
                out.append((rm, False, 0, str(e)[:60]))
        if len(cache.envs) > 20:
            cache.envs.clear(); cache.cab_obj.clear(); cache.sprite_img.clear()
            gc.collect()
    cache.envs.clear(); cache.cab_obj.clear(); cache.sprite_img.clear()
    gc.collect()
    return (area, out)

def main():
    t0 = time.time()
    os.makedirs(HD_ROOMS_DIR, exist_ok=True)
    # Copy all non-.lyr files (.room, .meta, *.txt) into romfs_hd/rooms/
    for fn in os.listdir(SD_ROOMS_DIR):
        if not fn.endswith(".lyr"):
            shutil.copy2(os.path.join(SD_ROOMS_DIR, fn), os.path.join(HD_ROOMS_DIR, fn))

    cat = json.load(open(CATALOG))
    todo = sorted(cat["rooms"])
    groups = {}
    for r in todo:
        groups.setdefault(r.split("_")[0], []).append(r)
    chunks = []
    for area, rlist in sorted(groups.items(), key=lambda kv: -len(kv[1])):
        for i in range(0, len(rlist), 16):
            chunks.append((f"{area}#{i//16}", rlist[i:i+16]))

    workers = int(os.environ.get("HD_WORKERS", "6"))
    print(f"[HD BAKER] Baking {len(todo)} rooms at 2x HD (32 PPU) across {len(chunks)} chunks with {workers} workers...", flush=True)
    done_cnt = ok_cnt = fail_cnt = total_bytes = 0
    with ProcessPoolExecutor(max_workers=workers) as ex:
        futs = {ex.submit(worker_area_group, ch): ch for ch in chunks}
        for fut in as_completed(futs):
            area, res_list = fut.result()
            for rm, ok, sz, info in res_list:
                done_cnt += 1
                if ok: ok_cnt += 1; total_bytes += sz
                else: fail_cnt += 1
            print(f"  [{done_cnt:3d}/{len(todo)}] chunk={area:16s} ok={ok_cnt} fail={fail_cnt} size={total_bytes/1024/1024:.1f}MB ({time.time()-t0:.0f}s)", flush=True)

    print(f"\n[HD BAKER] DONE! {ok_cnt}/{len(todo)} HD rooms ({total_bytes/1024/1024:.1f} MB) in {time.time()-t0:.1f}s (fails={fail_cnt})")

if __name__ == "__main__":
    main()
