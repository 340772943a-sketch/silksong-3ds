#!/usr/bin/env python3
"""Extract 100% OFFICIAL Silksong HUD Spool, Bind Orb, Spool Extender,
and Silk Chunk Winding (Up) / Consuming (Down) animation frames from hud_assets_all.bundle
into romfs_hd/gfx/ss_hud_silk.spr and romfs/gfx/ss_hud_silk.spr (HKSP RGBA8)."""
import os, shutil, struct, sys, warnings
from PIL import Image
import UnityPy

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import texpack
from ss_build_orig_ui import crop_tk2d

warnings.filterwarnings('ignore')
UnityPy.config.FALLBACK_UNITY_VERSION = '6000.0.61f1'

SD   = os.path.join(os.environ.get("SS_GAME_DIR", ""), "Hollow Knight Silksong_Data", "StreamingAssets", "aa", "StandaloneWindows64")
WORK = os.environ.get("SS_WORK_DIR", os.path.join(os.getcwd(), "ss3ds_work"))

# Scale factor from 1080p Silksong HUD to 3DS 400x240 logical HUD (~0.32x)
HUD_SCALE = 0.32

def crop_tk2d_scaled(atlas_imgs, sdef, scale=HUD_SCALE):
    im = crop_tk2d(atlas_imgs, sdef, 4096)
    if im is None:
        return None
    nw = max(1, int(round(im.width * scale)))
    nh = max(1, int(round(im.height * scale)))
    return im.resize((nw, nh), Image.LANCZOS)

WANT_EXACT = [
    # Official Modular Silk Spool parts (cap + rod + bind notch + base + extender)
    ('Hornet_Spool_0000_cap',             'spool_cap'),
    ('Hornet_Spool_0002_rod',             'spool_rod'),
    ('Hornet_Spool_0001_bind_notch',      'spool_notch'),
    ('Hornet_spool_appear0004',           'spool_base'),
    ('HUD_frame_v020005 1',               'hud_frame'),
    # Official Bind Orb Fill/Drain Animation (6 frames: 0..5)
    ('Hornet_Soul_Orb_Fill0000',          'bind_orb_0'),
    ('Hornet_Soul_Orb_Fill0001',          'bind_orb_1'),
    ('Hornet_Soul_Orb_Fill0002',          'bind_orb_2'),
    ('Hornet_Soul_Orb_Fill0003',          'bind_orb_3'),
    ('Hornet_Soul_Orb_Fill0004',          'bind_orb_4'),
    ('Hornet_Soul_Orb_Fill0005',          'bind_orb_5'),
    # Official Silk Chunk Winding (缠丝) Animation (6 frames: 0..5, frame 5 = idle, frame 4 = glow)
    ('Silk_chunk_010000',                 'silk_up_0'),
    ('Silk_chunk_010001',                 'silk_up_1'),
    ('Silk_chunk_010002',                 'silk_up_2'),
    ('Silk_chunk_010003',                 'silk_up_3'),
    ('Silk_chunk_010004',                 'silk_up_4'),
    ('Silk_chunk_010005',                 'silk_up_5'),
    # Official Silk Chunk Consuming (消耗) Animation (5 frames: 0..4)
    ('Silk_chunk_expend_new0000',         'silk_dn_0'),
    ('Silk_chunk_expend_new0001',         'silk_dn_1'),
    ('Silk_chunk_expend_new0002',         'silk_dn_2'),
    ('Silk_chunk_expend_new0003',         'silk_dn_3'),
    ('Silk_chunk_expend_new0004',         'silk_dn_4'),
    # Official Extended Spool Chunk
    ('Hornet_Silk_meter_extend_chunk0009','silk_ext_chunk'),
]

def main():
    env_h = UnityPy.load(os.path.join(SD, 'hud_assets_all.bundle'))
    tex_by_pid, mat_to_tex = {}, {}
    col = None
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
                if 'spriteDefinitions' in d and len(d['spriteDefinitions']) > 500:
                    col = d
            except Exception:
                pass

    atl = []
    for mp in col.get('materials', []):
        tpid = mat_to_tex.get(mp.get('m_PathID', 0), 0)
        atl.append(tex_by_pid[tpid].read().image.convert('RGBA') if tpid in tex_by_pid else None)

    tk_lookup = {}
    for sdef in col['spriteDefinitions']:
        sn = sdef.get('name', '').strip()
        if sn and sn not in tk_lookup:
            tk_lookup[sn] = sdef

    frames = []
    names = []
    for sname, ename in WANT_EXACT:
        sdef = tk_lookup.get(sname)
        if not sdef:
            # try stripped or prefix match
            for k, v in tk_lookup.items():
                if k.startswith(sname):
                    sdef = v
                    break
        if not sdef:
            print(f"  MISS {ename}: {sname}")
            continue
        im = crop_tk2d_scaled(atl, sdef, HUD_SCALE)
        if im is None:
            print(f"  FAIL {ename}: {sname}")
            continue
        names.append((ename, len(frames)))
        frames.append((im, -im.width // 2, -im.height // 2))
        print(f"  OK   {ename:16s}: {im.size} (from {sname})")

    imgs = [f[0] for f in frames]
    pages, place = texpack.pack(imgs, maxsize=512)
    out_hd = os.path.join(WORK, 'romfs_hd', 'gfx', 'ss_hud_silk.spr')
    out_sd = os.path.join(WORK, 'romfs', 'gfx', 'ss_hud_silk.spr')
    with open(out_hd, 'wb') as fp:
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
    shutil.copy2(out_hd, out_sd)
    print(f"Wrote {out_hd}: {len(pages)} pages {[p.size for p in pages]}, {len(names)} sprites, {os.path.getsize(out_hd)//1024} KB")

if __name__ == '__main__':
    main()
