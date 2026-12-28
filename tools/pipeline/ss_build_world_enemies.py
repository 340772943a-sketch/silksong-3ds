#!/usr/bin/env python3
"""Build 1:1 real Silksong enemy & boss sprite atlas (enemies_world.spr)
by matching every unique enemy base name in romfs/rooms/enemies.txt against
ALL *tk2d*.bundle tk2dSpriteCollection definitions in the legal PC install.
Stores each sprite under its exact normalized enemy key (e.g. bone_thumper, bone_roller).
Uses FMT_RGBA4 (512x512 pages) to keep 3DS VRAM and RomFS size compact.
"""
import collections, glob, os, re, shutil, struct, sys
import numpy as np
from PIL import Image
import UnityPy

UnityPy.config.FALLBACK_UNITY_VERSION = '6000.0.61f1'
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import texpack
from ss_build_enemies import crop_tk2d

BASE = os.path.join(os.environ.get("SS_GAME_DIR", ""), "Hollow Knight Silksong_Data", "StreamingAssets", "aa", "StandaloneWindows64")
WORK = os.environ.get("SS_WORK_DIR", os.path.join(os.getcwd(), "ss3ds_work"))
ROMFS = os.path.join(WORK, "romfs")
ROMFS_HD = os.path.join(WORK, "romfs_hd")
OUT_SPR = os.path.join(ROMFS, "gfx", "enemies_world.spr")
ENEMIES_TXT = os.path.join(ROMFS, "rooms", "enemies.txt")

BAD_COL_KW = ("tile", "ui_", "hud", "fx_", "particle", "grass", "deco", "clutter", "prompt", "font", "map_", "icon")
BAD_FRAME_KW = ("fx", "blur", "particle", "gib", "corpse", "dead", "die", "death", "chunk", "bullet",
                "shot", "projectile", "slash", "glow", "shadow", "trail", "dust", "smoke", "splat", "debris", "ragdoll",
                "grab", "capture", "trapped", "struggle", "pull_up")
PREF_FRAME_KW = ("idle", "walk", "stand", "fly", "patrol", "hover", "rest", "0000", "0001")
GENERIC_TOKENS = {"small", "large", "mid", "tiny", "fat", "heavy", "child", "ex", "song", "01", "02", "03", "04", "1", "2", "a", "b", "variant", "npc", "fly"}

ALIAS_MAP = {
    "mitefly": "mite_fly",
    "peaks_drifter": "crystal_drifter",
    "coral_swimmer_fat": "coral_swimmers",
    "coral_swimmer_small": "coral_swimmers",
    "song_scholar_acolyte": "song_scholar",
    "grasshopper_slasher": "bone_hopper",
    "grasshopper_child": "bone_hopper",
    "grasshopper_fly": "aspid_hopper",
    "clam_goomba": "coral_clams",
    "clam_air": "coral_clams",
    "clam_ground": "coral_clams",
    "grass_goomba": "goomba",
    "music_box_bell": "music_box",
    "dancer_a": "clockwork_dancers",
    "dancer_b": "clockwork_dancers",
    "driller_a": "coral_conch_driller",
    "driller_b": "coral_conch_driller",
    "driller_c": "coral_conch_driller",
    "act3_pilgrim": "pilgrim_01",
    "song_pilgrim_target": "pilgrim_01_song",
    "rosary_thief": "pilgrim_02",
    "zap_core_enemy": "zap_nest",
    "black_thread_core": "song_threaded_husk",
    "black_thread_core_citadel": "song_threaded_husk",
    "slammer": "coral_brawler",
    "slasher": "coral_warrior",
    "barnacle_hammocks_0000_1_canno": "bay_pirate_cannon",
    "barnacle_hammocks_0000_1_pirat": "bay_pirate_hookshot",
}

def norm_col_key(s):
    s = s.lower()
    s = re.sub(r'\b(cln|collection|anim|sprites|sprite|enemy|prefab|variant)\b', '', s)
    s = re.sub(r'[^a-z0-9]+', '_', s).strip('_')
    return s

def norm_enemy_key(s):
    s = re.sub(r'_\(\d+\)$', '', s)
    s = re.sub(r'_\d+$', '', s)
    return re.sub(r'[^a-z0-9]+', '_', s.lower()).strip('_')

def index_tk2d_collections():
    bundles = sorted(glob.glob(os.path.join(BASE, "*tk2d*.bundle")))
    print(f"Scanning {len(bundles)} *tk2d*.bundle files...")
    cols = {} # norm_key -> (bundle_path, obj_path_id, cname, ndefs)
    for bp in bundles:
        try:
            env = UnityPy.load(bp)
        except Exception:
            continue
        for obj in env.objects:
            if obj.type.name != "MonoBehaviour":
                continue
            try:
                tree = obj.read_typetree()
            except Exception:
                continue
            if "spriteDefinitions" not in tree or "materials" not in tree:
                continue
            cname = tree.get("spriteCollectionName", "") or tree.get("m_Name", "")
            if not cname:
                continue
            low = cname.lower()
            if any(x in low for x in BAD_COL_KW):
                continue
            sdefs = tree.get("spriteDefinitions", [])
            if not sdefs:
                continue
            nk = norm_col_key(cname)
            if not nk:
                continue
            if nk not in cols or len(sdefs) > cols[nk][3]:
                cols[nk] = (bp, obj.path_id, cname, len(sdefs))
    print(f"Indexed {len(cols)} usable tk2dSpriteCollections.")
    return cols

def match_collection(enm, cols, col_tokens):
    target = ALIAS_MAP.get(enm, enm)
    if enm in cols:
        return enm, "exact"
    if target in cols:
        return target, "alias"
    # Handle singular/plural trailing s
    if enm.endswith("s") and enm[:-1] in cols:
        return enm[:-1], "plural"
    if (enm + "s") in cols:
        return enm + "s", "plural"
    # Prefix match (prefer longest matching collection key)
    pref_cands = [ck for ck in cols if enm.startswith(ck + "_") or ck.startswith(enm + "_")
                  or target.startswith(ck + "_") or ck.startswith(target + "_")]
    if pref_cands:
        pref_cands.sort(key=lambda ck: (-len(set(target.split('_')) & col_tokens[ck]), abs(len(ck) - len(target))))
        return pref_cands[0], "prefix"
    # Token overlap match
    et = set(target.split('_')) - GENERIC_TOKENS
    if et:
        best_sc, best_ck = 0, None
        for ck, ct in col_tokens.items():
            inter = len(et & ct)
            if inter >= 2 or (len(et) == 1 and inter == 1 and len(ct) <= 2):
                sc = inter * 10 - abs(len(ct) - len(et))
                if sc > best_sc:
                    best_sc, best_ck = sc, ck
        if best_ck:
            return best_ck, "token"
    return None, "unmatched"

def extract_best_frame(env, tex_by_pid, mat_to_tex, col_pid, max_dim=72):
    target_obj = None
    for obj in env.objects:
        if obj.path_id == col_pid:
            target_obj = obj
            break
    if target_obj is None:
        return None
    tree = target_obj.read_typetree()
    mats = tree.get("materials", [])
    sdefs = tree.get("spriteDefinitions", [])
    if not mats or not sdefs:
        return None

    # Score candidate frames so we pick a crisp idle/walk/stand enemy frame (not FX/corpse/gib)
    scored = []
    for idx, sdef in enumerate(sdefs):
        fn = (sdef.get("name", "") or "").lower()
        mi = sdef.get("materialId", 0)
        if mi >= len(mats):
            continue
        sc = 0
        if any(k in fn for k in BAD_FRAME_KW):
            sc -= 50
        for pi, k in enumerate(PREF_FRAME_KW):
            if k in fn:
                sc += 20 - pi
                break
        if fn.endswith("0000") or fn.endswith("_0") or fn.endswith("_00"):
            sc += 5
        # Prefer first few frames slightly when scores tie
        scored.append((-sc, idx, sdef))
    scored.sort(key=lambda x: (x[0], x[1]))

    atlases = [None] * len(mats)
    def get_im(sdef):
        mi = sdef.get("materialId", 0)
        if mi >= len(mats):
            return None
        if atlases[mi] is None:
            mpid = mats[mi].get("m_PathID", 0)
            tpid = mat_to_tex.get(mpid)
            if tpid and tpid in tex_by_pid:
                try:
                    atlases[mi] = tex_by_pid[tpid].read().image.convert("RGBA")
                except Exception:
                    return None
        return crop_tk2d(atlases, sdef, max_dim=max_dim)

    def is_good(im):
        if im is None or im.width < 14 or im.height < 14:
            return False
        arr = np.asarray(im)
        opq = int((arr[..., 3] > 60).sum())
        return opq >= 80

    # Try top 12 preferred candidates first
    for _, _, sdef in scored[:12]:
        im = get_im(sdef)
        if is_good(im):
            return im

    # Fallback: sample up to 16 remaining frames and pick median-area valid frame
    valid = []
    step = max(1, len(scored) // 16)
    for _, _, sdef in scored[12::step]:
        im = get_im(sdef)
        if is_good(im):
            valid.append(im)
    if valid:
        valid.sort(key=lambda im: im.width * im.height)
        return valid[len(valid) // 2]
    # Last resort: accept >=8px frame
    for _, _, sdef in scored[:8]:
        im = get_im(sdef)
        if im is not None and im.width >= 8 and im.height >= 8:
            return im
    return None

def write_hksp_rgba4(path, sprites):
    imgs = [im for _, im in sprites]
    pages, place = texpack.pack(imgs, maxsize=512)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as fp:
        fp.write(b"HKSP")
        fp.write(struct.pack("<HHHH", len(pages), len(sprites), 0, len(sprites)))
        for pg in pages:
            raw = texpack.encode(pg, texpack.FMT_RGBA4)
            comp = texpack.rle(raw, 2)
            fp.write(struct.pack("<HHBBHI", pg.width, pg.height, texpack.FMT_RGBA4 | 0x80, 1, 0, len(comp)))
            fp.write(comp)
        for (_, im), (pi, x, y) in zip(sprites, place):
            fp.write(struct.pack("<HHHHHhhH", pi, x, y, im.width, im.height, -im.width // 2, -im.height // 2, 1))
        for fi, (sname, _) in enumerate(sprites):
            fp.write(struct.pack("<32sHH", sname.encode("ascii", "ignore")[:31], fi, 0))
    return len(pages), len(sprites)

def main():
    if not os.path.exists(ENEMIES_TXT):
        raise SystemExit(f"Missing {ENEMIES_TXT}")
    spawns = collections.Counter()
    with open(ENEMIES_TXT) as f:
        for line in f:
            p = line.split()
            if len(p) >= 8:
                enm = norm_enemy_key(p[7])
                if enm and enm not in ("enemy", "control"):
                    spawns[enm] += 1
    print(f"Found {len(spawns)} unique enemy base names ({sum(spawns.values())} spawns).")

    cols = index_tk2d_collections()
    col_tokens = {k: set(k.split('_')) for k in cols}

    # Skip the 3 species that already have full multi-frame animations in enemies.spr
    SKIP_ANIM = {"mossbone_fly", "mossbone_crawler", "mossbone_mother"}

    # Group matched enemies by bundle path so each bundle is loaded only once!
    by_bundle = collections.defaultdict(list) # bp -> [(enm_key, col_pid, cname, reason)]
    stats = collections.Counter()
    for enm, cnt in spawns.most_common():
        if enm in SKIP_ANIM:
            continue
        ck, reason = match_collection(enm, cols, col_tokens)
        stats[reason] += cnt
        if ck is None:
            continue
        bp, pid, cname, _ = cols[ck]
        by_bundle[bp].append((enm[:31], pid, cname, reason))

    print(f"Match coverage (by spawn count): {dict(stats)}")
    col_cache_img = {} # (bp, pid) -> PIL.Image
    sprites_by_key = {}
    for bp, items in sorted(by_bundle.items()):
        env = UnityPy.load(bp)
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
        for enm_key, pid, cname, reason in items:
            if (bp, pid) in col_cache_img:
                im = col_cache_img[(bp, pid)]
            else:
                im = extract_best_frame(env, tex_by_pid, mat_to_tex, pid, max_dim=72)
                col_cache_img[(bp, pid)] = im
            if im is not None:
                sprites_by_key[enm_key] = im

    sprites = sorted(sprites_by_key.items())
    npages, nframes = write_hksp_rgba4(OUT_SPR, sprites)
    sz_kb = os.path.getsize(OUT_SPR) // 1024
    print(f"Built {OUT_SPR}: {npages} pages (RGBA4), {nframes} real 1:1 enemy sprites ({sz_kb} KB)")
    if os.path.isdir(os.path.join(ROMFS_HD, "gfx")):
        dst_hd = os.path.join(ROMFS_HD, "gfx", "enemies_world.spr")
        shutil.copy2(OUT_SPR, dst_hd)
        print(f"Synced to {dst_hd}")
    # Check key tutorial/early enemies
    for k in ("bone_thumper", "bone_roller", "bone_goomba", "bone_hunter", "mite", "mite_heavy", "crow"):
        print(f"  check {k:16s}: {'OK ' + str(sprites_by_key[k].size) if k in sprites_by_key else 'MISSING'}")

    # Do NOT overwrite existing extracted pickups.txt!
    pickups_p = os.path.join(ROMFS, "rooms", "pickups.txt")
    if os.path.exists(pickups_p) and os.path.getsize(pickups_p) > 0:
        print(f"Preserving existing {pickups_p} ({os.path.getsize(pickups_p)} bytes)")

if __name__ == "__main__":
    main()
