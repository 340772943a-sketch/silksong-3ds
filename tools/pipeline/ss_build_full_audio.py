#!/usr/bin/env python3
"""Multi-process full Silksong audio unpacker for ss3ds_hd.romfs:
  - Copies existing core SFX/BGM from romfs/audio/
  - Extracts ALL area & boss BGM tracks (32kHz stereo OGG) from audiocuesstatic*_assets_*.bundle
  - Extracts full SFX library (22050Hz mono OGG) from audiocuesdynamic_assets_*.bundle into romfs_hd/audio/sfx/
"""
import glob, os, re, shutil, subprocess, tempfile, time, warnings
from concurrent.futures import ProcessPoolExecutor, as_completed
import UnityPy

warnings.filterwarnings("ignore")
UnityPy.config.FALLBACK_UNITY_VERSION = '6000.0.61f1'

BASE       = os.path.join(os.environ.get("SS_GAME_DIR", ""), "Hollow Knight Silksong_Data", "StreamingAssets", "aa", "StandaloneWindows64")
SD_AUDIO   = os.path.join(os.environ.get("SS_WORK_DIR", os.path.join(os.getcwd(), "ss3ds_work")), "romfs", "audio")
HD_AUDIO   = os.path.join(os.environ.get("SS_WORK_DIR", os.path.join(os.getcwd(), "ss3ds_work")), "romfs_hd", "audio")
HD_SFX_DIR = os.path.join(HD_AUDIO, "sfx")

# Additional named area & boss BGM tracks (32kHz stereo OGG for HD!)
BGM_TARGETS = [
    ("bgm_menu.ogg",       "audiocuesstatic_assets_menu.bundle"),
    ("bgm_bone.ogg",       "audiocuesstatic_assets_areabone.bundle"),
    ("bgm_docks.ogg",      "audiocuesstatic_assets_areadocks.bundle"),
    ("bgm_greymoor.ogg",   "audiocuesstatic_assets_areagreymoor.bundle"),
    ("bgm_shellwood.ogg",  "audiocuesstatic_assets_areashellwood.bundle"),
    ("bgm_bell.ogg",       "audiocuesstatic_assets_areabell.bundle"),
    ("bgm_song.ogg",       "audiocuesstatic_assets_areasong.bundle"),
    ("bgm_coral.ogg",      "audiocuesstatic_assets_areacoral.bundle"),
    ("bgm_abyss.ogg",      "audiocuesstatic_assets_areaabyss.bundle"),
    ("bgm_bay.ogg",        "audiocuesstaticpatch_assets_areabay.bundle"),
    ("bgm_ant.ogg",        "audiocuesstatic_assets_areaant.bundle"),
    ("bgm_battle.ogg",     "audiocuesstatic_assets_battle.bundle"),
    ("bgm_boss.ogg",       "audiocuesstatic_assets_boss.bundle"),
    ("bgm_lace.ogg",       "audiocuesstatic_assets_laceboss.bundle"),
    ("bgm_clover.ogg",     "audiocuesstatic_assets_areaclover.bundle"),
    ("bgm_cog.ogg",        "audiocuesstatic_assets_areacog.bundle"),
    ("bgm_cradle.ogg",     "audiocuesstatic_assets_areacradle.bundle"),
    ("bgm_library.ogg",    "audiocuesstatic_assets_arealibrary.bundle"),
    ("bgm_slab.ogg",       "audiocuesstatic_assets_areaslab.bundle"),
    ("bgm_swamp.ogg",      "audiocuesstatic_assets_areaswamp.bundle"),
    ("bgm_understore.ogg", "audiocuesstatic_assets_areaunderstore.bundle"),
    ("bgm_ward.ogg",       "audiocuesstatic_assets_areaward.bundle"),
    ("bgm_wisp.ogg",       "audiocuesstatic_assets_areawisp.bundle"),
    ("bgm_aqueduct.ogg",   "audiocuesstatic_assets_areaaqueduct.bundle"),
    ("bgm_arborium.ogg",   "audiocuesstatic_assets_areaarborium.bundle"),
    ("bgm_organ.ogg",      "audiocuesstatic_assets_areaorgan.bundle"),
    ("bgm_peak.ogg",       "audiocuesstatic_assets_areapeak.bundle"),
    ("bgm_wilds.ogg",      "audiocuesstatic_assets_areawilds.bundle"),
]

def safe_name(s):
    s = re.sub(r"[^A-Za-z0-9_.-]+", "_", s).strip("_")
    return s[:64] or "clip"

def encode_ogg(raw_bytes, out_ogg, stereo=False, sr=22050, q=3):
    with tempfile.NamedTemporaryFile(suffix=".wav", delete=False) as tf:
        tf.write(raw_bytes)
        tmp = tf.name
    try:
        subprocess.run(
            ["ffmpeg", "-y", "-i", tmp, "-ac", "2" if stereo else "1", "-ar", str(sr),
             "-c:a", "libvorbis", "-q:a", str(q), out_ogg],
            check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL
        )
    finally:
        if os.path.exists(tmp):
            os.unlink(tmp)

def unpack_bgm_target(item):
    out_name, bname = item
    bpath = os.path.join(BASE, bname)
    out_ogg = os.path.join(HD_AUDIO, out_name)
    if not os.path.exists(bpath):
        # Try dynamic bundle fallback if static doesn't exist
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
                if getattr(clip, "m_Length", 0) < 12.0: continue
                for _, raw in clip.samples.items():
                    if len(raw) > best_len:
                        best_len = len(raw)
                        best_raw = raw
            except Exception:
                continue
        if not best_raw:
            return (out_name, False, 0)
        encode_ogg(best_raw, out_ogg, stereo=True, sr=32000, q=4)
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
    os.makedirs(HD_AUDIO, exist_ok=True)
    os.makedirs(HD_SFX_DIR, exist_ok=True)
    # 1. Copy base audio files
    for fn in os.listdir(SD_AUDIO):
        src = os.path.join(SD_AUDIO, fn)
        if os.path.isfile(src):
            shutil.copy2(src, os.path.join(HD_AUDIO, fn))

    workers = int(os.environ.get("AUDIO_WORKERS", "4"))
    print(f"[FULL AUDIO] Unpacking {len(BGM_TARGETS)} HD stereo BGM tracks with {workers} workers...", flush=True)
    bgm_ok = bgm_bytes = 0
    with ProcessPoolExecutor(max_workers=workers) as ex:
        for nm, ok, sz in ex.map(unpack_bgm_target, BGM_TARGETS):
            if ok: bgm_ok += 1; bgm_bytes += sz
    print(f"  BGM done: {bgm_ok}/{len(BGM_TARGETS)} tracks ({bgm_bytes/1024/1024:.1f} MB) in {time.time()-t0:.0f}s", flush=True)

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
