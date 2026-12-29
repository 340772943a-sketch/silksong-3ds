#!/usr/bin/env python3
"""Multi-process full Silksong audio unpacker for ss3ds_hd.romfs:
  - Copies existing core SFX/BGM from romfs/audio/
  - Extracts ALL area & boss BGM tracks (32kHz stereo OGG) from audiocuesstatic*_assets_*.bundle
  - Extracts full SFX library (22050Hz mono OGG) from audiocuesdynamic_assets_*.bundle into romfs_hd/audio/sfx/
"""
import glob, os, re, shutil, subprocess, sys, tempfile, time, warnings
from concurrent.futures import ProcessPoolExecutor, as_completed
import UnityPy

warnings.filterwarnings("ignore")
UnityPy.config.FALLBACK_UNITY_VERSION = '6000.0.61f1'

BASE       = os.path.join(os.environ.get("SS_GAME_DIR", ""), "Hollow Knight Silksong_Data", "StreamingAssets", "aa", "StandaloneWindows64")
SD_AUDIO   = os.path.join(os.environ.get("SS_WORK_DIR", os.path.join(os.getcwd(), "ss3ds_work")), "romfs", "audio")
HD_AUDIO   = os.path.join(os.environ.get("SS_WORK_DIR", os.path.join(os.getcwd(), "ss3ds_work")), "romfs_hd", "audio")
HD_SFX_DIR = os.path.join(HD_AUDIO, "sfx")

# Core gameplay SFX (22050Hz mono s16le PCM loaded directly by ss_audio.c)
CORE_SFX_TARGETS = [
    ("slash.pcm",            "herosfxstatic_assets_all.bundle",                    ("hornet_sword_1", "hornet_sword_2")),
    ("jump.pcm",             "herosfxstatic_assets_all.bundle",                    ("hornet_jump", "hornet_jump_ss")),
    ("land.pcm",             "herosfxstatic_assets_all.bundle",                    ("hornet_ground_land", "hero_land_soft")),
    ("dash.pcm",             "herosfxstatic_assets_all.bundle",                    ("hornet_hunter_new_dash", "hero_dash")),
    ("hurt.pcm",             "herosfxstatic_assets_all.bundle",                    ("hero_damage", "hero_damage_less_harsh")),
    ("hit.pcm",              "herosfxstatic_assets_all.bundle",                    ("hornet_needle_hit_wall", "straight_pin_wall_hit")),
    ("bind.pcm",             "herosfxstatic_assets_all.bundle",                    ("hornet_bind_pt_1", "bind1")),
    ("hero_die.pcm",         "herosfxstatic_assets_all.bundle",                    ("hornet_death", "hornet_death_wipe_only")),
    ("enemy_die.pcm",        "sfxstatic_assets_shared.bundle",                     ("enemy_death_sword", "enemy_death_sword_old")),
    ("boss_die.pcm",         "sfxstatic_assets_shared.bundle",                     ("boss_death_pt_1",)),
    ("roar.pcm",             "sfxstatic_assets_areacoralareamemoryshared.bundle",  ("roar_wave_generic_new",)),
    ("ui_titlecard_pt_1.pcm","herosfxstatic_assets_all.bundle",                    ("hornet_bind_ready",)),
    ("ui_titlecard_pt_2.pcm","herosfxstatic_assets_all.bundle",                    ("hornet_bind_pt_2",)),
    ("needolin.pcm",         "gramaphone_assets_all.bundle",                       ("melody_b_needolin_loop",)),
]

# Core & area/boss BGM tracks (32kHz stereo OGG for HD, copied to SD as well!)
BGM_TARGETS = [
    ("bgm_moss.ogg",       "audiocuesstatic_assets_areatutorial.bundle", "H32 Moss Cave-60 MAIN", None),
    ("bgm_town.ogg",       "audiocuesstatic_assets_areabone.bundle",     "Bonetown_main",         None),
    ("bgm_win.ogg",        "audiocuesstatic_assets_areamoss.bundle",     "H49-102 MAIN MOSSTOWN", 14),
    ("bgm_menu.ogg",       "audiocuesstatic_assets_menu.bundle",         "Title",                 None),
    ("bgm_bone.ogg",       "audiocuesstatic_assets_areabone.bundle",     None,                    None),
    ("bgm_docks.ogg",      "audiocuesstatic_assets_areadocks.bundle",    None,                    None),
    ("bgm_greymoor.ogg",   "audiocuesstatic_assets_areagreymoor.bundle", None,                    None),
    ("bgm_shellwood.ogg",  "audiocuesstatic_assets_areashellwood.bundle",None,                    None),
    ("bgm_bell.ogg",       "audiocuesstatic_assets_areabell.bundle",     None,                    None),
    ("bgm_song.ogg",       "audiocuesstatic_assets_areasong.bundle",     None,                    None),
    ("bgm_coral.ogg",      "audiocuesstatic_assets_areacoral.bundle",    None,                    None),
    ("bgm_abyss.ogg",      "audiocuesstatic_assets_areaabyss.bundle",    None,                    None),
    ("bgm_bay.ogg",        "audiocuesstaticpatch_assets_areabay.bundle", None,                    None),
    ("bgm_ant.ogg",        "audiocuesstatic_assets_areaant.bundle",      None,                    None),
    ("bgm_battle.ogg",     "audiocuesstatic_assets_battle.bundle",       None,                    None),
    ("bgm_boss.ogg",       "audiocuesstatic_assets_boss.bundle",         None,                    None),
    ("bgm_lace.ogg",       "audiocuesstatic_assets_laceboss.bundle",     None,                    None),
    ("bgm_clover.ogg",     "audiocuesstatic_assets_areaclover.bundle",   None,                    None),
    ("bgm_cog.ogg",        "audiocuesstatic_assets_areacog.bundle",      None,                    None),
    ("bgm_cradle.ogg",     "audiocuesstatic_assets_areacradle.bundle",   None,                    None),
    ("bgm_library.ogg",    "audiocuesstatic_assets_arealibrary.bundle",  None,                    None),
    ("bgm_slab.ogg",       "audiocuesstatic_assets_areaslab.bundle",     None,                    None),
    ("bgm_swamp.ogg",      "audiocuesstatic_assets_areaswamp.bundle",    None,                    None),
    ("bgm_understore.ogg", "audiocuesstatic_assets_areaunderstore.bundle",None,                   None),
    ("bgm_ward.ogg",       "audiocuesstatic_assets_areaward.bundle",     None,                    None),
    ("bgm_wisp.ogg",       "audiocuesstatic_assets_areawisp.bundle",     None,                    None),
    ("bgm_aqueduct.ogg",   "audiocuesstatic_assets_areaaqueduct.bundle", None,                    None),
    ("bgm_arborium.ogg",   "audiocuesstatic_assets_areaarborium.bundle", None,                    None),
    ("bgm_organ.ogg",      "audiocuesstatic_assets_areaorgan.bundle",    None,                    None),
    ("bgm_peak.ogg",       "audiocuesstatic_assets_areapeak.bundle",     None,                    None),
    ("bgm_wilds.ogg",      "audiocuesstatic_assets_areawilds.bundle",    None,                    None),
    ("bgm_musicbox.ogg",   "gramaphone_assets_all.bundle",               "melody_b_musicbox_gramaphone", None),
]

def safe_name(s):
    s = re.sub(r"[^A-Za-z0-9_.-]+", "_", s).strip("_")
    return s[:64] or "clip"

def encode_ogg(raw_bytes, out_ogg, stereo=False, sr=22050, q=3, max_sec=None):
    with tempfile.NamedTemporaryFile(suffix=".wav", delete=False) as tf:
        tf.write(raw_bytes)
        tmp = tf.name
    try:
        cmd = ["ffmpeg", "-y", "-i", tmp]
        if max_sec:
            cmd += ["-t", str(max_sec)]
        cmd += ["-ac", "2" if stereo else "1", "-ar", str(sr),
                "-c:a", "libvorbis", "-q:a", str(q), out_ogg]
        subprocess.run(cmd, check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    finally:
        if os.path.exists(tmp):
            os.unlink(tmp)

def encode_pcm(raw_bytes, out_pcm, sr=22050):
    with tempfile.NamedTemporaryFile(suffix=".wav", delete=False) as tf:
        tf.write(raw_bytes)
        tmp = tf.name
    try:
        subprocess.run(
            ["ffmpeg", "-y", "-i", tmp, "-ac", "1", "-ar", str(sr), "-f", "s16le", out_pcm],
            check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL
        )
    finally:
        if os.path.exists(tmp):
            os.unlink(tmp)

def extract_core_sfx():
    by_bundle = {}
    for out_pcm, bname, prefs in CORE_SFX_TARGETS:
        sd_p = os.path.join(SD_AUDIO, out_pcm)
        hd_p = os.path.join(HD_AUDIO, out_pcm)
        if os.path.exists(sd_p) and os.path.getsize(sd_p) > 64:
            if not os.path.exists(hd_p):
                shutil.copy2(sd_p, hd_p)
            continue
        by_bundle.setdefault(bname, []).append((out_pcm, prefs))
    ok = 0
    for bname, items in by_bundle.items():
        bpath = os.path.join(BASE, bname)
        if not os.path.exists(bpath):
            print(f"  [WARN] Missing core SFX bundle: {bname}", flush=True)
            continue
        env = UnityPy.load(bpath)
        clips = {}
        for o in env.objects:
            if o.type.name != "AudioClip": continue
            try:
                c = o.read()
                clips[c.m_Name] = c
            except Exception:
                continue
        for out_pcm, prefs in items:
            chosen = None
            for pn in prefs:
                if pn in clips:
                    chosen = clips[pn]; break
            if chosen is None:
                continue
            try:
                for _, raw in chosen.samples.items():
                    sd_p = os.path.join(SD_AUDIO, out_pcm)
                    hd_p = os.path.join(HD_AUDIO, out_pcm)
                    encode_pcm(raw, sd_p, sr=22050)
                    shutil.copy2(sd_p, hd_p)
                    ok += 1
                    break
            except Exception as e:
                print(f"  [WARN] Failed to encode {out_pcm}: {e}", flush=True)
    return ok

def unpack_bgm_target(item):
    out_name, bname, pref_name, max_sec = item
    bpath = os.path.join(BASE, bname)
    out_ogg = os.path.join(HD_AUDIO, out_name)
    sd_ogg  = os.path.join(SD_AUDIO, out_name)
    if os.path.exists(out_ogg) and os.path.getsize(out_ogg) > 1024:
        if not os.path.exists(sd_ogg):
            shutil.copy2(out_ogg, sd_ogg)
        return (out_name, True, os.path.getsize(out_ogg))
    if not os.path.exists(bpath):
        alt = os.path.join(BASE, bname.replace("audiocuesstatic_", "audiocuesdynamic_"))
        if os.path.exists(alt):
            bpath = alt
        else:
            return (out_name, False, 0)
    try:
        env = UnityPy.load(bpath)
        best_raw = None
        best_len = 0
        for o in env.objects:
            if o.type.name != "AudioClip": continue
            try:
                clip = o.read()
                if pref_name and pref_name.lower() in clip.m_Name.lower():
                    for _, raw in clip.samples.items():
                        best_raw = raw; best_len = len(raw); break
                    if best_raw: break
                if getattr(clip, "m_Length", 0) < 12.0: continue
                for _, raw in clip.samples.items():
                    if len(raw) > best_len:
                        best_len = len(raw)
                        best_raw = raw
            except Exception:
                continue
        if not best_raw:
            return (out_name, False, 0)
        encode_ogg(best_raw, out_ogg, stereo=True, sr=32000, q=4, max_sec=max_sec)
        if not os.path.exists(sd_ogg):
            shutil.copy2(out_ogg, sd_ogg)
        return (out_name, True, os.path.getsize(out_ogg))
    except Exception:
        return (out_name, False, 0)

def unpack_sfx_bundle(bpath):
    bname = os.path.basename(bpath)
    cnt = 0
    total_sz = 0
    try:
        env = UnityPy.load(bpath)
        for o in env.objects:
            if o.type.name != "AudioClip": continue
            try:
                clip = o.read()
                dur = getattr(clip, "m_Length", 0.0)
                if dur <= 0.03 or dur > 45.0: continue
                cname = safe_name(clip.m_Name)
                out_ogg = os.path.join(HD_SFX_DIR, f"{cname}.ogg")
                if os.path.exists(out_ogg): continue
                for _, raw in clip.samples.items():
                    encode_ogg(raw, out_ogg, stereo=False, sr=22050, q=3)
                    cnt += 1
                    total_sz += os.path.getsize(out_ogg)
                    break
            except Exception:
                continue
    except Exception:
        pass
    return (bname, cnt, total_sz)

def main():
    t0 = time.time()
    core_only = "--core-only" in sys.argv[1:]
    os.makedirs(SD_AUDIO, exist_ok=True)
    os.makedirs(HD_AUDIO, exist_ok=True)
    os.makedirs(HD_SFX_DIR, exist_ok=True)
    # 1. Extract all 13 core .pcm gameplay SFX into BOTH SD & HD audio dirs
    core_new = extract_core_sfx()
    print(f"[FULL AUDIO] Core PCM SFX ready (newly extracted: {core_new})", flush=True)
    # 2. Copy any existing base audio files from SD -> HD
    for fn in os.listdir(SD_AUDIO):
        src = os.path.join(SD_AUDIO, fn)
        dst = os.path.join(HD_AUDIO, fn)
        if os.path.isfile(src) and not os.path.exists(dst):
            shutil.copy2(src, dst)

    workers = int(os.environ.get("AUDIO_WORKERS", "4"))
    print(f"[FULL AUDIO] Unpacking {len(BGM_TARGETS)} HD stereo BGM tracks with {workers} workers...", flush=True)
    bgm_ok = bgm_bytes = 0
    with ProcessPoolExecutor(max_workers=workers) as ex:
        for nm, ok, sz in ex.map(unpack_bgm_target, BGM_TARGETS):
            if ok: bgm_ok += 1; bgm_bytes += sz
    print(f"  BGM done: {bgm_ok}/{len(BGM_TARGETS)} tracks ({bgm_bytes/1024/1024:.1f} MB) in {time.time()-t0:.0f}s", flush=True)
    if core_only:
        return

    # 2. Unpack ALL unique SFX clips from audiocuesdynamic_assets_*.bundle & audiocuesstatic_assets_*.bundle
    bundles = sorted(glob.glob(os.path.join(BASE, "audiocues*.bundle")))
    print(f"[FULL AUDIO] Unpacking SFX library from {len(bundles)} audio bundles...", flush=True)
    sfx_cnt = sfx_bytes = done_b = 0
    with ProcessPoolExecutor(max_workers=workers) as ex:
        futs = {ex.submit(unpack_sfx_bundle, b): b for b in bundles}
        for fut in as_completed(futs):
            bn, c, sz = fut.result()
            done_b += 1; sfx_cnt += c; sfx_bytes += sz
            if done_b % 15 == 0 or done_b == len(bundles):
                print(f"  [{done_b:3d}/{len(bundles)}] sfx={sfx_cnt} size={sfx_bytes/1024/1024:.1f}MB ({time.time()-t0:.0f}s)", flush=True)

    print(f"\n[FULL AUDIO] DONE! BGM={bgm_ok} ({bgm_bytes/1024/1024:.1f}MB), SFX={sfx_cnt} ({sfx_bytes/1024/1024:.1f}MB) in {time.time()-t0:.1f}s")

if __name__ == "__main__":
    main()
