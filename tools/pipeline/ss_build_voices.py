#!/usr/bin/env python3
"""Extract authentic Hollow Knight: Silksong NPC voice clips, bug cries, and pickup chime
as 22050 Hz mono s16le PCM into:
  - <work>/romfs/audio/*.pcm
  - <work>/romfs_hd/audio/*.pcm
Uses SS_GAME_DIR and SS_WORK_DIR environment variables.
"""
import os
import shutil
import subprocess
import tempfile
import warnings

import UnityPy

warnings.filterwarnings("ignore")
UnityPy.config.FALLBACK_UNITY_VERSION = "6000.0.61f1"

GAME_DIR = os.environ.get("SS_GAME_DIR", "")
WORK = os.environ.get("SS_WORK_DIR", os.path.join(os.getcwd(), "ss3ds_work"))
AA_DIR = os.path.join(GAME_DIR, "Hollow Knight Silksong_Data", "StreamingAssets", "aa", "StandaloneWindows64")

CLIPS = [
    ("voice_pebb.pcm",      "sfxstatic_assets_areamoss.bundle",      "Fixer_talk_01",             1.4),
    ("voice_caretaker.pcm", "sfxstatic_assets_areamoss.bundle",      "Female-NPC-D-Speak-001",    1.4),
    ("voice_pilgrim.pcm",   "sfxstatic_assets_pilgrimslower.bundle", "P_NPC_female_old_talk_01",  1.4),
    ("voice_druid.pcm",     "sfxstatic_assets_areamoss.bundle",      "MD_talk_01",                1.4),
    ("voice_bellshop.pcm",  "sfxstatic_assets_areabell.bundle",      "Courier_talk_01",           1.4),
    ("voice_hermit.pcm",    "sfxstatic_assets_areabell.bundle",      "BH_talk_01",                1.4),
    ("bug_cry1.pcm",        "sfxstatic_assets_pilgrimslower.bundle", "Pilgrim_Groveller_Attack_01", 1.2),
]


def to_pcm(in_bytes: bytes, ext: str, out_path: str, max_sec: float) -> bool:
    with tempfile.NamedTemporaryFile(suffix=ext, delete=False) as tf:
        tf.write(in_bytes)
        tmp_in = tf.name
    try:
        cmd = [
            "ffmpeg", "-y", "-hide_banner", "-loglevel", "error",
            "-i", tmp_in, "-t", f"{max_sec:.2f}",
            "-ac", "1", "-ar", "22050", "-f", "s16le", out_path,
        ]
        r = subprocess.run(cmd, check=False)
        return r.returncode == 0 and os.path.isfile(out_path) and os.path.getsize(out_path) > 0
    finally:
        if os.path.exists(tmp_in):
            os.remove(tmp_in)


def file_to_pcm(in_path: str, out_path: str, max_sec: float) -> bool:
    cmd = [
        "ffmpeg", "-y", "-hide_banner", "-loglevel", "error",
        "-i", in_path, "-t", f"{max_sec:.2f}",
        "-ac", "1", "-ar", "22050", "-f", "s16le", out_path,
    ]
    r = subprocess.run(cmd, check=False)
    return r.returncode == 0 and os.path.isfile(out_path) and os.path.getsize(out_path) > 0


def main():
    sd_dir = os.path.join(WORK, "romfs", "audio")
    hd_dir = os.path.join(WORK, "romfs_hd", "audio")
    os.makedirs(sd_dir, exist_ok=True)
    os.makedirs(hd_dir, exist_ok=True)

    bundle_cache = {}
    for out_name, bname, clip_name, max_sec in CLIPS:
        bp = os.path.join(AA_DIR, bname)
        if not os.path.isfile(bp):
            print(f"  WARN missing bundle: {bname}")
            continue
        if bname not in bundle_cache:
            env = UnityPy.load(bp)
            clips = {}
            for o in env.objects:
                if o.type.name == "AudioClip":
                    try:
                        ac = o.read()
                        clips[ac.m_Name] = ac
                    except Exception:
                        pass
            bundle_cache[bname] = clips

        ac = bundle_cache[bname].get(clip_name)
        if ac is None:
            print(f"  MISS clip {clip_name} in {bname}")
            continue

        samples = ac.samples
        if not samples:
            print(f"  EMPTY samples for {clip_name}")
            continue
        sname, sbytes = next(iter(samples.items()))
        ext = os.path.splitext(sname)[1] or ".wav"
        dst_hd = os.path.join(hd_dir, out_name)
        if to_pcm(sbytes, ext, dst_hd, max_sec):
            shutil.copy2(dst_hd, os.path.join(sd_dir, out_name))
            print(f"  OK {out_name}: {os.path.getsize(dst_hd)//1024} KB (from {clip_name})")
        else:
            print(f"  FAIL ffmpeg {out_name}")

    # bug_cry2.pcm from bone_hunter_child_cry_01.ogg
    cry2_src = os.path.join(hd_dir, "sfx", "bone_hunter_child_cry_01.ogg")
    if os.path.isfile(cry2_src):
        dst_hd = os.path.join(hd_dir, "bug_cry2.pcm")
        if file_to_pcm(cry2_src, dst_hd, 1.2):
            shutil.copy2(dst_hd, os.path.join(sd_dir, "bug_cry2.pcm"))
            print(f"  OK bug_cry2.pcm: {os.path.getsize(dst_hd)//1024} KB (from bone_hunter_child_cry_01.ogg)")
    else:
        print(f"  WARN missing {cry2_src}")

    # pickup.pcm: try a short chime from bind.pcm (first 0.45s = 22050*2*0.45 = 19844 bytes)
    bind_src = os.path.join(hd_dir, "bind.pcm")
    if os.path.isfile(bind_src):
        raw = open(bind_src, "rb").read()
        trimmed = raw[:19844]
        dst_hd = os.path.join(hd_dir, "pickup.pcm")
        with open(dst_hd, "wb") as fp:
            fp.write(trimmed)
        shutil.copy2(dst_hd, os.path.join(sd_dir, "pickup.pcm"))
        print(f"  OK pickup.pcm: {len(trimmed)//1024} KB (trimmed bind.pcm)")
    else:
        print(f"  WARN missing {bind_src}")


if __name__ == "__main__":
    main()
