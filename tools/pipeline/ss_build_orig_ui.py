#!/usr/bin/env python3
"""Extract 100% authentic Silksong TOP HUD frames, Masks, Compass Pin, Tab Icons,
Crest emblems, Inventory icons, and Tool sockets into ss_ui.spr (HKSP RGBA8)."""
import os
import struct
import sys
import warnings

from PIL import Image
import UnityPy

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import texpack

warnings.filterwarnings('ignore')
UnityPy.config.FALLBACK_UNITY_VERSION = '6000.0.61f1'

SD = os.path.join(os.environ.get("SS_GAME_DIR", ""), "Hollow Knight Silksong_Data", "StreamingAssets", "aa", "StandaloneWindows64")
ATLAS_DIR = os.path.join(SD, 'atlases_assets_assets/sprites/_atlases')
WORK = os.environ.get("SS_WORK_DIR", os.path.join(os.getcwd(), "ss3ds_work"))

# SpriteAtlas sprites: (bundle, sprite_name, export_name, max_dim)
WANT_ATLAS = [
    # Authentic Inventory & UI chrome
    ('ui.spriteatlas.bundle', 'Inv_0017_divider', 'inv_divider', 300),
    ('ui.spriteatlas.bundle', 'Inv_0016_item_backboard', 'inv_backboard', 64),
    ('ui.spriteatlas.bundle', 'Inv_0035_inv_BG_glow', 'inv_bg_glow', 320),
    ('ui.spriteatlas.bundle', 'Inv_0030_inv_health_backboard_mask_full', 'inv_mask', 20),
    ('ui.spriteatlas.bundle', 'HUD_coin_shop', 'inv_rosary', 22),
    ('ui.spriteatlas.bundle', 'HUD_shard_shop', 'inv_shard', 22),
    ('ui.spriteatlas.bundle', 'UI_tool_slot_socket0000', 'tool_socket', 22),
    ('ui.spriteatlas.bundle', 'Inv_0027_spell_slot', 'spell_slot', 36),
    ('ui.spriteatlas.bundle', 'charm_cost', 'charm_cost', 14),
    ('ui.spriteatlas.bundle', 'charm_cost_empty', 'charm_cost_empty', 14),
    ('inventory_ui.spriteatlas.bundle', 'Tool_use_circles_0000_thick', 'tool_ring', 24),
    ('inventory_needles.spriteatlas.bundle', 'Inv_0033_inv_nail_01', 'inv_needle', 50),

    # Authentic pane tab icons
    ('inventory.spriteatlas.bundle', 'Hornet_Inv_pane_icons_0001_crest', 'tab_crest', 20),
    ('inventory.spriteatlas.bundle', 'Hornet_Inv_pane_icons_0004_inv', 'tab_inv', 20),
    ('inventory.spriteatlas.bundle', 'Hornet_Inv_pane_icons_0000_map', 'tab_map', 20),

    # Authentic Crest emblems
    ('crest.spriteatlas.bundle', 'Crest__0005_hunter',   'crest_0', 56),
    ('crest.spriteatlas.bundle', 'Crest__0006_wanderer', 'crest_1', 56),
    ('crest.spriteatlas.bundle', 'Crest__0004_reaper',   'crest_2', 56),
    ('crest.spriteatlas.bundle', 'Crest__0007_warrior',  'crest_3', 56),
    ('crest.spriteatlas.bundle', 'Crest__0010_spell',    'crest_4', 56),

    # Authentic Inventory / Tool / Spool icons
    ('inventory.spriteatlas.bundle', 'Inv_0014_selection_cursor', 'inv_cursor', 20),
    ('inventory.spriteatlas.bundle', 'Inv_Hornet_Spool_0001_1_full', 'inv_spool', 44),
    ('inventory.spriteatlas.bundle', 'Inv_0029_spell_core', 'inv_spell_core', 40),
    ('inventory.spriteatlas.bundle', 'I_crimson_cloak', 'tool_cloak', 22),
    ('inventory.spriteatlas.bundle', 'Inv_0015_dash-cloak', 'tool_dash', 22),
    ('inventory.spriteatlas.bundle', 'Hornet_icon_0001_T_quick_sling', 'tool_sling', 22),
    ('inventory.spriteatlas.bundle', 'Hornet_T_fractured_mask', 'tool_mask', 22),
    ('inventory.spriteatlas.bundle', 'Hornet_T_lava_charm', 'tool_brew', 22),
    ('inventory.spriteatlas.bundle', 'Hornet_Tool_Metal', 'tool_compass', 22),
    ('inventory.spriteatlas.bundle', 'Hornet_Spool_Upgrade_Shop_Icon_full', 'hud_spool_icon', 22),
]

# TK2D HUD Cln sprites (the REAL top-screen Silk Spool HUD frames!)
WANT_HUD_TK2D = [
    ('HUD_frame_Hunter_V',   'hud_crest_0', 110),
    ('HUD_frame_Wanderer',   'hud_crest_1', 110),
    ('HUD_Frames_Reaper',    'hud_crest_2', 110),
    ('HUD_frame_Warrior',    'hud_crest_3', 110),
    ('HUD_frame_Shaman',     'hud_crest_4', 110),
    ('HUD_health_cursed_full',  'hud_mask_full', 16),
    ('HUD_health_cursed_empty', 'hud_mask_empty', 16),
    ('HUD_yellow_health',       'hud_mask_blue', 16),
    ('HUD_coin_v',           'hud_coin', 16),
    ('Map_Knight_Pin_Compass_idle', 'map_pin', 18),
]


def fit_max(im, max_dim):
    w, h = im.size
    m = max(w, h)
    if m <= max_dim:
        return im
    sc = max_dim / float(m)
    return im.resize((max(1, int(round(w * sc))), max(1, int(round(h * sc)))), Image.LANCZOS)


def crop_tk2d(atlas_imgs, sdef, max_dim):
    mi = sdef.get('materialId', 0)
    if mi >= len(atlas_imgs) or atlas_imgs[mi] is None:
        return None
    atlas = atlas_imgs[mi]
    aw, ah = atlas.size
    uvs = sdef.get('uvs', [])
    pos = sdef.get('positions', [])
    if len(uvs) < 4 or len(pos) < 4:
        return None
    us = [u['x'] for u in uvs]
    vs = [u['y'] for u in uvs]
    x0 = max(0, int(round(min(us) * aw)))
    x1 = min(aw, int(round(max(us) * aw)))
    y0 = max(0, int(round((1.0 - max(vs)) * ah)))
    y1 = min(ah, int(round((1.0 - min(vs)) * ah)))
    if x1 <= x0 or y1 <= y0:
        return None
    crop = atlas.crop((x0, y0, x1, y1))
    pxs = [p['x'] for p in pos]
    pys = [p['y'] for p in pos]
    wx0, wx1, wy0, wy1 = min(pxs), max(pxs), min(pys), max(pys)

    def cuv(tx, ty):
        bi = min(range(4), key=lambda i: abs(pos[i]['x'] - tx) + abs(pos[i]['y'] - ty))
        return uvs[bi]['x'], uvs[bi]['y']

    u_tl, v_tl = cuv(wx0, wy1)
    u_tr, v_tr = cuv(wx1, wy1)
    u_bl, v_bl = cuv(wx0, wy0)
    def idir(du, dv):
        if abs(du) >= abs(dv):
            return (1 if du > 0 else -1, 0)
        return (0, -1 if dv > 0 else 1)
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
    op = DIH.get((idir(u_tr - u_tl, v_tr - v_tl), idir(u_bl - u_tl, v_bl - v_tl)))
    if op is not None:
        crop = crop.transpose(op)
    return fit_max(crop, max_dim)


def main():
    out_path = os.path.join(WORK, 'romfs', 'gfx', 'ss_ui.spr')
    envs = {}
    frames = []
    names = []

    # 1. SpriteAtlas items
    for bn, sname, ename, mdim in WANT_ATLAS:
        if bn not in envs:
            envs[bn] = UnityPy.load(os.path.join(ATLAS_DIR, bn))
        found = None
        for o in envs[bn].objects:
            if o.type.name == 'Sprite':
                sp = o.read()
                if sp.m_Name == sname:
                    found = sp.image.convert('RGBA')
                    break
        if found is None:
            print(f'  MISS {ename}: {sname}')
            continue
        im = fit_max(found, mdim)
        names.append((ename, len(frames)))
        frames.append((im, -im.width // 2, -im.height // 2))
        print(f'  OK   {ename:16s}: {im.size}')

    # 2. Official hand-drawn Tut_01 map from hornet_map.spriteatlas
    env_m = UnityPy.load(os.path.join(ATLAS_DIR, 'hornet_map.spriteatlas.bundle'))
    for o in env_m.objects:
        if o.type.name == 'Sprite':
            sp = o.read()
            if sp.m_Name.lower() == 'tut_01':
                im = fit_max(sp.image.convert('RGBA'), 192)
                names.append(('map_tut01', len(frames)))
                frames.append((im, -im.width // 2, -im.height // 2))
                print(f'  OK   {"map_tut01":16s}: {im.size}')
                break

    # 3. Authentic TOP-SCREEN HUD frames & compass pin from hud_assets_all.bundle
    env_h = UnityPy.load(os.path.join(SD, 'hud_assets_all.bundle'))
    tex_by_pid, mat_to_tex = {}, {}
    cols = []
    for o in env_h.objects:
        if o.type.name == 'Texture2D':
            tex_by_pid[o.path_id] = o
        elif o.type.name == 'Material':
            try:
                d = o.read_typetree()
                for k, v in d.get('m_SavedProperties', {}).get('m_TexEnvs', []):
                    if k == '_MainTex':
                        mat_to_tex[o.path_id] = v['m_Texture']['m_PathID']
            except Exception:
                pass
        elif o.type.name == 'MonoBehaviour':
            try:
                d = o.read_typetree()
                if 'spriteDefinitions' in d and d.get('spriteCollectionName') in ('HUD Cln', 'Compass Icon Cln'):
                    cols.append(d)
            except Exception:
                pass

    # Build lookup name -> (atlas_imgs, sdef)
    tk_lookup = {}
    for col in cols:
        atl = []
        for mp in col.get('materials', []):
            tpid = mat_to_tex.get(mp.get('m_PathID', 0), 0)
            atl.append(tex_by_pid[tpid].read().image.convert('RGBA') if tpid in tex_by_pid else None)
        for sdef in col['spriteDefinitions']:
            sn = sdef.get('name', '').strip()
            if sn and sn not in tk_lookup:
                tk_lookup[sn] = (atl, sdef)

    for sname, ename, mdim in WANT_HUD_TK2D:
        hit = tk_lookup.get(sname)
        if not hit:
            # prefix match
            for k, v in tk_lookup.items():
                if k.startswith(sname):
                    hit = v
                    break
        if not hit:
            print(f'  MISS {ename}: {sname}')
            continue
        im = crop_tk2d(hit[0], hit[1], mdim)
        if im is None:
            print(f'  FAIL {ename}: {sname}')
            continue
        names.append((ename, len(frames)))
        frames.append((im, -im.width // 2, -im.height // 2))
        print(f'  OK   {ename:16s}: {im.size} (tk2d {sname})')

    # Pack into HKSP RGBA8 (1024x512 max)
    imgs = [f[0] for f in frames]
    pages, place = texpack.pack(imgs, maxsize=512)
    with open(out_path, 'wb') as fp:
        fp.write(b'HKSP')
        fp.write(struct.pack('<HHHH', len(pages), len(frames), 0, len(names)))
        for pg in pages:
            raw = texpack.encode(pg, texpack.FMT_RGBA8)
            comp = texpack.rle(raw, 4)
            fp.write(struct.pack('<HHBBHI', pg.width, pg.height, texpack.FMT_RGBA8 | 0x80, 1, 0, len(comp)))
            fp.write(comp)
        for (im, ox, oy), (pi, x, y) in zip(frames, place):
            fp.write(struct.pack('<HHHHHhhH', pi, x, y, im.width, im.height, ox, oy, 1))
        for ename, fi in names:
            fp.write(struct.pack('<32sHH', ename.encode()[:31], fi, 0))
    print(f'Wrote {out_path}: {len(pages)} pages {[p.size for p in pages]}, {len(names)} named sprites, {os.path.getsize(out_path)//1024} KB')


if __name__ == '__main__':
    main()
