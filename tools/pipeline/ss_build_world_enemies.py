#!/usr/bin/env python3
"""Build multi-area real Silksong enemy & boss sprite atlas (enemies_world.spr)
from official tk2dcollections_assets_area*.bundle files across 8 major areas,
plus populate canonical ability pickup points in romfs/rooms/pickups.txt.
"""
import os, sys, struct
from PIL import Image
import UnityPy

UnityPy.config.FALLBACK_UNITY_VERSION = '6000.0.61f1'
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import texpack
from ss_build_enemies import crop_tk2d

BASE = os.path.join(os.environ.get("SS_GAME_DIR", ""), "Hollow Knight Silksong_Data", "StreamingAssets", "aa", "StandaloneWindows64")
ROMFS = os.path.join(os.environ.get("SS_WORK_DIR", os.path.join(os.getcwd(), "ss3ds_work")), "romfs")
OUT_SPR = f"{ROMFS}/gfx/enemies_world.spr"

AREAS = [
    ("bone",      "tk2dcollections_assets_areabone.bundle"),
    ("docks",     "tk2dcollections_assets_areadocks.bundle"),
    ("greymoor",  "tk2dcollections_assets_areagreymoor.bundle"),
    ("shellwood", "tk2dcollections_assets_areashellwood.bundle"),
    ("bell",      "tk2dcollections_assets_areabell.bundle"),
    ("song",      "tk2dcollections_assets_areasong.bundle"),
    ("abyss",     "tk2dcollections_assets_areaabyss.bundle"),
    ("coral",     "tk2dcollections_assets_areacoral.bundle"),
]

def extract_area_sprites(area_tag, bundle_name, max_per_area=8):
    path = f"{BASE}/{bundle_name}"
    if not os.path.exists(path):
        return []
    env = UnityPy.load(path)
    tex_by_pid, mat_to_tex = {}, {}
    for obj in env.objects:
        t = obj.type.name
        if t == "Texture2D":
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

    results = []
    seen = set()
    for obj in env.objects:
        if len(results) >= max_per_area:
            break
        if obj.type.name != "MonoBehaviour":
            continue
        try:
            tree = obj.read_typetree()
        except Exception:
            continue
        if "spriteDefinitions" not in tree or "materials" not in tree:
            continue
        cname = tree.get("spriteCollectionName", "") or tree.get("m_Name", "")
        if not cname or cname in seen:
            continue
        # Skip UI / particles / terrain tilesets
        low = cname.lower()
        if any(x in low for x in ("tile", "ui", "hud", "fx", "effect", "particle", "grass", "bg", "prop", "deco", "clutter")):
            continue
        seen.add(cname)

        # Decode only first material atlas needed
        mats = tree.get("materials", [])
        atlases = [None] * len(mats)
        for sdef in tree["spriteDefinitions"]:
            mi = sdef.get("materialId", 0)
            if mi >= len(mats):
                continue
            if atlases[mi] is None:
                mpid = mats[mi].get("m_PathID", 0)
                tpid = mat_to_tex.get(mpid)
                if tpid and tpid in tex_by_pid:
                    try:
                        atlases[mi] = tex_by_pid[tpid].read().image.convert("RGBA")
                    except Exception:
                        continue
            im = crop_tk2d(atlases, sdef, max_dim=72)
            if im is not None and im.width >= 16 and im.height >= 16:
                sname = f"{area_tag}_{len(results)}"
                results.append((sname, cname[:24], im))
                break
    return results

def write_hksp(path, sprites):
    imgs = [im for _, _, im in sprites]
    pages, place = texpack.pack(imgs, maxsize=512)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as fp:
        fp.write(b"HKSP")
        fp.write(struct.pack("<HHHH", len(pages), len(sprites), 0, len(sprites)))
        for pg in pages:
            raw = texpack.encode(pg, texpack.FMT_RGBA8)
            comp = texpack.rle(raw, 4)
            fp.write(struct.pack("<HHBBHI", pg.width, pg.height, texpack.FMT_RGBA8 | 0x80, 1, 0, len(comp)))
            fp.write(comp)
        for (_, _, im), (pi, x, y) in zip(sprites, place):
            fp.write(struct.pack("<HHHHHhhH", pi, x, y, im.width, im.height, -im.width // 2, -im.height // 2, 1))
        for fi, (sname, _, _) in enumerate(sprites):
            fp.write(struct.pack("<32sHH", sname.encode("ascii", "ignore")[:31], fi, 0))
    return len(pages), len(sprites)

def populate_canonical_pickups():
    # Load verified dry spawns & snap each pickup onto real solid floor!
    import struct
    spawns = {}
    with open(f"{ROMFS}/rooms/spawns.txt") as f:
        for line in f:
            p = line.split()
            if len(p) == 3:
                spawns[p[0]] = (float(p[1]), float(p[2]))

    def snap_floor(rm, x, y):
        rp = f"{ROMFS}/rooms/{rm}.room"
        if not os.path.exists(rp): return x, y
        b = open(rp, "rb").read()
        w, h = struct.unpack_from("<HH", b, 6)
        s = b[4+2+2+2+2+4+4+32*4+2+2:]
        def sol(ix, iy):
            if ix < 0 or iy < 0 or ix >= w or iy >= h: return 1
            idx = iy * w + ix
            return (s[idx >> 3] >> (idx & 7)) & 1
        ix, iy = max(2, min(w - 3, int(round(x)))), max(2, min(h - 3, int(round(y))))
        for _ in range(20):
            if not sol(ix, iy): break
            iy += 1
        for _ in range(20):
            if sol(ix, iy - 1): break
            iy -= 1
        return float(ix) + 0.5, float(iy) + 0.1

    # Canonical Silksong Ability & Silk Skill Unlock Points (NO fake orb in tut_01; Bind is built-in from New Game!)
    canonical = [
        ("bonetown",     "hasQuill"),        # Quill (purchased/acquired in Bone Bottom)
        ("belltown",     "hasNeedolin"),     # Needolin
        ("bone_01",      "hasDash"),         # Swift Step (Dash + Sprint)
        ("bone_02",      "skill_spear"),     # Silkspear
        ("dock_01",      "hasBrolly"),       # Drifter's Cloak (Float)
        ("dock_02",      "hasHarpoonDash"),  # Clawline (Harpoon Dash)
        ("shellwood_01", "hasWalljump"),     # Cling Grip (Walljump)
        ("greymoor_01",  "hasChargeSlash"),  # Needle Strike (Charge Slash)
        ("greymoor_02",  "skill_storm"),     # Thread Storm
        ("belltown",     "skill_parry"),     # Cross Stitch
        ("song_01",      "skill_dart"),      # Sharpdart
        ("library_01",   "skill_rune"),      # Rune Rage
        ("peak_08b",     "hasDoubleJump"),   # Faydown Cloak (Double Jump)
        ("cradle_01",    "skill_nails"),     # Pale Nails
        ("abyss_01",     "hasSuperJump"),    # Silk Soar (Super Jump)
    ]
    lines = []
    for rm, kind in canonical:
        if rm in spawns:
            sx, sy = spawns[rm]
            px, py = snap_floor(rm, sx + 2.0, sy)
            lines.append(f"{rm} {kind} {px:.2f} {py:.2f}\n")
    with open(f"{ROMFS}/rooms/pickups.txt", "w") as f:
        f.writelines(lines)
    print(f"Wrote {len(lines)} floor-snapped canonical pickups to pickups.txt (0 fake tut_01 orbs)")

def main():
    all_spr = []
    for tag, bname in AREAS:
        res = extract_area_sprites(tag, bname, max_per_area=6)
        print(f"  {tag:10s}: extracted {len(res)} real tk2d enemy/boss sprites")
        all_spr.extend(res)
    npages, nframes = write_hksp(OUT_SPR, all_spr)
    print(f"Built {OUT_SPR}: {npages} pages, {nframes} real multi-area sprites ({os.path.getsize(OUT_SPR)//1024} KB)")
    populate_canonical_pickups()

if __name__ == "__main__":
    main()
