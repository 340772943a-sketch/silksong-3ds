#!/usr/bin/env python3
"""Extract real Silksong enemy & boss animations directly from tk2dSpriteAnimation clips
in tk2danimations_assets_areatutorial.bundle + tk2dcollections_assets_areatutorial.bundle.
Outputs HKSP RGBA8 sprite sheet: <work>/romfs/gfx/enemies.spr
"""
import os, sys, struct
from PIL import Image
import UnityPy

UnityPy.config.FALLBACK_UNITY_VERSION = '6000.0.61f1'
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import texpack

BASE = os.path.join(os.environ.get("SS_GAME_DIR", ""), "Hollow Knight Silksong_Data", "StreamingAssets", "aa", "StandaloneWindows64")
COL_BUNDLE = f"{BASE}/tk2dcollections_assets_areatutorial.bundle"
ANIM_BUNDLE = f"{BASE}/tk2danimations_assets_areatutorial.bundle"
OUT_SPR = os.path.join(os.environ.get("SS_WORK_DIR", os.path.join(os.getcwd(), "ss3ds_work")), "romfs", "gfx", "enemies.spr")

DIH = {
    0: lambda im: im,
    1: lambda im: im.transpose(Image.FLIP_LEFT_RIGHT),
    2: lambda im: im.transpose(Image.FLIP_TOP_BOTTOM),
    3: lambda im: im.transpose(Image.ROTATE_180),
    4: lambda im: im.transpose(Image.TRANSPOSE),
    5: lambda im: im.transpose(Image.ROTATE_90),
    6: lambda im: im.transpose(Image.ROTATE_270),
    7: lambda im: im.transpose(Image.TRANSVERSE),
}

def crop_tk2d(atlases, sdef, max_dim=96):
    mi = sdef.get("materialId", 0)
    if mi >= len(atlases) or atlases[mi] is None:
        return None
    atlas = atlases[mi]
    aw, ah = atlas.size
    uvs = sdef.get("uvs", [])
    pos = sdef.get("positions", [])
    if len(uvs) < 4 or len(pos) < 4:
        return None
    us = [u["x"] for u in uvs[:4]]
    vs = [u["y"] for u in uvs[:4]]
    u0, u1 = min(us), max(us)
    v0, v1 = min(vs), max(vs)
    x0 = max(0, int(round(u0 * aw)))
    x1 = min(aw, int(round(u1 * aw)))
    y0 = max(0, int(round((1.0 - v1) * ah)))
    y1 = min(ah, int(round((1.0 - v0) * ah)))
    if x1 <= x0 or y1 <= y0:
        return None
    crop = atlas.crop((x0, y0, x1, y1))

    pxs = [p["x"] for p in pos[:4]]
    pys = [p["y"] for p in pos[:4]]
    px0, px1 = min(pxs), max(pxs)
    py0, py1 = min(pys), max(pys)
    if px1 - px0 < 1e-4 or py1 - py0 < 1e-4:
        return None

    def uv_to_dest(u, v):
        best = min(range(4), key=lambda i: (us[i] - u) ** 2 + (vs[i] - v) ** 2)
        dx = 0 if (pxs[best] - px0) < (px1 - pxs[best]) else 1
        dy = 0 if (py1 - pys[best]) < (pys[best] - py0) else 1
        return (dx, dy)

    mapping = {
        (0, 0): uv_to_dest(u0, v1),
        (1, 0): uv_to_dest(u1, v1),
        (0, 1): uv_to_dest(u0, v0),
        (1, 1): uv_to_dest(u1, v0),
    }

    def test_op(op_id):
        for (sx, sy), (tx, ty) in mapping.items():
            if op_id == 0: nx, ny = sx, sy
            elif op_id == 1: nx, ny = 1 - sx, sy
            elif op_id == 2: nx, ny = sx, 1 - sy
            elif op_id == 3: nx, ny = 1 - sx, 1 - sy
            elif op_id == 4: nx, ny = sy, sx
            elif op_id == 5: nx, ny = sy, 1 - sx
            elif op_id == 6: nx, ny = 1 - sy, sx
            elif op_id == 7: nx, ny = 1 - sy, 1 - sx
            if (nx, ny) != (tx, ty):
                return False
        return True

    for op_id in range(8):
        if test_op(op_id):
            crop = DIH[op_id](crop)
            break

    bb = crop.getbbox()
    if bb:
        crop = crop.crop(bb)
    sc = min(1.0, max_dim / max(crop.width, crop.height))
    if sc < 1.0:
        crop = crop.resize((max(1, int(crop.width * sc)), max(1, int(crop.height * sc))), Image.LANCZOS)
    return crop

def main():
    env_c = UnityPy.load(COL_BUNDLE)
    gos_c, tex_by_pid, mat_to_tex = {}, {}, {}
    cols_by_name = {}
    for obj in env_c.objects:
        t = obj.type.name
        if t == "GameObject":
            gos_c[obj.path_id] = obj.read().m_Name
        elif t == "Texture2D":
            tex_by_pid[obj.path_id] = obj
        elif t == "Material":
            try:
                m = obj.read()
                for k, v in m.m_SavedProperties.m_TexEnvs:
                    if k == "_MainTex" and v.m_Texture.path_id:
                        mat_to_tex[obj.path_id] = v.m_Texture.path_id
                        break
            except Exception:
                pass
    for obj in env_c.objects:
        if obj.type.name == "MonoBehaviour":
            try:
                d = obj.read_typetree()
                if "spriteDefinitions" in d:
                    gn = gos_c.get(d["m_GameObject"]["m_PathID"], "")
                    if gn:
                        atl = []
                        for mp in d.get("materials", []):
                            tpid = mat_to_tex.get(mp.get("m_PathID", 0), 0)
                            atl.append(tex_by_pid[tpid].read().image.convert("RGBA") if tpid in tex_by_pid else None)
                        cols_by_name[gn] = (atl, d["spriteDefinitions"])
            except Exception:
                pass

    env_a = UnityPy.load(ANIM_BUNDLE)
    gos_a = {o.path_id: o.read().m_Name for o in env_a.objects if o.type.name == "GameObject"}
    anims_by_name = {}
    for obj in env_a.objects:
        if obj.type.name == "MonoBehaviour":
            try:
                d = obj.read_typetree()
                if "clips" in d:
                    gn = gos_a.get(d["m_GameObject"]["m_PathID"], "")
                    if gn:
                        anims_by_name[gn] = {c["name"]: c for c in d["clips"]}
            except Exception:
                pass

    frames = []
    anim_defs = []   # (name, fps, wrap, loopStart, frame_indices)
    named_frames = []
    cache = {}       # (col_name, spriteId, max_dim) -> frame_idx

    def get_frame(col_name, sid, max_dim):
        key = (col_name, sid, max_dim)
        if key in cache:
            return cache[key]
        atl, sdefs = cols_by_name[col_name]
        if sid < 0 or sid >= len(sdefs):
            return -1
        im = crop_tk2d(atl, sdefs[sid], max_dim=max_dim)
        if im is None:
            return -1
        fi = len(frames)
        frames.append((im, -im.width // 2, -im.height // 2))
        cache[key] = fi
        return fi

    def add_clip(anim_go, col_name, clip_name, out_name, max_dim):
        c = anims_by_name.get(anim_go, {}).get(clip_name)
        if not c:
            print(f"  MISS clip {anim_go}::{clip_name}")
            return
        fidxs = []
        for fr in c["frames"]:
            fi = get_frame(col_name, fr["spriteId"], max_dim)
            if fi >= 0:
                fidxs.append(fi)
        if not fidxs:
            print(f"  EMPTY clip {anim_go}::{clip_name}")
            return
        anim_defs.append((out_name, float(c["fps"]), int(c["wrapMode"]), int(c.get("loopStart", 0)), fidxs))
        print(f"  OK {out_name:18s}: {len(fidxs):2d}f fps={c['fps']:4.1f} wrap={c['wrapMode']} ({anim_go}::{clip_name})")

    # MossBone Fly
    add_clip("MossBone Fly Anim", "MossBone Fly Cln", "Fly",        "fly_idle",   46)
    add_clip("MossBone Fly Anim", "MossBone Fly Cln", "Chase",      "fly_chase",  48)
    add_clip("MossBone Fly Anim", "MossBone Fly Cln", "Death Air",  "fly_die_a",  48)
    add_clip("MossBone Fly Anim", "MossBone Fly Cln", "Death Land", "fly_die_l",  48)

    # MossBone Crawler
    add_clip("MossBone Crawler Anim", "MossBone Crawler Cln", "Walk",       "crw_walk",  44)
    add_clip("MossBone Crawler Anim", "MossBone Crawler Cln", "Turn",       "crw_turn",  44)
    add_clip("MossBone Crawler Anim", "MossBone Crawler Cln", "Death Air",  "crw_die_a", 46)
    add_clip("MossBone Crawler Anim", "MossBone Crawler Cln", "Death Land", "crw_die_l", 46)

    # Mossbone Mother (Boss)
    add_clip("Mossbone Mother Anim", "Mossbone Mother Cln", "Fly",            "boss_idle",   88)
    add_clip("Mossbone Mother Anim", "Mossbone Mother Cln", "Roar",           "boss_roar",   88)
    add_clip("Mossbone Mother Anim", "Mossbone Mother Cln", "Antic",          "boss_antic",  88)
    add_clip("Mossbone Mother Anim", "Mossbone Mother Cln", "Charge",         "boss_charge", 88)
    add_clip("Mossbone Mother Anim", "Mossbone Mother Cln", "Stun",           "boss_stun",   88)
    add_clip("Mossbone Mother Anim", "Mossbone Mother Cln", "Smash",          "boss_smash",  88)

    # Named Boss death chunks
    atl_b, sdefs_b = cols_by_name["Mossbone Mother Cln"]
    for idx, sdef in enumerate(sdefs_b):
        if "death_chunks" in sdef["name"]:
            fi = get_frame("Mossbone Mother Cln", idx, 42)
            if fi >= 0:
                ci = len(named_frames)
                named_frames.append((f"boss_chunk_{ci}", fi))
                print(f"  OK boss_chunk_{ci}: {sdef['name']}")

    # Pack into HKSP RGBA8
    imgs = [f[0] for f in frames]
    pages, place = texpack.pack(imgs, maxsize=512)
    flat_anim_frames = []
    anim_hdrs = []
    for name, fps, wrap, ls, fidxs in anim_defs:
        first = len(flat_anim_frames)
        flat_anim_frames.extend(fidxs)
        anim_hdrs.append((name, fps, wrap, ls, first, len(fidxs)))

    with open(OUT_SPR, "wb") as fp:
        fp.write(b"HKSP")
        fp.write(struct.pack("<HHHH", len(pages), len(frames), len(anim_hdrs), len(named_frames)))
        for pg in pages:
            raw = texpack.encode(pg, texpack.FMT_RGBA8)
            comp = texpack.rle(raw, 4)
            fp.write(struct.pack("<HHBBHI", pg.width, pg.height, texpack.FMT_RGBA8 | 0x80, 1, 0, len(comp)))
            fp.write(comp)
        for (im, ox, oy), (pi, x, y) in zip(frames, place):
            fp.write(struct.pack("<HHHHHhhH", pi, x, y, im.width, im.height, ox, oy, 1))
        for name, fps, wrap, ls, first, cnt in anim_hdrs:
            fp.write(struct.pack("<32sfBBHHH", name.encode()[:31], fps, wrap, ls, first, cnt, 0))
        for fi in flat_anim_frames:
            fp.write(struct.pack("<HH", fi, 0))
        for ename, fi in named_frames:
            fp.write(struct.pack("<32sHH", ename.encode()[:31], fi, 0))
    print(f"Wrote {OUT_SPR}: {len(pages)} pages {[p.size for p in pages]}, {len(frames)} unique frames, {len(anim_hdrs)} anims, {len(named_frames)} named, {os.path.getsize(OUT_SPR)//1024} KB")

if __name__ == "__main__":
    main()
