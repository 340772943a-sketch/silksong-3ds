#!/usr/bin/env python3
"""4-worker unpacker for ALL Silksong static music & ambient tracks into romfs_hd/audio/music/."""
import glob, os, re, subprocess, tempfile, time, warnings
from concurrent.futures import ProcessPoolExecutor
import UnityPy

warnings.filterwarnings("ignore")
UnityPy.config.FALLBACK_UNITY_VERSION = '6000.0.61f1'

BASE = os.path.join(os.environ.get("SS_GAME_DIR", ""), "Hollow Knight Silksong_Data", "StreamingAssets", "aa", "StandaloneWindows64")
OUT  = os.path.join(os.environ.get("SS_WORK_DIR", os.path.join(os.getcwd(), "ss3ds_work")), "romfs_hd", "audio", "music")

def safe_name(s):
    return re.sub(r"[^A-Za-z0-9_.-]+", "_", s).strip("_")[:64] or "track"

def unpack_static(bpath):
    cnt = sz = 0
    try:
        env = UnityPy.load(bpath)
        for o in env.objects:
            if o.type.name != "AudioClip": continue
            try:
                clip = o.read()
                if getattr(clip, "m_Length", 0.0) < 10.0: continue
                out = os.path.join(OUT, safe_name(clip.m_Name) + ".ogg")
                if os.path.exists(out): continue
                for _, raw in clip.samples.items():
                    with tempfile.NamedTemporaryFile(suffix=".wav", delete=False) as tf:
                        tf.write(raw); tmp = tf.name
                    try:
                        subprocess.run(["ffmpeg", "-y", "-i", tmp, "-ac", "2", "-ar", "32000", "-c:a", "libvorbis", "-q:a", "4", out],
                                       check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
                        cnt += 1; sz += os.path.getsize(out)
                    finally:
                        if os.path.exists(tmp): os.unlink(tmp)
                    break
            except Exception:
                continue
    except Exception:
        pass
    return cnt, sz

def main():
    t0 = time.time()
    os.makedirs(OUT, exist_ok=True)
    bundles = sorted(glob.glob(os.path.join(BASE, "audiocuesstatic*.bundle")))
    tot_c = tot_sz = 0
    with ProcessPoolExecutor(max_workers=4) as ex:
        for c, s in ex.map(unpack_static, bundles):
            tot_c += c; tot_sz += s
    print(f"Unpacked {tot_c} full HD stereo music/ambient tracks ({tot_sz/1024/1024:.1f} MB) from {len(bundles)} bundles in {time.time()-t0:.1f}s")

if __name__ == "__main__":
    main()
