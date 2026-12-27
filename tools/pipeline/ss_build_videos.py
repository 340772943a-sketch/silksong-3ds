#!/usr/bin/env python3
"""Convert Silksong VideoClip bundles into hk3ds-compatible HKV1 (.hkv) + OGG audio.
.hkv layout (exact hk3ds tools/build_video.py format):
  "HKV1"(4) + u16 width + u16 height + f32 fps + u32 frames + u32 offsets[frames+1] + JPEG frames
Audio: romfs/audio/video_<name>.ogg (mono 22050 Hz OGG Vorbis)
"""
import os, sys, struct, subprocess, tempfile, shutil, glob
import UnityPy

UnityPy.config.FALLBACK_UNITY_VERSION = '6000.0.61f1'
CIN_DIR = os.path.join(os.environ.get("SS_GAME_DIR", ""), "Hollow Knight Silksong_Data", "StreamingAssets", "aa", "StandaloneWindows64", "cinematics_assets_assets", "cinematics", "data")
OUT_VID = os.path.join(os.environ.get("SS_WORK_DIR", os.path.join(os.getcwd(), "ss3ds_work")), "romfs", "video")
OUT_AUD = os.path.join(os.environ.get("SS_WORK_DIR", os.path.join(os.getcwd(), "ss3ds_work")), "romfs", "audio")
os.makedirs(OUT_VID, exist_ok=True)
os.makedirs(OUT_AUD, exist_ok=True)

W, H, FPS, Q = 400, 240, 20, 6  # crisp 400x240, 20fps, compact & silky on 3DS + Citra

WANT = [
    ("intro_cinematic",  "intro_cinematic.asset.bundle"),
    ("bellhart_intro",   "bellhart_intro.asset.bundle"),
    ("city_reveal",      "city_reveal.asset.bundle"),
    ("act_03_intro",     "act_03_intro.asset.bundle"),
    ("lace_battle",      "lace_battle.asset.bundle"),
    ("ending_a",         "ending_a.asset.bundle"),
]

def build_one(name, bundle_fn):
    hkv_path = os.path.join(OUT_VID, f"{name}.hkv")
    ogg_path = os.path.join(OUT_AUD, f"video_{name}.ogg")
    if os.path.exists(hkv_path) and os.path.exists(ogg_path):
        print(f"SKIP {name} (already exists)")
        return
    p = os.path.join(CIN_DIR, bundle_fn)
    if not os.path.exists(p):
        print(f"MISS {bundle_fn}")
        return
    env = UnityPy.load(p)
    vid_bytes = None
    aud_bytes = None
    for obj in env.objects:
        if obj.type.name == "VideoClip":
            vc = obj.read()
            raw = getattr(vc, "m_VideoData", None)
            if raw:
                vid_bytes = bytes(raw)
        elif obj.type.name == "AudioClip":
            ac = obj.read()
            if ac.samples:
                _, aud_bytes = next(iter(ac.samples.items()))
    # Fallback: read .resource stream directly from bundle cab files
    if not vid_bytes:
        for fn, fobj in env.file.files.items():
            if fn.endswith(".resource"):
                vid_bytes = bytes(fobj.bytes)
                break
    if not vid_bytes:
        print(f"FAIL {name}: no video data found")
        return

    tmpd = tempfile.mkdtemp(prefix=f"ssvid_{name}_")
    try:
        vfile = os.path.join(tmpd, "in.bin")
        with open(vfile, "wb") as f:
            f.write(vid_bytes)
        fdir = os.path.join(tmpd, "f")
        os.makedirs(fdir)
        # Extract baseline 4:2:0 JPEG frames at 400x240 letterboxed
        vf = f"fps={FPS},scale={W}:{H}:force_original_aspect_ratio=decrease,pad={W}:{H}:(ow-iw)/2:(oh-ih)/2:black"
        r = subprocess.run([
            "ffmpeg", "-y", "-i", vfile, "-vf", vf,
            "-pix_fmt", "yuvj420p", "-q:v", str(Q),
            os.path.join(fdir, "%05d.jpg")
        ], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        jpegs = sorted(glob.glob(os.path.join(fdir, "*.jpg")))
        if r.returncode != 0 or not jpegs:
            print(f"FAIL {name}: ffmpeg frame extract failed")
            return
        n = len(jpegs)
        hdr_sz = 16 + (n + 1) * 4
        offs = [hdr_sz]
        datas = []
        for jp in jpegs:
            b = open(jp, "rb").read()
            datas.append(b)
            offs.append(offs[-1] + len(b))
        with open(hkv_path, "wb") as f:
            f.write(b"HKV1")
            f.write(struct.pack("<HHfI", W, H, float(FPS), n))
            f.write(struct.pack(f"<{n+1}I", *offs))
            for b in datas:
                f.write(b)

        # Audio: prefer separate AudioClip if present, else video's own audio track
        if aud_bytes:
            afile = os.path.join(tmpd, "aud.wav")
            with open(afile, "wb") as f:
                f.write(aud_bytes)
            subprocess.run(["ffmpeg", "-y", "-i", afile, "-ac", "1", "-ar", "22050", "-c:a", "libvorbis", "-q:a", "2", ogg_path],
                           stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        else:
            subprocess.run(["ffmpeg", "-y", "-i", vfile, "-vn", "-ac", "1", "-ar", "22050", "-c:a", "libvorbis", "-q:a", "2", ogg_path],
                           stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        vmb = os.path.getsize(hkv_path) / (1024 * 1024)
        akb = os.path.getsize(ogg_path) // 1024 if os.path.exists(ogg_path) else 0
        print(f"  OK {name:18s}: {n:4d}f ({n/FPS:5.1f}s) {vmb:5.2f} MB + audio {akb:4d} KB")
    finally:
        shutil.rmtree(tmpd, ignore_errors=True)

if __name__ == "__main__":
    targets = sys.argv[1:]
    for name, fn in WANT:
        if targets and name not in targets:
            continue
        build_one(name, fn)
