#!/usr/bin/env python3
"""Extract multi-variation authentic Hollow Knight: Silksong NPC voice clips,
Hornet voice clips, bug cries, and pickup chime as 22050 Hz mono s16le PCM into:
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
    # 3 distinct variations per major NPC (1.1s cap keeps RAM tight on 3DS)
    ("v_pebb_0.pcm",   "sfxstatic_assets_areamoss.bundle",             "Fixer_talk_01",            1.1),
    ("v_pebb_1.pcm",   "sfxstatic_assets_areamoss.bundle",             "Fixer_talk_02",            1.1),
    ("v_pebb_2.pcm",   "sfxstatic_assets_areamoss.bundle",             "Fixer_talk_03",            1.1),
    ("v_cm_0.pcm",     "sfxstatic_assets_areamossareatutorial.bundle", "CM_talk_01",               1.1),
    ("v_cm_1.pcm",     "sfxstatic_assets_areamossareatutorial.bundle", "CM_talk_02",               1.1),
    ("v_cm_2.pcm",     "sfxstatic_assets_areamossareatutorial.bundle", "CM_talk_03",               1.1),
    ("v_shakra_0.pcm", "sfxstatic_assets_mapper.bundle",               "Shakra_talk_01",           1.1),
    ("v_shakra_1.pcm", "sfxstatic_assets_mapper.bundle",               "Shakra_talk_02",           1.1),
    ("v_shakra_2.pcm", "sfxstatic_assets_mapper.bundle",               "Shakra_talk_03",           1.1),
    ("v_pilg_0.pcm",   "sfxstatic_assets_pilgrimslower.bundle",        "P_NPC_female_old_talk_01", 1.1),
    ("v_pilg_1.pcm",   "sfxstatic_assets_pilgrimslower.bundle",        "P_NPC_female_old_talk_02", 1.1),
    ("v_pilg_2.pcm",   "sfxstatic_assets_pilgrimslower.bundle",        "P_NPC_female_old_talk_03", 1.1),
    ("v_druid_0.pcm",  "sfxstatic_assets_areamoss.bundle",             "MD_talk_01",               1.1),
    ("v_druid_1.pcm",  "sfxstatic_assets_areamoss.bundle",             "MD_talk_02",               1.1),
    ("v_druid_2.pcm",  "sfxstatic_assets_areamoss.bundle",             "MD_talk_03",               1.1),
    ("v_bell_0.pcm",   "sfxstatic_assets_areabell.bundle",             "Courier_talk_01",          1.1),
    ("v_bell_1.pcm",   "sfxstatic_assets_areabell.bundle",             "Courier_talk_02",          1.1),
    ("v_bell_2.pcm",   "sfxstatic_assets_areabell.bundle",             "Courier_talk_03",          1.1),
    ("v_herm_0.pcm",   "sfxstatic_assets_areabell.bundle",             "BH_talk_01",               1.1),
    ("v_herm_1.pcm",   "sfxstatic_assets_areabell.bundle",             "BH_talk_02",               1.1),
    ("v_herm_2.pcm",   "sfxstatic_assets_areabell.bundle",             "BH_talk_03",               1.1),
    ("v_forge_0.pcm",  "sfxstatic_assets_areadocks.bundle",            "Forge_D_talk_01",          1.1),
    ("v_forge_1.pcm",  "sfxstatic_assets_areadocks.bundle",            "Forge_D_talk_02",          1.1),
    ("v_forge_2.pcm",  "sfxstatic_assets_areadocks.bundle",            "Forge_D_talk_03",          1.1),
    ("v_hornet_0.pcm", "sfxstaticpatch_assets_areabay.bundle",         "Hornet_Talk_Loud1",        1.1),
    ("v_hornet_1.pcm", "sfxstaticpatch_assets_areabay.bundle",         "Hornet_Talk_Stern1",       1.1),
    ("bug_cry1.pcm",   "sfxstatic_assets_pilgrimslower.bundle",        "Pilgrim_Groveller_Attack_01", 1.1),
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
    ok = 0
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
            continue
        sname, sbytes = next(iter(samples.items()))
        ext = os.path.splitext(sname)[1] or ".wav"
        dst_hd = os.path.join(hd_dir, out_name)
        if to_pcm(sbytes, ext, dst_hd, max_sec):
            shutil.copy2(dst_hd, os.path.join(sd_dir, out_name))
            ok += 1

    cry2_src = os.path.join(hd_dir, "sfx", "bone_hunter_child_cry_01.ogg")
    if os.path.isfile(cry2_src):
        dst_hd = os.path.join(hd_dir, "bug_cry2.pcm")
        if file_to_pcm(cry2_src, dst_hd, 1.1):
            shutil.copy2(dst_hd, os.path.join(sd_dir, "bug_cry2.pcm"))
            ok += 1

    bind_src = os.path.join(hd_dir, "bind.pcm")
    if os.path.isfile(bind_src):
        trimmed = open(bind_src, "rb").read()[:19844]
        dst_hd = os.path.join(hd_dir, "pickup.pcm")
        with open(dst_hd, "wb") as fp:
            fp.write(trimmed)
        shutil.copy2(dst_hd, os.path.join(sd_dir, "pickup.pcm"))
        ok += 1

    print(f"Extracted {ok} voice/cry/pickup PCM clips.")


if __name__ == "__main__":
    main()
