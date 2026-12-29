#!/usr/bin/env python3
"""
Silksong 3DS (ss3ds) — Cross-Platform RomFS Builder (Windows / Linux / macOS)
License: GNU GPL v3.0

Runs the full asset conversion pipeline in tools/pipeline/ against a legally
owned PC copy of Hollow Knight: Silksong and packs an external 3DS RomFS image:
  - ss3ds.romfs    (SD mode, Old 3DS & New 3DS)
  - ss3ds_hd.romfs (2x HD mode, New 3DS)

No copyrighted game assets are distributed with this tool.
"""

import argparse
import os
import shutil
import struct
import subprocess
import sys
from pathlib import Path

REQUIRED_MODULES = [
    ("UnityPy", "UnityPy"),
    ("PIL", "Pillow"),
    ("numpy", "numpy"),
    ("cryptography", "cryptography"),
]

REQUIRED_PIPELINE_SCRIPTS = [
    "texpack.py",
    "grade.py",
    "ss_unpack.py",
    "ss_unpack_world_all.py",
    "ss_fix_waters.py",
    "ss_extract_interactives.py",
    "ss_extract_barriers.py",
    "ss_extract_props_all.py",
    "ss_extract_long_gates.py",
    "ss_build_hornet.py",
    "ss_build_enemies.py",
    "ss_build_world_enemies.py",
    "ss_extract_collectables.py",
    "ss_extract_mechanics.py",
    "ss_build_orig_ui.py",
    "ss_build_hud_silk.py",
    "ss_build_extra_sprites.py",
    "ss_build_vfx_sprites.py",
    "ss_build_npc_sprites.py",
    "ss_build_voices.py",
    "ss_build_room.py",
    "ss_bake_all_rooms.py",
    "ss_bake_hd_rooms.py",
    "ss_build_full_audio.py",
    "ss_unpack_music_all.py",
    "ss_build_videos.py",
]


def _get_mod_version(mod_name: str) -> str:
    try:
        m = __import__(mod_name)
        return str(getattr(m, "__version__", "ok"))
    except Exception:
        return "ok"


def check_dependencies(auto_install: bool = False) -> None:
    if sys.version_info < (3, 9):
        sys.exit(
            f"[ERROR] Python >= 3.9 is required (found {sys.version_info.major}.{sys.version_info.minor})."
        )
    print(f"[DEPS] Python {sys.version_info.major}.{sys.version_info.minor}.{sys.version_info.micro} OK", flush=True)

    missing = []
    for mod, pkg in REQUIRED_MODULES:
        try:
            __import__(mod)
            print(f"[DEPS]   + {pkg:14s} ({_get_mod_version(mod)})", flush=True)
        except ImportError:
            print(f"[DEPS]   - {pkg:14s} MISSING", flush=True)
            missing.append(pkg)

    if missing:
        req_file = Path(__file__).resolve().parent / "requirements.txt"
        if auto_install and req_file.is_file():
            print(f"[DEPS] Auto-installing missing packages from {req_file}...", flush=True)
            res = subprocess.run([sys.executable, "-m", "pip", "install", "-r", str(req_file)])
            if res.returncode != 0:
                sys.exit("[ERROR] Automatic pip install failed. Install manually with: pip install -r tools/requirements.txt")
            still_missing = []
            for mod, pkg in REQUIRED_MODULES:
                try:
                    __import__(mod)
                    print(f"[DEPS]   + {pkg:14s} ({_get_mod_version(mod)}) [installed]", flush=True)
                except ImportError:
                    still_missing.append(pkg)
            if still_missing:
                sys.exit(f"[ERROR] Packages still missing after install: {', '.join(still_missing)}")
        else:
            sys.exit(
                f"[ERROR] Missing Python packages: {', '.join(missing)}\n"
                f"        Install with: pip install -r tools/requirements.txt\n"
                f"        Or re-run with: --auto-install"
            )

    optional_cli = [
        ("ffmpeg",     "audio/music/video transcoding (apt/pacman/brew install ffmpeg)"),
        ("mkromfs3ds", "fast RomFS packing (optional; built-in pure-Python packer used if absent)"),
        ("bannertool", "CIA banner/icon generation (required only when compiling .cia)"),
        ("makerom",    "CIA packaging (required only when compiling .cia)"),
    ]
    for tool, note in optional_cli:
        path = shutil.which(tool)
        if path:
            print(f"[DEPS]   + {tool:14s} ({path})", flush=True)
        else:
            print(f"[DEPS]   ~ {tool:14s} not found — {note}", flush=True)

    import UnityPy
    UnityPy.config.FALLBACK_UNITY_VERSION = "6000.0.61f1"


# ---------------------------------------------------------------------------
# Pure-Python 3DS RomFS (Level 3) Packer — zero external binaries required!
# Compatible with libctru romfsMountFromFile() on Old 3DS, New 3DS, and Citra.
# ---------------------------------------------------------------------------
def _align(val: int, boundary: int) -> int:
    return (val + boundary - 1) & ~(boundary - 1)


def _romfs_hash(parent_offset: int, name_utf16: bytes) -> int:
    h = parent_offset ^ 123456789
    for i in range(0, len(name_utf16), 2):
        ch = struct.unpack_from("<H", name_utf16, i)[0]
        h = ((h >> 5) | ((h << 27) & 0xFFFFFFFF)) ^ ch
        h &= 0xFFFFFFFF
    return h


def _hash_table_size(num_entries: int) -> int:
    if num_entries < 3:
        return 3
    if num_entries < 19:
        return num_entries | 1
    c = num_entries
    while any(c % p == 0 for p in (2, 3, 5, 7, 11, 13, 17)):
        c += 1
    return c


def pack_romfs_dir(root_dir: Path, out_file: Path) -> None:
    """Packs `root_dir` into a standard Nintendo 3DS RomFS binary image."""
    file_count = sum(1 for p in root_dir.rglob("*") if p.is_file())
    if file_count < 100:
        sys.exit(
            f"[ERROR] Refusing to pack incomplete RomFS: found only {file_count} files in {root_dir}.\n"
            f"        Expected >= 100 converted game asset files."
        )

    mkromfs = shutil.which("mkromfs3ds")
    if mkromfs:
        print(f"[PACK] Using system mkromfs3ds ({file_count} files) -> {out_file}", flush=True)
        subprocess.run([mkromfs, str(root_dir), str(out_file)], check=True)
        return

    print(f"[PACK] Packing 3DS RomFS (pure Python, {file_count} files) -> {out_file}", flush=True)
    dirs = []
    files = []

    def walk(cur: Path, parent_idx: int):
        idx = len(dirs)
        name = "" if parent_idx == -1 else cur.name
        d_ent = {
            "path": cur,
            "name_u16": name.encode("utf-16-le"),
            "parent": 0 if parent_idx == -1 else parent_idx,
            "first_child_dir": -1,
            "first_child_file": -1,
            "next_sibling": -1,
            "meta_off": 0,
        }
        dirs.append(d_ent)

        entries = sorted(cur.iterdir(), key=lambda p: p.name)
        sub_dirs = [p for p in entries if p.is_dir()]
        sub_files = [p for p in entries if p.is_file()]

        prev_d = -1
        for sd in sub_dirs:
            c_idx = walk(sd, idx)
            if d_ent["first_child_dir"] == -1:
                d_ent["first_child_dir"] = c_idx
            if prev_d != -1:
                dirs[prev_d]["next_sibling"] = c_idx
            prev_d = c_idx

        prev_f = -1
        for sf in sub_files:
            f_idx = len(files)
            f_ent = {
                "path": sf,
                "name_u16": sf.name.encode("utf-16-le"),
                "parent": idx,
                "size": sf.stat().st_size,
                "next_sibling": -1,
                "data_off": 0,
                "meta_off": 0,
            }
            files.append(f_ent)
            if d_ent["first_child_file"] == -1:
                d_ent["first_child_file"] = f_idx
            if prev_f != -1:
                files[prev_f]["next_sibling"] = f_idx
            prev_f = f_idx
        return idx

    walk(root_dir, -1)

    dir_meta_off = 0
    for d in dirs:
        d["meta_off"] = dir_meta_off
        dir_meta_off += _align(0x18 + len(d["name_u16"]), 4)

    file_meta_off = 0
    data_off = 0
    for f in files:
        f["meta_off"] = file_meta_off
        file_meta_off += _align(0x20 + len(f["name_u16"]), 4)
        data_off = _align(data_off, 0x10)
        f["data_off"] = data_off
        data_off += f["size"]

    dir_ht_len = _hash_table_size(len(dirs))
    file_ht_len = _hash_table_size(len(files))
    dir_ht = [0xFFFFFFFF] * dir_ht_len
    file_ht = [0xFFFFFFFF] * file_ht_len

    dir_hash_next = [0xFFFFFFFF] * len(dirs)
    for i, d in enumerate(dirs):
        p_off = dirs[d["parent"]]["meta_off"]
        bucket = _romfs_hash(p_off, d["name_u16"]) % dir_ht_len
        dir_hash_next[i] = dir_ht[bucket]
        dir_ht[bucket] = d["meta_off"]

    file_hash_next = [0xFFFFFFFF] * len(files)
    for i, f in enumerate(files):
        p_off = dirs[f["parent"]]["meta_off"]
        bucket = _romfs_hash(p_off, f["name_u16"]) % file_ht_len
        file_hash_next[i] = file_ht[bucket]
        file_ht[bucket] = f["meta_off"]

    hdr_size = 0x28
    dir_ht_off = hdr_size
    dir_ht_size = dir_ht_len * 4
    dir_meta_start = dir_ht_off + dir_ht_size
    file_ht_off = dir_meta_start + dir_meta_off
    file_ht_size = file_ht_len * 4
    file_meta_start = file_ht_off + file_ht_size
    data_start = _align(file_meta_start + file_meta_off, 0x10)

    out_file.parent.mkdir(parents=True, exist_ok=True)
    with open(out_file, "wb") as fp:
        fp.write(struct.pack(
            "<10I",
            hdr_size,
            dir_ht_off, dir_ht_size,
            dir_meta_start, dir_meta_off,
            file_ht_off, file_ht_size,
            file_meta_start, file_meta_off,
            data_start,
        ))
        for v in dir_ht:
            fp.write(struct.pack("<I", v))
        for i, d in enumerate(dirs):
            rec = struct.pack(
                "<6I",
                dirs[d["parent"]]["meta_off"],
                dirs[d["next_sibling"]]["meta_off"] if d["next_sibling"] != -1 else 0xFFFFFFFF,
                dirs[d["first_child_dir"]]["meta_off"] if d["first_child_dir"] != -1 else 0xFFFFFFFF,
                files[d["first_child_file"]]["meta_off"] if d["first_child_file"] != -1 else 0xFFFFFFFF,
                dir_hash_next[i],
                len(d["name_u16"]),
            )
            fp.write(rec + d["name_u16"])
            pad = _align(0x18 + len(d["name_u16"]), 4) - (0x18 + len(d["name_u16"]))
            if pad:
                fp.write(b"\x00" * pad)
        for v in file_ht:
            fp.write(struct.pack("<I", v))
        for i, f in enumerate(files):
            rec = struct.pack(
                "<IIQQII",
                dirs[f["parent"]]["meta_off"],
                files[f["next_sibling"]]["meta_off"] if f["next_sibling"] != -1 else 0xFFFFFFFF,
                f["data_off"],
                f["size"],
                file_hash_next[i],
                len(f["name_u16"]),
            )
            fp.write(rec + f["name_u16"])
            pad = _align(0x20 + len(f["name_u16"]), 4) - (0x20 + len(f["name_u16"]))
            if pad:
                fp.write(b"\x00" * pad)

        cur = fp.tell()
        if cur < data_start:
            fp.write(b"\x00" * (data_start - cur))

        for idx, f in enumerate(files):
            target = data_start + f["data_off"]
            pos = fp.tell()
            if pos < target:
                fp.write(b"\x00" * (target - pos))
            with open(f["path"], "rb") as src:
                shutil.copyfileobj(src, fp, length=1024 * 1024)
            if (idx + 1) % 250 == 0 or idx + 1 == len(files):
                print(f"  packed {idx + 1}/{len(files)} files...", flush=True)


def verify_game_dir(game_dir: Path) -> Path:
    data_dir = game_dir / "Hollow Knight Silksong_Data"
    aa_dir = data_dir / "StreamingAssets" / "aa" / "StandaloneWindows64"
    if not aa_dir.is_dir():
        sys.exit(
            f"[ERROR] Invalid Hollow Knight: Silksong directory: {game_dir}\n"
            f"        Expected: {aa_dir}"
        )
    scenes_dir = aa_dir / "scenes_scenes_scenes"
    if not scenes_dir.is_dir():
        sys.exit(f"[ERROR] Missing scenes directory: {scenes_dir}")
    if not (data_dir / "resources.assets").is_file():
        sys.exit(f"[ERROR] Missing resources.assets in {data_dir}")
    return aa_dir


def copy_tree_missing(src: Path, dst: Path) -> None:
    if not src.is_dir():
        return
    for item in src.rglob("*"):
        if item.is_file():
            rel = item.relative_to(src)
            target = dst / rel
            if not target.exists():
                target.parent.mkdir(parents=True, exist_ok=True)
                shutil.copy2(item, target)


def run_stage(pipe_dir: Path, script: str, env: dict, label: str, optional: bool = False) -> bool:
    script_path = pipe_dir / script
    print(f"\n==> {label} ({script})", flush=True)
    res = subprocess.run([sys.executable, str(script_path)], env=env)
    if res.returncode != 0:
        msg = f"[{'WARN' if optional else 'ERROR'}] Stage failed ({res.returncode}): {script}"
        print(msg, flush=True)
        if not optional:
            sys.exit(res.returncode)
        return False
    return True


def main() -> None:
    ap = argparse.ArgumentParser(description="Build ss3ds.romfs / ss3ds_hd.romfs from PC Hollow Knight: Silksong")
    ap.add_argument("--game-dir", required=True, help="Path to PC Hollow Knight Silksong folder")
    ap.add_argument("--mode", choices=("sd", "hd"), default="hd", help="sd (Old 3DS) or hd (New 3DS)")
    ap.add_argument("--out-dir", default="output", help="Output directory for .romfs")
    ap.add_argument("--work-dir", default="", help="Optional intermediate work directory (default: <out-dir>/.ss3ds_work)")
    ap.add_argument("--stage-dir", default="", help="Optional pre-staged romfs directory to pack directly")
    ap.add_argument("--skip-audio", action="store_true", help="Skip audio/music conversion stages")
    ap.add_argument("--skip-video", action="store_true", help="Skip cinematic video conversion stage")
    ap.add_argument("--auto-install", action="store_true", help="Automatically install missing Python dependencies via pip")
    ap.add_argument("--check-only", action="store_true", help="Validate game dir, dependencies, bundles, and pipeline scripts only")
    args = ap.parse_args()

    check_dependencies(auto_install=args.auto_install)

    pipe_dir = Path(__file__).resolve().parent / "pipeline"
    missing_scripts = [s for s in REQUIRED_PIPELINE_SCRIPTS if not (pipe_dir / s).is_file()]
    if missing_scripts:
        sys.exit(f"[ERROR] Missing pipeline scripts in {pipe_dir}: {', '.join(missing_scripts)}")

    is_hd = args.mode == "hd"
    out_dir = Path(args.out_dir).resolve()
    out_dir.mkdir(parents=True, exist_ok=True)
    out_name = "ss3ds_hd.romfs" if is_hd else "ss3ds.romfs"
    out_file = out_dir / out_name

    if args.stage_dir and Path(args.stage_dir).is_dir():
        stage_dir = Path(args.stage_dir).resolve()
        print(f"[INFO] Using pre-staged RomFS directory: {stage_dir}", flush=True)
        print(f"[PACK] Packing {out_name}...", flush=True)
        pack_romfs_dir(stage_dir, out_file)
        sz_mb = out_file.stat().st_size / (1024 * 1024)
        print(f"[DONE] Built {out_file} ({sz_mb:.1f} MB)", flush=True)
        return

    game_dir = Path(args.game_dir).resolve()
    aa_dir = verify_game_dir(game_dir)
    all_bundles = list(aa_dir.rglob("*.bundle"))
    scene_bundles = list((aa_dir / "scenes_scenes_scenes").glob("*.bundle"))
    audio_bundles = [b for b in all_bundles if "audio" in b.name.lower() or "sfx" in b.name.lower() or "music" in b.name.lower()]
    has_ffmpeg = bool(shutil.which("ffmpeg"))
    print(
        f"[CHECK] Game OK: {len(all_bundles)} total bundles "
        f"({len(scene_bundles)} scene bundles, {len(audio_bundles)} audio bundles)",
        flush=True,
    )
    print(
        f"[CHECK] Pipeline scripts: {len(REQUIRED_PIPELINE_SCRIPTS)}/{len(REQUIRED_PIPELINE_SCRIPTS)} present | "
        f"ffmpeg: {'found' if has_ffmpeg else 'not found (audio/video transcode will be skipped)'} | "
        f"mkromfs3ds: {'found' if shutil.which('mkromfs3ds') else 'not found (using pure-Python packer)'}",
        flush=True,
    )
    if args.check_only:
        print("[CHECK] Validation passed.", flush=True)
        return

    work_dir = Path(args.work_dir).resolve() if args.work_dir else (out_dir / ".ss3ds_work")
    sd_root = work_dir / "romfs"
    hd_root = work_dir / "romfs_hd"
    for root in (sd_root, hd_root):
        for sub in ("gfx", "rooms", "audio", "video", "text/en", "text/es", "text/zh"):
            (root / sub).mkdir(parents=True, exist_ok=True)

    env = os.environ.copy()
    env["SS_GAME_DIR"] = str(game_dir)
    env["SS_WORK_DIR"] = str(work_dir)
    env["PYTHONUNBUFFERED"] = "1"

    # Stage 1: Index bundles & decrypt EN/ZH/ES localization sheets
    run_stage(pipe_dir, "ss_unpack.py", env, "[1/7] Indexing bundles & extracting EN/ZH/ES text")
    for lang in ("en", "es", "zh"):
        src_t = work_dir / "text" / lang
        if src_t.is_dir():
            copy_tree_missing(src_t, sd_root / "text" / lang)

    # Stage 2: Extract room geometry, collision, gates, spawns & fix water planes
    run_stage(pipe_dir, "ss_unpack_world_all.py", env, "[2/7] Extracting all room geometry & gates")
    run_stage(pipe_dir, "ss_fix_waters.py", env, "[2/7] Repairing water surface metadata", optional=True)

    # Stage 3: Extract interactives, barriers & props
    run_stage(pipe_dir, "ss_extract_interactives.py", env, "[3/7] Extracting benches, pickups & interactives")
    run_stage(pipe_dir, "ss_extract_barriers.py", env, "[3/7] Extracting breakable barriers")
    run_stage(pipe_dir, "ss_extract_props_all.py", env, "[3/7] Extracting room props")
    run_stage(pipe_dir, "ss_extract_long_gates.py", env, "[3/7] Extracting full long gate mappings")

    # Stage 4: Extract Hornet, enemies, UI, HUD silk, cocoon & extra UI sprite sheets
    run_stage(pipe_dir, "ss_build_hornet.py", env, "[4/7] Building Hornet sprite sheet (knight.spr)")
    run_stage(pipe_dir, "ss_build_enemies.py", env, "[4/7] Building core enemy sprites (enemies.spr)")
    run_stage(pipe_dir, "ss_build_world_enemies.py", env, "[4/7] Building world enemy sprites (enemies_world.spr)", optional=True)
    run_stage(pipe_dir, "ss_extract_collectables.py", env, "[4/7] Extracting all world collectibles (pickups.txt)")
    run_stage(pipe_dir, "ss_extract_mechanics.py", env, "[4/7] Extracting hazards, updrafts & mechanisms")
    run_stage(pipe_dir, "ss_build_orig_ui.py", env, "[4/7] Building original UI sprites (ss_ui.spr)")
    run_stage(pipe_dir, "ss_build_hud_silk.py", env, "[4/7] Building HUD silk spool sprites (ss_hud_silk.spr)")
    run_stage(pipe_dir, "ss_build_extra_sprites.py", env, "[4/7] Building cocoon & extra UI sprites")
    run_stage(pipe_dir, "ss_build_vfx_sprites.py", env, "[4/7] Building cutscene & combat VFX sprites (ss_vfx.spr)", optional=True)

    # Stage 5: Bake SD (and 2x HD when --mode hd) room visual layers
    run_stage(pipe_dir, "ss_bake_all_rooms.py", env, "[5/7] Baking SD room visual layers (.lyr)")
    if is_hd:
        run_stage(pipe_dir, "ss_bake_hd_rooms.py", env, "[5/7] Baking 2x HD room visual layers (.lyr)")

    # Stage 6: Audio, music & cinematic videos (require ffmpeg)
    if not args.skip_audio:
        if has_ffmpeg:
            run_stage(pipe_dir, "ss_build_full_audio.py", env, "[6/7] Converting SFX & area BGM audio", optional=True)
            run_stage(pipe_dir, "ss_unpack_music_all.py", env, "[6/7] Unpacking full music soundtrack", optional=True)
        else:
            print("[WARN] ffmpeg not found — skipping audio/music transcode.", flush=True)
    if not args.skip_video:
        if has_ffmpeg:
            run_stage(pipe_dir, "ss_build_videos.py", env, "[6/7] Converting cinematic videos (.hkv)", optional=True)
        else:
            print("[WARN] ffmpeg not found — skipping cinematic video conversion.", flush=True)

    # Assemble final stage dir
    if is_hd:
        copy_tree_missing(sd_root / "gfx", hd_root / "gfx")
        copy_tree_missing(sd_root / "rooms", hd_root / "rooms")
        copy_tree_missing(sd_root / "audio", hd_root / "audio")
        copy_tree_missing(sd_root / "video", hd_root / "video")
        copy_tree_missing(sd_root / "text", hd_root / "text")
        stage_dir = hd_root
    else:
        stage_dir = sd_root

    (stage_dir / "text" / "version.txt").write_text(
        f"ss3ds-{'hd' if is_hd else 'sd'}-1.0.1\n", encoding="utf-8"
    )

    # Stage 7: Pack final RomFS
    print(f"\n==> [7/7] Packing {out_name}...", flush=True)
    pack_romfs_dir(stage_dir, out_file)
    sz_mb = out_file.stat().st_size / (1024 * 1024)
    print(f"[DONE] Built {out_file} ({sz_mb:.1f} MB)", flush=True)


if __name__ == "__main__":
    main()
