# Silksong 3DS — Community Release Posts

---

## 中文版（适用于 3DS吧 / B站专栏 / V2EX / 机核 / 开源社区）

**标题：【开源自制移植】我把《空洞骑士：丝之歌》移植到了任天堂 3DS（支持裸眼 3D / 老 3DS 标清版 & New 3DS 高清版 / 官方简中，GPLv3 开源）**

大家好！最近参考 `hk3ds` 的分离式 RomFS 架构，为任天堂 3DS 做了一套《空洞骑士：丝之歌》（本体 + `bay_*` DLC）的自制引擎移植项目 **Silksong 3DS (`ss3ds`)**，现已以 **GNU GPL v3.0** 协议在 GitHub 完全开源！

### 核心特性
- **612 个可玩房间 + `bay_*` DLC 全覆盖**：完整地形碰撞、单向平台、攀爬梯子、可砍藤蔓墙（1:1 复刻原版 `Moss Vine Cluster`）、水面浮力、灯笼/念珠串/壳片化石/石碑等房间元素。
- **双版本适配（老 3DS 也能玩）**：
  - **老 3DS / 老 2DS 标清版（`ss3ds.cia` + `ss3ds.romfs`）**：64MB Legacy 内存模式 + 轻量化 LRU 图块缓存（96 块）。
  - **New 3DS / New 2DS XL / Citra 高清版（`ss3ds_hd.cia` + `ss3ds_hd.romfs`）**：124MB / 804MHz 模式，2× 高清房间贴图 + 121 首高清立体声 BGM。
- **裸眼 3D 立体纵深**：支持拨动 3D 滑块实时切换，多层场景按原版视差公式（`1 - F`）自然分层，HUD 悬浮于前景层。
- **原版战斗与系统**：空中缚丝回血、8 种纹章、17 项能力（含 6 种灵丝技）、商人商店、原版死亡丝茧（含念珠/纯白双形态）、`SSSV3` 持久存档、60+ Boss 官方简中/英/西三语标题卡与原版 UI/HUD。
- **跨平台一键解包工具链**：
  - 仓库**完全不含任何版权素材或 RomFS**，需使用你自己正版购买的 PC《丝之歌》生成数据；
  - Windows 提供原生图形化 **`Silksong3DS_RomFS_Builder.exe`**，Linux / macOS 提供一键脚本 **`./make.sh`**。

### 项目地址与致谢
- **GitHub 开源仓库**：https://github.com/340772943a-sketch/silksong-3ds
- 特别致谢 Google 官方的 **[gemini-code-assist](https://github.com/gemini-code-assist)** 在逆向分析、引擎开发、跨平台工具链构建与问题排查中的大力协助，同时也致敬 Team Cherry、devkitPro 与 `hk3ds`！

---

## English Version (for GBAtemp / r/3dshacks / 3DS Homebrew Communities)

**Title: [Release] Silksong 3DS v1.0.0 — Open-Source Hollow Knight: Silksong Homebrew Port for Old & New 3DS (Stereoscopic 3D, 612 Rooms + DLC, GPLv3)**

Hi everyone! I'm excited to share **Silksong 3DS (`ss3ds`)**, an open-source (GPLv3) Nintendo 3DS / New 3DS homebrew engine port of *Hollow Knight: Silksong* (base game + `bay_*` DLC).

### Highlights
- **Dual Editions**:
  - **Old 3DS / Old 2DS SD Edition (`ss3ds.cia`)**: 64 MB Legacy memory mode (`MAX_LOADED_TILES = 96`).
  - **New 3DS / New 2DS XL / Citra HD Edition (`ss3ds_hd.cia`)**: 124 MB / 804 MHz mode with 2× HD room layers and 121 stereo BGM tracks.
- **Stereoscopic 3D**: True multi-layer parallax depth (`1 - F`) with live 3D slider switching and floating HUD depth.
- **612 Rooms + DLC & Authentic Systems**: Mid-air Bind healing, 8 Crests, 17 Abilities (including 6 Silk Skills), Merchant Shops, persistent `SSSV3` saves with authentic Death Silk Cocoons, and official EN / ZH / ES localization (including 60+ localized Boss Title Cards).
- **Clean-Room & Cross-Platform Builder**:
  - **Zero copyrighted assets** are hosted in the repository — bring your own legally owned PC copy of *Hollow Knight: Silksong*.
  - Includes a native **Windows GUI Builder (`Silksong3DS_RomFS_Builder.exe`)** and a Linux/macOS one-click **`./make.sh`** script.

### Repository & Credits
- **GitHub**: https://github.com/340772943a-sketch/silksong-3ds
- Special thanks to Google's official **[gemini-code-assist](https://github.com/gemini-code-assist)**, Team Cherry, devkitPro/citro2d, and `hk3ds`!
