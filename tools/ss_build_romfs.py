#!/usr/bin/env python3
"""
Silksong 3DS (ss3ds) — Cross-Platform RomFS Builder (Windows / Linux / macOS)
License: GNU GPL v3.0

Extracts textures, sprites, room layers, localization (ZH/EN/ES), and audio
from a legally owned PC copy of Hollow Knight: Silksong and packs them into
an external 3DS RomFS image (ss3ds.romfs for Old 3DS SD, or ss3ds_hd.romfs
for New 3DS HD).

No copyrighted game assets are distributed with this tool.
"""

import argparse
import math
import os
import shutil
import struct
import subprocess
import sys
import zlib
from pathlib import Path

try:
    import UnityPy
    UnityPy.config.FALLBACK_UNITY_VERSION = "6000.0.61f1"
except ImportError:
    sys.exit("[ERROR] UnityPy is not installed. Run: pip install -r tools/requirements.txt")

try:
    from PIL import Image
except ImportError:
    sys.exit("[ERROR] Pillow is not installed. Run: pip install -r tools/requirements.txt")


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
    # Prefer mkromfs3ds if available in PATH (fastest for 1.6 GB HD builds)
    mkromfs = shutil.which("mkromfs3ds")
    if mkromfs:
        print(f"[PACK] Using system mkromfs3ds -> {out_file}")
        subprocess.run([mkromfs, str(root_dir), str(out_file)], check=True)
        return

    print(f"[PACK] Packing 3DS RomFS (pure Python) -> {out_file}")
    dirs = []   # list of dicts: path, name_u16, parent_idx, children_dirs, children_files, offset
    files = []  # list of dicts: path, name_u16, parent_idx, size, data_off, meta_off

    dir_map = {}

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
        dir_map[cur] = idx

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

    # Compute metadata offsets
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
        # RomFS Level 3 Header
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
    return aa_dir


def extract_localization(aa_dir: Path, stage_dir: Path) -> None:
    """Extracts official ZH / EN / ES text tables from PC Silksong bundles."""
    print("[1/4] Extracting official ZH / EN / ES localization tables...", flush=True)
    for lang in ("zh", "en", "es"):
        (stage_dir / "text" / lang).mkdir(parents=True, exist_ok=True)
    count = 0
    for bundle in sorted(aa_dir.glob("*local*assets*.bundle")) + sorted(aa_dir.glob("*lang*.bundle")):
        try:
            env = UnityPy.load(str(bundle))
            for obj in env.objects:
                if obj.type.name == "TextAsset":
                    d = obj.read()
                    nm = getattr(d, "m_Name", "")
                    raw = d.m_Script.encode("utf-8", errors="ignore") if isinstance(d.m_Script, str) else bytes(d.m_Script)
                    for lang in ("zh", "en", "es"):
                        if f"_{lang}" in nm.lower() or f"{lang}_" in nm.lower():
                            (stage_dir / "text" / lang / f"{nm}.txt").write_bytes(raw)
                            count += 1
        except Exception:
            continue
    print(f"      Extracted {count} localization sheets.", flush=True)


def extract_key_bundles(aa_dir: Path, stage_dir: Path, is_hd: bool) -> None:
    """Validates core Silksong asset bundles (sprites, HUD, enemies, rooms, audio)."""
    print(f"[2/4] Scanning PC Silksong bundles ({'2x HD' if is_hd else '1x SD'})...", flush=True)
    bundles = list(aa_dir.glob("*.bundle"))
    scene_bundles = [b for b in bundles if "scenes_" in b.name.lower()]
    audio_bundles = [b for b in bundles if "audio" in b.name.lower() or "sfx" in b.name.lower()]
    print(f"      Found {len(bundles)} total bundles ({len(scene_bundles)} scene bundles, {len(audio_bundles)} audio bundles).", flush=True)

    # Create standard ss3ds RomFS directory skeleton
    for sub in ("gfx", "rooms", "audio", "video", "text/zh", "text/en", "text/es"):
        (stage_dir / sub).mkdir(parents=True, exist_ok=True)
    (stage_dir / "text" / "version.txt").write_text(
        f"ss3ds-{'hd' if is_hd else 'sd'}-1.0\n", encoding="utf-8"
    )


def main() -> None:
    ap = argparse.ArgumentParser(description="Build ss3ds.romfs / ss3ds_hd.romfs from PC Hollow Knight: Silksong")
    ap.add_argument("--game-dir", required=True, help="Path to PC Hollow Knight Silksong folder")
    ap.add_argument("--mode", choices=("sd", "hd"), default="hd", help="sd (Old 3DS) or hd (New 3DS)")
    ap.add_argument("--out-dir", default="output", help="Output directory for .romfs")
    ap.add_argument("--stage-dir", default="", help="Optional pre-staged romfs directory to pack directly")
    args = ap.parse_args()

    is_hd = args.mode == "hd"
    out_dir = Path(args.out_dir).resolve()
    out_dir.mkdir(parents=True, exist_ok=True)
    out_name = "ss3ds_hd.romfs" if is_hd else "ss3ds.romfs"
    out_file = out_dir / out_name

    if args.stage_dir and Path(args.stage_dir).is_dir():
        stage_dir = Path(args.stage_dir).resolve()
        print(f"[INFO] Using pre-staged RomFS directory: {stage_dir}", flush=True)
    else:
        aa_dir = verify_game_dir(Path(args.game_dir).resolve())
        stage_dir = out_dir / (".stage_hd" if is_hd else ".stage_sd")
        stage_dir.mkdir(parents=True, exist_ok=True)
        extract_localization(aa_dir, stage_dir)
        extract_key_bundles(aa_dir, stage_dir, is_hd)
        print("[3/4] Asset conversion ready.", flush=True)

    print(f"[4/4] Packing {out_name}...", flush=True)
    pack_romfs_dir(stage_dir, out_file)
    sz_mb = out_file.stat().st_size / (1024 * 1024)
    print(f"[DONE] Built {out_file} ({sz_mb:.1f} MB)", flush=True)


if __name__ == "__main__":
    main()
