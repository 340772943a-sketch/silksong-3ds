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
BAD_FRAME_KW = ("_fx", "fx_", "blur", "particle", "gib", "corpse", "dead", "die", "death", "chunk", "bullet",
                "shot", "projectile", "slash", "glow", "shadow", "trail", "dust", "smoke", "splat", "debris", "ragdoll",
                "grab", "capture", "trapped", "struggle", "pull_up")
PREF_FRAME_KW = ("walk", "fly", "idle", "patrol", "hover", "run", "move", "swim", "crawl", "stand", "0000", "0001")
AVOID_CLIP_KW = ("antic", "charge", "attack", "roar", "stun", "leap", "burst", "appear", "fall",
                 "startle", "turn", "sleep", "hurt", "tele", "skid", "stamp", "fireball", "tendrils", "cast", "scene")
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

def trim_alpha(im, thresh=20):
    arr = np.asarray(im)
    if arr.ndim < 3 or arr.shape[2] < 4:
        return im
    ys, xs = np.where(arr[..., 3] > thresh)
    if len(xs) == 0 or len(ys) == 0:
        return im
    x0 = max(0, int(xs.min()) - 1)
    y0 = max(0, int(ys.min()) - 1)
    x1 = min(im.width, int(xs.max()) + 2)
    y1 = min(im.height, int(ys.max()) + 2)
    return im.crop((x0, y0, x1, y1))

def anim_group_key(fn):
    low = (fn or "").lower()
    # Strip trailing frame number digits & separators (e.g. bone_flyer_fly0003 -> bone_flyer_fly)
    m = re.match(r'^(.+?)(?:[_-]?\d+)$', low)
    return (m.group(1).strip('_-'), int(re.findall(r'\d+$', low)[0])) if m and re.findall(r'\d+$', low) else (low, 0)

def extract_anim_frames(env, tex_by_pid, mat_to_tex, col_pid, max_frames=4, max_dim=58):
    target_obj = None
    for obj in env.objects:
        if obj.path_id == col_pid:
            target_obj = obj
            break
    if target_obj is None:
        return []
    tree = target_obj.read_typetree()
    mats = tree.get("materials", [])
    sdefs = tree.get("spriteDefinitions", [])
    if not mats or not sdefs:
        return []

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
        im = crop_tk2d(atlases, sdef, max_dim=max_dim)
        if im is not None:
            im = trim_alpha(im)
        return im

    def is_good(im):
        if im is None or im.width < 14 or im.height < 14:
            return False
        arr = np.asarray(im)
        opq = int((arr[..., 3] > 60).sum())
        return opq >= 80

    # Group valid non-BAD frames by animation prefix
    groups = collections.defaultdict(list) # prefix -> [(num, idx, sdef)]
    scored_single = []
    for idx, sdef in enumerate(sdefs):
        fn = (sdef.get("name", "") or "").lower()
        mi = sdef.get("materialId", 0)
        if mi >= len(mats):
            continue
        is_bad = any(k in fn for k in BAD_FRAME_KW)
        sc = -50 if is_bad else 0
        for pi, k in enumerate(PREF_FRAME_KW):
            if k in fn:
                sc += 20 - pi
                break
        if fn.endswith("0000") or fn.endswith("_0") or fn.endswith("_00"):
            sc += 5
        scored_single.append((-sc, idx, sdef))
        if not is_bad:
            pref, num = anim_group_key(fn)
            if pref:
                groups[pref].append((num, idx, sdef))

    # Score animation clip groups (bonus +15 for multi-frame clips, penalize attack/antic/burst/turn clips)
    scored_groups = []
    for pref, items in groups.items():
        items.sort(key=lambda x: (x[0], x[1]))
        sc = 0
        if len(items) >= 2:
            sc += 15
        if len(items) >= 4:
            sc += 4
        has_pref = False
        for pi, k in enumerate(PREF_FRAME_KW):
            if k in pref:
                sc += 20 - pi
                has_pref = True
                break
        if any(k in pref for k in AVOID_CLIP_KW):
            sc -= 15
        scored_groups.append((-sc, -min(len(items), 12), pref, has_pref, items))
    scored_groups.sort(key=lambda x: (x[0], x[1], x[2]))

    for _, _, pref, has_pref, items in scored_groups[:8]:
        if len(items) < 2:
            continue
        n = len(items)
        if n <= max_frames:
            pick_idxs = list(range(n))
        elif not has_pref and n >= 8:
            # Catch-all collection (e.g. Bone_Goomba0000..0013): pick first consecutive frames to avoid mixing shell-less/broken poses!
            pick_idxs = list(range(max_frames))
        else:
            pick_idxs = [int(round(i * (n - 1) / (max_frames - 1))) for i in range(max_frames)]
            seen = set()
            pick_idxs = [p for p in pick_idxs if not (p in seen or seen.add(p))]
        frames = []
        for pi in pick_idxs:
            im = get_im(items[pi][2])
            if is_good(im):
                frames.append(im)
        if len(frames) >= 2:
            return frames

    # Fallback: if no non-BAD multi-frame group yielded >=2 good frames, try ALL groups (e.g. Bone Worm BlueTurret Cln)
    all_groups = collections.defaultdict(list)
    for idx, sdef in enumerate(sdefs):
        mi = sdef.get("materialId", 0)
        if mi >= len(mats):
            continue
        pref, num = anim_group_key(sdef.get("name", "") or "")
        if pref:
            all_groups[pref].append((num, idx, sdef))
    cand_all = sorted(all_groups.items(), key=lambda kv: -len(kv[1]))
    for pref, items in cand_all[:3]:
        if len(items) < 2:
            continue
        items.sort(key=lambda x: (x[0], x[1]))
        n = len(items)
        pick_idxs = list(range(n)) if n <= max_frames else [int(round(i * (n - 1) / (max_frames - 1))) for i in range(max_frames)]
        seen = set()
        pick_idxs = [p for p in pick_idxs if not (p in seen or seen.add(p))]
        frames = []
        for pi in pick_idxs:
            im = get_im(items[pi][2])
            if is_good(im):
                frames.append(im)
        if len(frames) >= 2:
            return frames

    # Final fallback: single best valid frame
    scored_single.sort(key=lambda x: (x[0], x[1]))
    for _, _, sdef in scored_single[:12]:
        im = get_im(sdef)
        if is_good(im):
            return [im]

    valid = []
    step = max(1, len(scored_single) // 16)
    for _, _, sdef in scored_single[12::step]:
        im = get_im(sdef)
        if is_good(im):
            valid.append(im)
    if valid:
        valid.sort(key=lambda im: im.width * im.height)
        return [valid[len(valid) // 2]]
    for _, _, sdef in scored_single[:8]:
        im = get_im(sdef)
        if im is not None and im.width >= 8 and im.height >= 8:
            return [im]
    return []

def extract_death_frames(env, tex_by_pid, mat_to_tex, col_pid, max_frames=2, max_dim=58):
    target_obj = None
    for obj in env.objects:
        if obj.path_id == col_pid:
            target_obj = obj
            break
    if target_obj is None:
        return []
    tree = target_obj.read_typetree()
    mats = tree.get("materials", [])
    sdefs = tree.get("spriteDefinitions", [])
    if not mats or not sdefs:
        return []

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
        im = crop_tk2d(atlases, sdef, max_dim=max_dim)
        if im is not None:
            im = trim_alpha(im)
        return im

    def is_good(im):
        if im is None or im.width < 12 or im.height < 10:
            return False
        arr = np.asarray(im)
        opq = int((arr[..., 3] > 60).sum())
        return opq >= 60

    DIE_KW = ("death", "die", "dead", "corpse")
    SKIP_DIE = ("chunk", "gib", "_fx", "fx_", "particle", "splat", "burst", "dust",
                "smoke", "glow", "trail", "bullet", "slash", "shadow", "debris")
    groups = collections.defaultdict(list)
    for idx, sdef in enumerate(sdefs):
        fn = (sdef.get("name", "") or "").lower()
        mi = sdef.get("materialId", 0)
        if mi >= len(mats):
            continue
        if not any(k in fn for k in DIE_KW) or any(b in fn for b in SKIP_DIE):
            continue
        pref, num = anim_group_key(fn)
        if pref:
            groups[pref].append((num, idx, sdef))

    if not groups:
        return []

    scored = []
    for pref, items in groups.items():
        items.sort(key=lambda x: (x[0], x[1]))
        sc = 0
        if "death" in pref or "die" in pref: sc += 20
        elif "corpse" in pref or "dead" in pref: sc += 15
        if "pre_death" in pref or "stun_death" in pref: sc -= 6
        if "charred" in pref or "second" in pref: sc -= 4
        if len(items) >= 2: sc += 8
        scored.append((-sc, -min(len(items), 8), pref, items))
    scored.sort(key=lambda x: (x[0], x[1], x[2]))

    for _, _, pref, items in scored[:4]:
        n = len(items)
        pick_idxs = [0] if n == 1 else ([0, n - 1] if max_frames >= 2 else [n - 1])
        frames = []
        for pi in pick_idxs:
            im = get_im(items[pi][2])
            if is_good(im):
                frames.append(im)
        if frames:
            return frames
    return []

def write_hksp_rgba4(path, unique_frames, anims, names):
    """Write full HKSP with pages, frames, anims, animFrames, and backward-compatible names.
    unique_frames: [(PIL.Image, ox, oy), ...]
    anims: [(name_str, fps, wrap, loop_start, [frame_idx, ...]), ...]
    names: [(name_str, first_frame_idx), ...]
    """
    imgs = [im for im, _, _ in unique_frames]
    pages, place = texpack.pack(imgs, maxsize=512)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    anim_frame_stream = []
    anim_headers = []
    for aname, fps, wrap, loop_start, fids in anims:
        first = len(anim_frame_stream)
        anim_frame_stream.extend(fids)
        anim_headers.append((aname, fps, wrap, loop_start, first, len(fids)))
    with open(path, "wb") as fp:
        fp.write(b"HKSP")
        fp.write(struct.pack("<HHHH", len(pages), len(unique_frames), len(anim_headers), len(names)))
        for pg in pages:
            raw = texpack.encode(pg, texpack.FMT_RGBA4)
            comp = texpack.rle(raw, 2)
            fp.write(struct.pack("<HHBBHI", pg.width, pg.height, texpack.FMT_RGBA4 | 0x80, 1, 0, len(comp)))
            fp.write(comp)
        for (im, ox, oy), (pi, x, y) in zip(unique_frames, place):
            fp.write(struct.pack("<HHHHHhhH", pi, x, y, im.width, im.height, ox, oy, 1))
        for aname, fps, wrap, loop_start, first, count in anim_headers:
            fp.write(struct.pack("<32sfBBHHH", aname.encode("ascii", "ignore")[:31], float(fps), int(wrap), int(loop_start), first, count, 0))
        for fi in anim_frame_stream:
            fp.write(struct.pack("<HH", fi, 0))
        for sname, fi in names:
            fp.write(struct.pack("<32sHH", sname.encode("ascii", "ignore")[:31], fi, 0))
    return len(pages), len(unique_frames), len(anim_headers), len(names)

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
    col_frame_ids = {} # (bp, pid) -> [fi0, fi1, ...]
    col_die_fids = {}  # (bp, pid) -> [di0, di1]
    unique_frames = [] # [(PIL.Image, ox, oy), ...]
    key_fids = {}      # enm_key -> [fi0, fi1, ...]
    key_die_fids = {}  # enm_key -> [di0, di1]
    anim_cols = 0
    die_cols = 0
    total_cols = 0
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
            ckey = (bp, pid)
            if ckey not in col_frame_ids:
                ims = extract_anim_frames(env, tex_by_pid, mat_to_tex, pid, max_frames=4, max_dim=58)
                fids = []
                for im in ims:
                    fids.append(len(unique_frames))
                    unique_frames.append((im, -im.width // 2, -im.height // 2))
                col_frame_ids[ckey] = fids
                dims = extract_death_frames(env, tex_by_pid, mat_to_tex, pid, max_frames=2, max_dim=58)
                dfids = []
                for dim in dims:
                    dfids.append(len(unique_frames))
                    unique_frames.append((dim, -dim.width // 2, -dim.height // 2))
                col_die_fids[ckey] = dfids
                if fids:
                    total_cols += 1
                    if len(fids) >= 2:
                        anim_cols += 1
                if dfids:
                    die_cols += 1
            fids = col_frame_ids[ckey]
            if fids:
                key_fids[enm_key] = fids
            dfids = col_die_fids[ckey]
            if dfids:
                key_die_fids[enm_key] = dfids

    sorted_keys = sorted(key_fids.keys())
    anims = [(k, 8.0, 1, 0, key_fids[k]) for k in sorted_keys]
    for k in sorted_keys:
        if k in key_die_fids:
            anims.append(("d:" + k[:29], 6.0, 2, 0, key_die_fids[k]))
    names = [(k, key_fids[k][0]) for k in sorted_keys]
    npages, nframes, nanims, nnames = write_hksp_rgba4(OUT_SPR, unique_frames, anims, names)
    sz_kb = os.path.getsize(OUT_SPR) // 1024
    pct = (100.0 * anim_cols / total_cols) if total_cols else 0.0
    dpct = (100.0 * die_cols / total_cols) if total_cols else 0.0
    print(f"Unique collections animated: {anim_cols}/{total_cols} ({pct:.1f}%) | with death sprites: {die_cols}/{total_cols} ({dpct:.1f}%)")
    print(f"Built {OUT_SPR}: {npages} pages (RGBA4), {nframes} unique frames, {nanims} anims, {nnames} names ({sz_kb} KB)")
    if os.path.isdir(os.path.join(ROMFS_HD, "gfx")):
        dst_hd = os.path.join(ROMFS_HD, "gfx", "enemies_world.spr")
        shutil.copy2(OUT_SPR, dst_hd)
        print(f"Synced to {dst_hd}")
    # Check key tutorial/early enemies
    for k in ("bone_thumper", "bone_roller", "bone_goomba", "bone_hunter", "bone_flyer", "dock_bomber", "bone_worm_blueturret", "mite", "mite_heavy", "crow"):
        if k in key_fids:
            f0 = unique_frames[key_fids[k][0]][0]
            print(f"  check {k:16s}: OK {len(key_fids[k])}f {f0.size}")
        else:
            print(f"  check {k:16s}: MISSING")

    # Do NOT overwrite existing extracted pickups.txt!
    pickups_p = os.path.join(ROMFS, "rooms", "pickups.txt")
    if os.path.exists(pickups_p) and os.path.getsize(pickups_p) > 0:
        print(f"Preserving existing {pickups_p} ({os.path.getsize(pickups_p)} bytes)")

if __name__ == "__main__":
    main()
