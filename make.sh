#!/usr/bin/env bash
# Silksong 3DS (ss3ds) — Cross-platform RomFS & CIA Build Script (Linux / macOS)
# License: GNU GPL v3.0
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
MODE="hd"          # hd (New 3DS, 2x HD) | sd (Old 3DS / 2DS, 64MB-safe)
GAME_DIR=""
OUT_DIR="$SCRIPT_DIR/output"
BUILD_CIA=0

usage() {
  cat <<EOF
Usage: ./make.sh [options]

Options:
  --game-dir <path>   Path to your legally owned PC "Hollow Knight Silksong" install folder
                      (auto-detected from common Steam paths on Linux/macOS if omitted)
  --mode <sd|hd>      Target quality:
                        hd  = New 3DS / New 2DS XL / Citra (2x HD rooms + HD audio, ~1.6 GB) [default]
                        sd  = Old 3DS / Old 2DS / New 3DS  (1x SD rooms, 64MB RAM-safe, ~600 MB)
  --out-dir <path>    Output directory for .romfs (default: ./output)
  --cia               Also compile ss3ds.cia / ss3ds_hd.cia (requires devkitPro + makerom + bannertool)
  -h, --help          Show this help message
EOF
}

while [[ $# -gt 0 ]]; do
  case "$1" in
    --game-dir) GAME_DIR="$2"; shift 2 ;;
    --mode)     MODE="$2"; shift 2 ;;
    --out-dir)  OUT_DIR="$2"; shift 2 ;;
    --cia)      BUILD_CIA=1; shift ;;
    -h|--help)  usage; exit 0 ;;
    *) echo "Unknown option: $1"; usage; exit 1 ;;
  esac
done

if [[ "$MODE" != "sd" && "$MODE" != "hd" ]]; then
  echo "[ERROR] --mode must be 'sd' or 'hd'"
  exit 1
fi

# Auto-detect PC Hollow Knight: Silksong installation on Linux / macOS
if [[ -z "$GAME_DIR" ]]; then
  CANDIDATES=(
    "$HOME/.local/share/Steam/steamapps/common/Hollow Knight Silksong"
    "$HOME/.steam/steam/steamapps/common/Hollow Knight Silksong"
    "$HOME/Library/Application Support/Steam/steamapps/common/Hollow Knight Silksong"
    "$HOME/Games/Hollow Knight Silksong"
  )
  for c in "${CANDIDATES[@]}"; do
    if [[ -d "$c/Hollow Knight Silksong_Data" ]]; then
      GAME_DIR="$c"
      break
    fi
  done
fi

if [[ -z "$GAME_DIR" || ! -d "$GAME_DIR/Hollow Knight Silksong_Data" ]]; then
  echo "[ERROR] Could not locate 'Hollow Knight Silksong_Data'."
  echo "        Pass your Steam/PC install folder with: ./make.sh --game-dir \"/path/to/Hollow Knight Silksong\""
  exit 1
fi

echo "==> Silksong 3DS Builder (mode=$MODE)"
echo "    Game dir : $GAME_DIR"
echo "    Out dir  : $OUT_DIR"

# Check system dependencies
command -v python3 >/dev/null 2>&1 || { echo "[ERROR] python3 is required."; exit 1; }
if ! command -v ffmpeg >/dev/null 2>&1; then
  echo "[WARN] ffmpeg not found in PATH — audio transcoding will be skipped unless ffmpeg is installed."
fi

# Create/update local Python virtualenv
VENV_DIR="$SCRIPT_DIR/.venv"
if [[ ! -d "$VENV_DIR" ]]; then
  echo "==> Creating Python virtual environment..."
  python3 -m venv "$VENV_DIR"
fi
"$VENV_DIR/bin/pip" install -q --upgrade pip
"$VENV_DIR/bin/pip" install -q -r "$SCRIPT_DIR/tools/requirements.txt"

mkdir -p "$OUT_DIR"
echo "==> Extracting & packing $MODE RomFS (this uses your own PC Silksong files)..."
"$VENV_DIR/bin/python" "$SCRIPT_DIR/tools/ss_build_romfs.py" \
  --game-dir "$GAME_DIR" \
  --mode "$MODE" \
  --out-dir "$OUT_DIR"

if [[ "$BUILD_CIA" -eq 1 ]]; then
  echo "==> Building 3DS CIA..."
  if [[ -z "${DEVKITARM:-}" ]]; then
    echo "[ERROR] DEVKITARM is not set. Install devkitPro (3ds-dev) to compile .cia."
    exit 1
  fi
  if [[ "$MODE" == "hd" ]]; then
    make -C "$SCRIPT_DIR" HD=1 cia
    cp -f "$SCRIPT_DIR/ss3ds_hd.cia" "$OUT_DIR/"
  else
    make -C "$SCRIPT_DIR" cia
    cp -f "$SCRIPT_DIR/ss3ds.cia" "$OUT_DIR/"
  fi
fi

echo ""
echo "==> Done! Copy to your 3DS SD card:"
if [[ "$MODE" == "hd" ]]; then
  echo "    SD:/3ds/ss3ds/ss3ds_hd.romfs"
  echo "    SD:/cias/ss3ds_hd.cia"
else
  echo "    SD:/3ds/ss3ds/ss3ds.romfs"
  echo "    SD:/cias/ss3ds.cia"
fi
