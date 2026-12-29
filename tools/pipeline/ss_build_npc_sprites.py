#!/usr/bin/env python3
"""Extract authentic Hollow Knight: Silksong NPC idle sprites into:
  - <work>/romfs/gfx/ss_npcs.spr
  - <work>/romfs_hd/gfx/ss_npcs.spr
Each NPC[0..10] gets 2 idle frames (npc_{i}_0, npc_{i}_1) with bottom-center anchor
(ox = -w//2, oy = -h) so sprites stand cleanly on the floor.
Uses SS_GAME_DIR and SS_WORK_DIR environment variables.
"""
import os
import shutil
import struct
import sys
import warnings

from PIL import Image
import UnityPy

_HERE = os.path.dirname(os.path.abspath(__file__))
if _HERE not in sys.path:
    sys.path.insert(0, _HERE)
import texpack

warnings.filterwarnings("ignore")
UnityPy.config.FALLBACK_UNITY_VERSION = "6000.0.61f1"

GAME_DIR = os.environ.get("SS_GAME_DIR", "")
WORK = os.environ.get("SS_WORK_DIR", os.path.join(os.getcwd(), "ss3ds_work"))
AA_DIR = os.path.join(GAME_DIR, "Hollow Knight Silksong_Data", "StreamingAssets", "aa", "StandaloneWindows64")

# Order matches NPCS[0..10] in source/main.c!
NPC_SPECS = [
    (0,  "tk2dcollections_assets_areabone.bundle",      "Fixer Pilgrim Cln",      ("Fixer_Pilgrim_talk_idle", "Fixer_Pilgrim"), 48),
    (1,  "tk2dcollections_assets_areasong.bundle",      "Sherma Caretaker Cln",   ("idle", ""),                                     46),
    (2,  "tk2dcollections_assets_areabone.bundle",      "Bonetown Resident Cln",  ("WP_look_idle", "WP_"),                          44),
    (3,  "tk2dcollections_assets_areamoss.bundle",      "Moss Creep Cln",         ("Creep_idle", "Creep_"),                         38),
    (4,  "tk2dcollections_assets_areabell.bundle",      "Belltown Shop Cln",      ("belltown_shop_standard", "belltown_shop"),      48),
    (5,  "tk2dcollections_assets_areabell.bundle",      "Bell Hermit Cln",        ("bell_hermit", ""),                              46),
    (6,  "tk2dcollections_assets_areadocks.bundle",     "Forge Daughter Cln",     ("idle_look_right_loop", "idle"),                 50),
    (7,  "tk2dcollections_assets_areasong.bundle",      "Song Administrator Cln", ("antic", ""),                                    50),
    (8,  "tk2dcollections_assets_arealibrary.bundle",   "Librarian Cln",          ("L_idle", ""),                                   50),
    (9,  "tk2dcollectionspatch_assets_areabay.bundle",  "Bay Boatbug Cln",        ("BB_boat_idle", "BB_"),                          48),
    (10, "tk2dcollectionspatch_assets_areabay.bundle",  "Bay Pirate Boss Cln",    ("PB_idle", ""),                                  52),
]


def crop_tk2d(sdef, atl: Image.Image):
    uvs = sdef.get("uvs", [])
    pos = sdef.get("positions", [])
    if len(uvs) < 4 or len(pos) < 4:
        return None
    aw, ah = atl.size
    us = [u["x"] for u in uvs]
    vs = [u["y"] for u in uvs]
    x0 = max(0, int(round(min(us) * aw)))
    x1 = min(aw, int(round(max(us) * aw)))
    y0 = max(0, int(round((1.0 - max(vs)) * ah)))
    y1 = min(ah, int(round((1.0 - min(vs)) * ah)))
    if x1 <= x0 or y1 <= y0:
        return None
    crop = atl.crop((x0, y0, x1, y1))
    pxs = [pt["x"] for pt in pos]
    pys = [pt["y"] for pt in pos]
    wx0, wx1, wy0, wy1 = min(pxs), max(pxs), min(pys), max(pys)

    def corner_uv(tx, ty):
        bi = min(range(4), key=lambda i: abs(pos[i]["x"] - tx) + abs(pos[i]["y"] - ty))
        return uvs[bi]["x"], uvs[bi]["y"]

    u_tl, v_tl = corner_uv(wx0, wy1)
    u_tr, v_tr = corner_uv(wx1, wy1)
    u_bl, v_bl = corner_uv(wx0, wy0)

    def to_dir(du, dv):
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
    op = DIH.get((to_dir(u_tr - u_tl, v_tr - v_tl), to_dir(u_bl - u_tl, v_bl - v_tl)))
    if op is not None:
        crop = crop.transpose(op)
    return crop


def fit_height(im: Image.Image, target_h: int) -> Image.Image:
    im = im.convert("RGBA")
    bbox = im.getbbox()
    if bbox:
        im = im.crop(bbox)
    w, h = im.size
    if h <= 0 or w <= 0:
        return im
    sc = target_h / float(h)
    nw = max(1, int(round(w * sc)))
    nh = max(1, int(round(h * sc)))
    if nw > 64:
        sc = 64.0 / float(w)
        nw = 64
        nh = max(1, int(round(h * sc)))
    return im.resize((nw, nh), Image.LANCZOS)


def main():
    if not GAME_DIR or not os.path.isdir(AA_DIR):
        raise SystemExit(f"SS_GAME_DIR missing or invalid: {AA_DIR}")

    bundle_cache = {}
    items = []

    for idx, bname, col_name, prefs, target_h in NPC_SPECS:
        if bname not in bundle_cache:
            env = UnityPy.load(os.path.join(AA_DIR, bname))
            tex_pids, mat_to_tex, cols = {}, {}, {}
            for o in env.objects:
                if o.type.name == "Texture2D":
                    tex_pids[o.path_id] = o
                elif o.type.name == "Material":
                    d = o.read_typetree()
                    for k, v in d.get("m_SavedProperties", {}).get("m_TexEnvs", []):
                        if k == "_MainTex":
                            mat_to_tex[o.path_id] = v["m_Texture"]["m_PathID"]
                elif o.type.name == "MonoBehaviour":
                    try:
                        d = o.read_typetree()
                        nm = d.get("spriteCollectionName") or d.get("m_Name", "")
                        if nm and d.get("spriteDefinitions"):
                            cols[nm] = d
                    except Exception:
                        pass
            bundle_cache[bname] = (tex_pids, mat_to_tex, cols, {})

        tex_pids, mat_to_tex, cols, atl_cache = bundle_cache[bname]
        col = cols.get(col_name)
        if not col:
            print(f"  MISS collection: {col_name} in {bname}")
            continue

        mats = col.get("materials", [])
        sdefs = col.get("spriteDefinitions", [])
        by_name = {}
        for sd in sdefs:
            sn = sd.get("name", "").strip()
            if sn:
                by_name[sn] = sd

        cands = []
        for pref in prefs:
            hits = sorted(k for k in by_name if not pref or k.startswith(pref))
            if hits:
                cands = hits
                break
        if len(cands) >= 4:
            chosen = [cands[0], cands[min(len(cands) - 1, len(cands) // 2)]]
        elif len(cands) >= 2:
            chosen = [cands[0], cands[1]]
        elif cands:
            chosen = [cands[0], cands[0]]
        else:
            print(f"  MISS frames for NPC {idx} ({col_name})")
            continue

        for fi, sn in enumerate(chosen):
            sd = by_name[sn]
            mid = sd.get("materialId", 0)
            if mid >= len(mats):
                continue
            tpid = mat_to_tex.get(mats[mid].get("m_PathID", 0), 0)
            if tpid not in tex_pids:
                continue
            if tpid not in atl_cache:
                atl_cache[tpid] = tex_pids[tpid].read().image.convert("RGBA")
            im = crop_tk2d(sd, atl_cache[tpid])
            if im is None:
                continue
            im = fit_height(im, target_h)
            items.append((f"npc_{idx}_{fi}", im))
        print(f"  OK npc_{idx} ({col_name}): {chosen}")

    if not items:
        raise SystemExit("No NPC sprites extracted!")

    pages, place = texpack.pack([im for _, im in items], maxsize=512)
    sd_out = os.path.join(WORK, "romfs", "gfx", "ss_npcs.spr")
    hd_out = os.path.join(WORK, "romfs_hd", "gfx", "ss_npcs.spr")
    os.makedirs(os.path.dirname(sd_out), exist_ok=True)
    os.makedirs(os.path.dirname(hd_out), exist_ok=True)

    with open(sd_out, "wb") as fp:
        fp.write(b"HKSP")
        fp.write(struct.pack("<HHHH", len(pages), len(items), 0, len(items)))
        for pg in pages:
            raw = texpack.encode(pg, texpack.FMT_RGBA4)
            comp = texpack.rle(raw, 2)
            fp.write(struct.pack("<HHBBHI", pg.width, pg.height, texpack.FMT_RGBA4 | 0x80, 1, 0, len(comp)))
            fp.write(comp)
        for (nm, im), (pi, x, y) in zip(items, place):
            ox = -im.width // 2
            oy = -im.height
            fp.write(struct.pack("<HHHHHhhH", pi, x, y, im.width, im.height, ox, oy, 1))
        for fi, (nm, _) in enumerate(items):
            fp.write(struct.pack("<32sHH", nm.encode()[:31], fi, 0))

    shutil.copy2(sd_out, hd_out)
    print(f"Wrote {sd_out}: {len(pages)} pages {[p.size for p in pages]}, {len(items)} sprites, {os.path.getsize(sd_out)//1024} KB")


if __name__ == "__main__":
    main()
