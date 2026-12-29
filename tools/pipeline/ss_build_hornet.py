#!/usr/bin/env python3
"""Extract Hornet's real sprites & core animations from Silksong into HK3DS knight.spr (HKSP format)."""
import os
import struct
import sys
import warnings
import zlib

import numpy as np
from PIL import Image
import UnityPy

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import texpack

warnings.filterwarnings('ignore')
UnityPy.config.FALLBACK_UNITY_VERSION = '6000.0.61f1'

AA_DIR = os.path.join(os.environ.get("SS_GAME_DIR", ""), "Hollow Knight Silksong_Data", "StreamingAssets", "aa", "StandaloneWindows64")
WORK = os.environ.get("SS_WORK_DIR", os.path.join(os.getcwd(), "ss3ds_work"))

# Core playable clips to extract for our playable Hornet prototype
WANT_CLIPS = {
    'Idle', 'Run', 'Airborne', 'Dash', 'Slash', 'SlashAlt', 'UpSlash',
    'DownSpike', 'SlashEffect', 'SlashEffectAlt', 'UpSlashEffect', 'DownSlashEffect',
    'Land', 'HardLand', 'LookDown', 'LookUp', 'Death', 'Wall Slide', 'Wall Jump',
    'Turn', 'Fall', 'Jump', 'Double Jump', 'BindCharge Ground',
    'Wake Up Ground', 'Bind First', 'BindBurst Ground', 'Idle Hurt', 'Respawn Wake',
    'Collect Normal 1', 'Collect Normal 2', 'Collect Normal 3',
    'Collect Stand 1', 'Collect Stand 2', 'Collect Stand 3',
    'Surface Idle', 'Surface IdleToSwim', 'Swim Dash',
}

# Silksong tk2d units -> HK3DS screen px (PPU=16, Hornet ~1.7u tall -> ~27-32px on 3DS)
SCALE = 0.25


def crop_tk2d_sprite(atlas_imgs, sdef, scale=SCALE):
    mat_idx = sdef.get('materialId', 0)
    if mat_idx >= len(atlas_imgs) or atlas_imgs[mat_idx] is None:
        return None
    atlas = atlas_imgs[mat_idx]
    aw, ah = atlas.size
    uvs = sdef.get('uvs', [])
    pos = sdef.get('positions', [])
    if len(uvs) < 4 or len(pos) < 4:
        return None
    us = [u['x'] for u in uvs]
    vs = [u['y'] for u in uvs]
    u0, u1 = min(us), max(us)
    v0, v1 = min(vs), max(vs)
    x0 = max(0, int(round(u0 * aw)))
    x1 = min(aw, int(round(u1 * aw)))
    y0 = max(0, int(round((1.0 - v1) * ah)))
    y1 = min(ah, int(round((1.0 - v0) * ah)))
    if x1 <= x0 or y1 <= y0:
        return None
    crop = atlas.crop((x0, y0, x1, y1))

    # Exact orientation via corner matching:
    # Find the corner with min(pos.x), max(pos.y) -> output top-left
    # Find the corner with max(pos.x), max(pos.y) -> output top-right
    # Find the corner with min(pos.x), min(pos.y) -> output bottom-left
    pxs = [p['x'] for p in pos]
    pys = [p['y'] for p in pos]
    wx0, wx1 = min(pxs), max(pxs)
    wy0, wy1 = min(pys), max(pys)

    def corner_uv(tx, ty):
        bi = min(range(4), key=lambda i: abs(pos[i]['x'] - tx) + abs(pos[i]['y'] - ty))
        return uvs[bi]['x'], uvs[bi]['y']

    u_tl, v_tl = corner_uv(wx0, wy1)
    u_tr, v_tr = corner_uv(wx1, wy1)
    u_bl, v_bl = corner_uv(wx0, wy0)

    # Normalized crop coordinates (0..1, top-down)
    du_r, dv_r = (u_tr - u_tl), (v_tr - v_tl)
    du_d, dv_d = (u_bl - u_tl), (v_bl - v_tl)
    # Use PIL affine or exact 8-dihedral match
    def to_img_dir(du, dv):
        # In image space: +x = +u, +y = -v
        if abs(du) >= abs(dv):
            return (1 if du > 0 else -1, 0)
        return (0, -1 if dv > 0 else 1)

    rx, ry = to_img_dir(du_r, dv_r)   # where output +X goes in crop
    dx, dy = to_img_dir(du_d, dv_d)   # where output +Y goes in crop
    DIH = {
        ((1, 0), (0, 1)): None,
        ((-1, 0), (0, 1)): Image.FLIP_LEFT_RIGHT,
        ((1, 0), (0, -1)): Image.FLIP_TOP_BOTTOM,
        ((-1, 0), (0, -1)): Image.ROTATE_180,
        ((0, -1), (1, 0)): Image.ROTATE_90,
        ((0, 1), (-1, 0)): Image.ROTATE_270,
        ((0, 1), (1, 0)): Image.TRANSPOSE,
        ((0, -1), (-1, 0)): Image.TRANSVERSE,
    }
    op = DIH.get(((rx, ry), (dx, dy)))
    if op is not None:
        crop = crop.transpose(op)

    dw = max(2, int(round((wx1 - wx0) * 16.0)))
    dh = max(2, int(round((wy1 - wy0) * 16.0)))
    if dw > 256 or dh > 256:
        return None
    sim = crop.resize((dw, dh), Image.BILINEAR)
    ox = int(round(wx0 * 16.0))
    oy = int(round(-wy1 * 16.0))
    return (sim, ox, oy)


def main():
    out_path = sys.argv[1] if len(sys.argv) > 1 else os.path.join(WORK, 'romfs', 'gfx', 'knight.spr')
    os.makedirs(os.path.dirname(out_path), exist_ok=True)

    print('Loading Hornet sprite collection from herocollections_assets_shared.bundle ...')
    env_c = UnityPy.load(os.path.join(AA_DIR, 'herocollections_assets_shared.bundle'))

    # Collect Texture2Ds by path_id and find the 'Knight' (Hornet) collection
    tex_by_pid = {}
    mat_to_tex = {}
    knight_col = None
    knight_col_pid = None
    for o in env_c.objects:
        if o.type.name == 'Texture2D':
            tex_by_pid[o.path_id] = o
        elif o.type.name == 'Material':
            try:
                d = o.read_typetree()
                envs = d.get('m_SavedProperties', {}).get('m_TexEnvs', [])
                for k, v in envs:
                    if k == '_MainTex':
                        mat_to_tex[o.path_id] = v['m_Texture']['m_PathID']
            except Exception:
                pass
        elif o.type.name == 'MonoBehaviour':
            try:
                d = o.read_typetree()
                if 'spriteDefinitions' in d and d.get('spriteCollectionName') == 'Knight':
                    knight_col = d
                    knight_col_pid = o.path_id
            except Exception:
                pass

    assert knight_col is not None, 'Knight (Hornet) tk2dSpriteCollection not found!'
    sdefs = knight_col['spriteDefinitions']
    mats = knight_col.get('materials', [])
    print(f'  Found Hornet collection (pid={knight_col_pid}): {len(sdefs)} sprites, {len(mats)} materials')

    # Decode required atlas textures lazily
    atlas_imgs = []
    for mi, mp in enumerate(mats):
        mpid = mp.get('m_PathID', 0)
        tpid = mat_to_tex.get(mpid, 0)
        if tpid in tex_by_pid:
            im = tex_by_pid[tpid].read().image.convert('RGBA')
            atlas_imgs.append(im)
            print(f'  Atlas[{mi}]: {im.size}')
        else:
            atlas_imgs.append(None)
            print(f'  Atlas[{mi}]: MISSING (mat={mpid}, tex={tpid})')

    print('Loading Hornet animation clips from herodynamic_assets_all.bundle ...')
    env_a = UnityPy.load(os.path.join(AA_DIR, 'herodynamic_assets_all.bundle'))
    best_lib = None
    best_count = 0
    for o in env_a.objects:
        if o.type.name == 'MonoBehaviour':
            try:
                d = o.read_typetree()
                if 'clips' in d and len(d['clips']) > best_count:
                    names = {c.get('name', '') for c in d['clips']}
                    if {'Idle', 'Run', 'Airborne', 'Slash'}.issubset(names):
                        best_lib = d
                        best_count = len(d['clips'])
            except Exception:
                pass

    assert best_lib is not None, 'Hornet animation library not found!'
    print(f'  Found Hornet anim lib: {best_count} clips')

    # Build frames for selected clips
    sprite_to_frame = {}  # sdef_idx -> frame_idx
    frames = []           # [(PIL.Image, ox, oy)]
    anims = []            # [(name, fps, wrap, loopStart, [(fi, trig)])]
    preview_tiles = []

    for c in best_lib['clips']:
        cname = c.get('name', '')
        if cname not in WANT_CLIPS:
            continue
        cframes = c.get('frames', [])
        if not cframes:
            continue
        fps = float(c.get('fps', 12.0) or 12.0)
        wrap = int(c.get('wrapMode', 0))
        ls = int(c.get('loopStart', 0))
        seq = []
        for cf in cframes:
            sid = int(cf.get('spriteId', -1))
            if sid < 0 or sid >= len(sdefs):
                continue
            if sid not in sprite_to_frame:
                res = crop_tk2d_sprite(atlas_imgs, sdefs[sid])
                if res is None:
                    continue
                sprite_to_frame[sid] = len(frames)
                frames.append(res)
                if cname in ('Idle', 'Run', 'Slash', 'Airborne', 'Dash') and len(seq) == 0:
                    preview_tiles.append((cname, res[0]))
            seq.append((sprite_to_frame[sid], 0))
        if seq:
            anims.append((cname, fps, wrap, ls, seq))

    print(f'  Packed {len(anims)} anims, {len(frames)} unique frames')
    # Also alias DownSlash -> DownSpike if missing (so HK3DS hero.c works cleanly)
    anim_names = {a[0] for a in anims}
    for alias, target in [('DownSlash', 'DownSpike'), ('Airborne', 'Fall')]:
        if alias not in anim_names:
            for a in anims:
                if a[0] == target:
                    anims.append((alias, a[1], a[2], a[3], a[4]))
                    anim_names.add(alias)
                    break

    # Pack into HKSP (FMT_RGBA4, maxsize=1024)
    imgs = [f[0] for f in frames]
    pages, place = texpack.pack(imgs, maxsize=1024)
    with open(out_path, 'wb') as fp:
        fp.write(b'HKSP')
        fp.write(struct.pack('<HHHH', len(pages), len(frames), len(anims), 0))
        for pg in pages:
            raw = texpack.encode(pg, texpack.FMT_RGBA4)
            comp = texpack.rle(raw, 2)
            fp.write(struct.pack('<HHBBHI', pg.width, pg.height, texpack.FMT_RGBA4 | 0x80, 1, 0, len(comp)))
            fp.write(comp)
        for (im, ox, oy), (pi, x, y) in zip(frames, place):
            fp.write(struct.pack('<HHHHHhhH', pi, x, y, im.width, im.height, ox, oy, 1))
        allf = []
        for name, fps, wrap, ls, fr in anims:
            fp.write(struct.pack('<32sfBBHHH', name.encode()[:31], fps, wrap, ls, len(allf), len(fr), 0))
            allf += fr
        for fi, trig in allf:
            fp.write(struct.pack('<HH', fi, trig))
    print(f'Wrote {out_path}: {len(pages)} pages {[p.size for p in pages]}, {os.path.getsize(out_path)//1024} KB')

    # Save visual preview strip of Hornet
    if preview_tiles:
        pw = sum(im.width + 12 for _, im in preview_tiles) + 12
        ph = max(im.height for _, im in preview_tiles) + 24
        pv = Image.new('RGBA', (pw * 2, ph * 2), (24, 30, 38, 255))
        x = 12
        for _, im in preview_tiles:
            pv.alpha_composite(im.resize((im.width * 2, im.height * 2), Image.NEAREST), (x * 2, 16))
            x += im.width + 12
        pv_path = os.path.join(WORK, 'hornet_preview.png')
        pv.save(pv_path)
        print(f'Saved Hornet preview: {pv_path}')


if __name__ == '__main__':
    main()
