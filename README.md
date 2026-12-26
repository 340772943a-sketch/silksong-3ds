# Silksong 3DS (`ss3ds`)

> An open-source Nintendo 3DS / New 3DS homebrew engine port of **Hollow Knight: Silksong** (Base + Bay DLC), licensed under **GNU GPL v3.0**.

> **Legal Notice / 版权声明**
> This repository contains **ONLY clean-room engine source code and asset conversion tools**.
> **ZERO copyrighted game assets** (`.romfs`, sprites, textures, audio, or text) are included.
> You MUST supply your own legally purchased PC copy of *Hollow Knight: Silksong* to build the external `.romfs` data file.

---

## Features / 核心特性

- **612 Playable Rooms + `bay_*` DLC**: Full world geometry, one-way platforms, ladders, breakable vine walls, surface water buoyancy, lanterns, rosary strings, shell shard fossils, and interactive props.
- **Old 3DS (SD) & New 3DS (HD) Dual Editions**:
  - **`ss3ds.cia` + `ss3ds.romfs` (SD)**: 64 MB Legacy memory mode (`MAX_LOADED_TILES = 96`), compatible with **Old 3DS / Old 2DS / New 3DS**.
  - **`ss3ds_hd.cia` + `ss3ds_hd.romfs` (HD)**: 124 MB / 804 MHz New 3DS mode (`MAX_LOADED_TILES = 240`) with 2× HD room layers and 121 HD stereo BGM tracks.
- **Stereoscopic 3D**: True depth-layered parallax (`1 - F` stereoscopy) with dynamic 3D slider switching and floating HUD depth.
- **Authentic Silksong Combat & Systems**:
  - Hornet movement, mid-air Bind healing + `BindBurst Ground`, 8 Crests, 17 Abilities (including 6 Silk Skills), and Merchant Shops.
  - Persistent `SSSV3` save/load (`sdmc:/3ds/ss3ds/save.dat`) with official **Death Silk Cocoon** (`cocoon_extra_rosaries` / `Hornet_death_pieces`).
  - Official **简体中文 / English / Español** localization (menus, dialogues, area banners, and 60+ localized Boss Title Cards).
- **Split Lightweight Architecture**: Tiny `~450 KB` `.cia` executable + external `sdmc:/3ds/ss3ds/ss3ds[_hd].romfs`.

---

## Dependencies / 依赖清单

### 1. Building the RomFS (All Users — Windows / Linux / macOS)
- **Python 3.10+**
- Python packages (`tools/requirements.txt`):
  - `UnityPy >= 1.20.0`
  - `Pillow >= 10.0.0`
  - `numpy >= 1.24.0`
- **FFmpeg** (optional, required for transcoding PC audio to 3DS Ogg Vorbis)
- Your own legally owned PC installation of **Hollow Knight: Silksong**

### 2. Compiling `.cia` Executables from Source (Developers)
- [devkitPro](https://devkitpro.org/) (`3ds-dev`: `devkitARM`, `libctru`, `citro3d`, `citro2d`)
- `makerom` & `bannertool`

---

## Quick Start / 快速开始

### Windows (GUI Tool)
1. Install [Python 3.10+](https://www.python.org/) and run once:
   ```cmd
   pip install -r tools\requirements.txt
   ```
2. Run **`Silksong3DS_RomFS_Builder.exe`** (or compile it from `tools/win_gui/ss3ds_builder_gui.c` with MinGW-w64).
3. Browse to your PC *Hollow Knight: Silksong* folder, choose **New 3DS HD** or **Old 3DS SD**, and click **Build 3DS RomFS**.
4. Copy the files to your 3DS SD card:
   - `SD:/cias/ss3ds_hd.cia` (or `ss3ds.cia` for Old 3DS)
   - `SD:/3ds/ss3ds/ss3ds_hd.romfs` (or `ss3ds.romfs` for Old 3DS)

### Linux / macOS (`make.sh`)
```bash
chmod +x make.sh
# New 3DS HD build:
./make.sh --mode hd --game-dir "/path/to/Hollow Knight Silksong"

# Old 3DS / Old 2DS SD build:
./make.sh --mode sd --game-dir "/path/to/Hollow Knight Silksong"
```

### Building `.cia` from Source
```bash
# Old 3DS / 2DS SD CIA (64 MB mode):
make cia

# New 3DS / New 2DS XL HD CIA (124 MB mode):
make HD=1 cia
```

---

## Acknowledgments / 致谢

- Special thanks to Google's official **[gemini-code-assist](https://github.com/gemini-code-assist)** for assisting with architecture, reverse-engineering, debugging, and cross-platform tooling throughout this project!
- **Team Cherry** for creating *Hollow Knight: Silksong*.
- **devkitPro**, **libctru**, and **citro2d / citro3d** maintainers.
- **hk3ds** for inspiring the split-RomFS 3DS homebrew architecture and stereoscopic depth design.

---

## License

This project is licensed under the **GNU General Public License v3.0 (GPLv3)** — see [LICENSE](LICENSE) for details.
