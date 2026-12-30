#!/usr/bin/env python3
"""Extract authentic Hollow Knight: Silksong NPC sprites (16 NPCs) with idle, talk,
and walk frames into:
  - <work>/romfs/gfx/ss_npcs.spr
  - <work>/romfs_hd/gfx/ss_npcs.spr
Naming convention:
  - npc_{i}_i0 .. npc_{i}_i3  (idle frames, 4)
  - npc_{i}_t0 .. npc_{i}_t1  (talk/sing frames, 2)
  - npc_{i}_w0 .. npc_{i}_w1  (walk/patrol frames, 2, for patrolling NPCs)
All sprites are bottom-center anchored (ox = -w//2, oy = -h).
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

# (idx, bundle, collection, idle_prefs, talk_prefs, walk_prefs_or_None, target_h, flip_default_to_right)
NPC_SPECS = [
    (0,  "tk2dcollections_assets_areamoss.bundle",       "Bonechurch Shopkeep Cln",  ("Bonechurch_shopkeep", ""),                               ("Bonechurch_shopkeep_sing", "Bonechurch_shopkeep"), None, 48, False),
    (1,  "tk2dcollections_assets_areabone.bundle",       "Fixer Pilgrim Cln",        ("Fixer_idle_stand_right", "Fixer_Pilgrim_talk_idle"),     ("Fixer_Pilgrim_talk_idle", "Fixer_idle_sing"),  None, 46, False),
    (2,  "tk2dcollections_assets_areabone.bundle",       "Bonetown Resident Cln",    ("WP_look_right", "WP_look_idle"),                           ("WP_talk_right", "WP_sing"),                    ("WP_look_idle", "WP_look_right"), 44, False),
    (3,  "tk2dcollections_assets_areamoss.bundle",       "Moss Creep Cln",           ("Creep_idle", "Creep_"),                                    ("Creep_talk", "Creep_shake_sing"),              None, 38, False),
    (4,  "tk2dcollections_assets_areabell.bundle",       "Belltown Shop Cln",        ("belltown_shop_standard", "belltown_shop"),                 ("belltown_shop_sing", "belltown_shop_standard"),None, 46, False),
    (5,  "tk2dcollections_assets_areabell.bundle",       "Belltown Greeter Cln",     ("belltown_greeter_idle", "belltown_greeter_antic"),         ("belltown_greeter_wave", "belltown_greeter_sing"), ("belltown_greeter_walk", "belltown_greeter_idle"), 46, False),
    (6,  "tk2dcollections_assets_areadocks.bundle",      "Forge Daughter Cln",       ("idle_look_right_loop", "antic"),                           ("talk_idle", "sing"),                           None, 48, False),
    (7,  "tk2dcollections_assets_areasong.bundle",       "Song Administrator Cln",   ("rest", "antic"),                                           ("antic", "rest"),                               None, 48, True),
    (8,  "tk2dcollections_assets_arealibrary.bundle",    "Librarian Cln",            ("L_idle", "t1_idle"),                                       ("sing", "L_idle"),                              ("t1_move", "L_idle"), 48, True),
    (9,  "tk2dcollectionspatch_assets_areabay.bundle",   "Bay Boatbug Cln",          ("BB_boat_idle", "BB_into_boat_idle"),                       ("BB_left_talk", "BB_boat_sing"),                None, 46, True),
    (10, "tk2dcollections_assets_areatutorial.bundle",   "Churchkeeper Cln",         ("Chuchkeeper", ""),                                         ("Churchkeeper_talk_up", "Chuchkeeper"),         None, 48, True),
    (11, "tk2dcollections_assets_sherma.bundle",         "Sherma Cln",               ("CP_idle", "CP_listen"),                                    ("CP_talk", "CP_excited_chime"),                 ("CP_idle", "CP_antic"), 42, False),
    (12, "tk2dcollections_assets_mapper.bundle",         "Mapper Sit Cln",           ("mapper_sit", "mapper_sit_left_look"),                      ("mapper_sit_sing", "sit_sing"),                 None, 46, False),
    (13, "tk2dcollections_assets_areabell.bundle",       "Relic Dealer Cln",         ("observe", "rest_tail"),                                    ("listen_talk", "sing"),                         ("rest_rummage", "observe"), 46, True),
    (14, "tk2dcollections_assets_areabell.bundle",       "Plinney Inside Cln",       ("plinney_inside", ""),                                      ("plinney_into_sing", "plinney_inside"),         None, 46, False),
    (15, "tk2dcollectionspatch_assets_areabay.bundle",   "Bay Shopkeeper Cln",       ("BS_emerge_idle0", "BS_sing0"),                             ("BS_sing0", "BS_antic_shake"),                  None, 48, False),
    (16, "tk2dcollections_assets_areabell.bundle",       "Doctor Fly Cln",           ("fly", "antic"),                                            ("talk", "sing"),                                None, 48, False),
    (17, "tk2dcollections_assets_areawilds.bundle",      "Seamstress Cln",           ("idle", "glance"),                                          ("talk_right", "talk", "sing"),                  None, 48, False),
    (18, "tk2dcollections_assets_areaunderstore.bundle", "Architect Cln",            ("top_idle", "bottom_idle"),                                 ("talk_right", "talk_left"),                     None, 50, False),
    (19, "tk2dcollections_assets_areapeak.bundle",       "Peak Mask Maker Cln",      ("MMH", ""),                                                 ("MMH_impact", "MMH"),                           None, 48, False),
    (20, "tk2dcollections_assets_areaswamp.bundle",      "Huntress Cln",             ("Huntress", ""),                                            ("Huntress_startle", "Huntress"),                None, 50, False),
    (21, "tk2dcollections_assets_areapeak.bundle",       "Pinstress Interior NPC Cln",("pinstress_hut_idle", ""),                                 ("pinstress_hut_talk_left", "pinstress_interior_sing"), ("pinstress_interior_walk", "pinstress_hut_idle"), 48, False),
    (22, "tk2dcollections_assets_fleacaravan.bundle",    "Caravan Troupe Leader Cln",("CL_idle", "antic"),                                        ("troupe_leader_sing", "wave"),                  ("CL_idle", "turn"), 48, False),
    (23, "tk2dcollections_assets_areadocks.bundle",      "Ballow Diving Bell Cln",   ("Ballow_Diving_Bell_Control_room", "Ballow_Diving_Bell_repair"), ("Ballow_Diving_Bell_repair_sing", "Ballow_Diving_Bell_repair"), None, 46, False),
    (24, "tk2dcollections_assets_areagreymoor.bundle",   "Hunter Fan Inside Cln",    ("Hunter_fan_idle", "HF_inside_write"),                      ("Nuu_pen_sing", "HF_inside_write"),             ("Hunter_fan_idle", "HF_inside_write"), 42, False),
    (25, "tk2dcollections_assets_mrmushroom.bundle",     "Mr Mushroom Cln",          ("mrmush_idle", "mrmush_rest"),                              ("MM_sing", "mm_fay_talk"),                      None, 44, False),
]


def pick_even(items: list, count: int) -> list:
    if not items:
        return []
    if len(items) == 1:
        return [items[0]] * count
    if len(items) <= count:
        return [items[min(i, len(items) - 1)] for i in range(count)]
    idxs = [int(round(i * (len(items) - 1) / (count - 1))) for i in range(count)]
    return [items[i] for i in idxs]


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


def fit_height(im: Image.Image, target_h: int, flip_x: bool) -> Image.Image:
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
    im = im.resize((nw, nh), Image.LANCZOS)
    if flip_x:
        im = im.transpose(Image.FLIP_LEFT_RIGHT)
    return im


def pick_frames(by_name: dict, prefs: tuple, count: int) -> list:
    for pref in prefs:
        hits = sorted(k for k in by_name if not pref or k.startswith(pref))
        if hits:
            return pick_even(hits, count)
    return pick_even(sorted(by_name.keys()), count)


def main():
    if not GAME_DIR or not os.path.isdir(AA_DIR):
        raise SystemExit(f"SS_GAME_DIR missing or invalid: {AA_DIR}")

    bundle_cache = {}
    items = []
    sheet_previews = []

    for idx, bname, col_name, idle_p, talk_p, walk_p, target_h, flip_x in NPC_SPECS:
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
        by_name = {}
        for sd in col.get("spriteDefinitions", []):
            sn = sd.get("name", "").strip()
            if sn:
                by_name[sn] = sd

        def render_one(sn: str):
            sd = by_name[sn]
            mid = sd.get("materialId", 0)
            if mid >= len(mats):
                return None
            tpid = mat_to_tex.get(mats[mid].get("m_PathID", 0), 0)
            if tpid not in tex_pids:
                return None
            if tpid not in atl_cache:
                atl_cache[tpid] = tex_pids[tpid].read().image.convert("RGBA")
            im = crop_tk2d(sd, atl_cache[tpid])
            if im is None:
                return None
            return fit_height(im, target_h, flip_x)

        idle_names = pick_frames(by_name, idle_p, 4)
        talk_names = pick_frames(by_name, talk_p, 2)
        walk_names = pick_frames(by_name, walk_p, 2) if walk_p else []

        first_im = None
        for fi, sn in enumerate(idle_names):
            im = render_one(sn)
            if im is not None:
                items.append((f"npc_{idx}_i{fi}", im))
                if first_im is None:
                    first_im = im
        for fi, sn in enumerate(talk_names):
            im = render_one(sn)
            if im is not None:
                items.append((f"npc_{idx}_t{fi}", im))
        for fi, sn in enumerate(walk_names):
            im = render_one(sn)
            if im is not None:
                items.append((f"npc_{idx}_w{fi}", im))

        if first_im is not None:
            sheet_previews.append((idx, col_name, first_im))
        print(f"  OK npc_{idx:2d} ({col_name:22s}): idle={len(idle_names)} talk={len(talk_names)} walk={len(walk_names)}")

    if not items:
        raise SystemExit("No NPC sprites extracted!")

    # Pack into 512x512 RGBA4 pages (2 pages max for 16 NPCs w/ actions)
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

    if os.environ.get("SS_NPC_SHEET"):
        cw, ch = 80, 72
        cols_n = 6
        rows_n = (len(sheet_previews) + cols_n - 1) // cols_n
        sheet = Image.new("RGBA", (cw * cols_n, ch * rows_n), (24, 22, 30, 255))
        for k, (idx, cn, im) in enumerate(sheet_previews):
            gx, gy = (k % cols_n) * cw, (k // cols_n) * ch
            sheet.alpha_composite(im, (gx + (cw - im.width) // 2, gy + ch - im.height - 6))
        sheet.save(os.environ["SS_NPC_SHEET"])
        print(f"Saved preview sheet: {os.environ['SS_NPC_SHEET']}")


if __name__ == "__main__":
    main()
