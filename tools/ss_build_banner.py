#!/usr/bin/env python3
"""Generate Nintendo 3DS CIA banner & SMDH icons for Silksong 3DS (GPLv3).

Outputs:
  - cia/banner.png   (256x128)
  - cia/icon.png     (48x48)
  - cia/banner.wav   (1s silent 22050Hz mono 16-bit PCM)
  - cia/banner.bnr   (via bannertool)
  - cia/icon.icn     (via bannertool)
  - cia/icon_hd.icn  (via bannertool)

If --game-dir / SS_GAME_DIR points to a legally owned PC copy of
Hollow Knight: Silksong, official logo art is composited into the local
banner/icon. Otherwise clean-room crimson/white homebrew art is generated.
"""
import argparse
import os
import shutil
import subprocess
import sys
import wave
from pathlib import Path

from PIL import Image, ImageDraw


def write_silent_wav(path: Path, sample_rate: int = 22050, seconds: float = 1.0) -> None:
    nframes = int(sample_rate * seconds)
    with wave.open(str(path), "wb") as wf:
        wf.setnchannels(1)
        wf.setsampwidth(2)
        wf.setframerate(sample_rate)
        wf.writeframes(b"\x00\x00" * nframes)


def make_cleanroom_art(banner_path: Path, icon_path: Path) -> None:
    # Banner: 256x128 deep crimson radial gradient with minimalist needle motif
    bw, bh = 256, 128
    banner = Image.new("RGBA", (bw, bh), (24, 6, 10, 255))
    dr = ImageDraw.Draw(banner)
    for y in range(bh):
        t = abs(y - bh * 0.5) / (bh * 0.5)
        r = int(84 * (1 - t * 0.72))
        g = int(14 * (1 - t * 0.75))
        b = int(20 * (1 - t * 0.72))
        dr.line([(0, y), (bw, y)], fill=(r, g, b, 255))
    # Subtle silver needle & silk rings
    dr.ellipse((88, 24, 168, 104), outline=(235, 224, 214, 110), width=2)
    dr.ellipse((100, 36, 156, 92), outline=(210, 48, 62, 180), width=2)
    dr.line([(54, 64), (202, 64)], fill=(245, 238, 230, 220), width=3)
    dr.polygon([(202, 64), (186, 56), (186, 72)], fill=(245, 238, 230, 235))
    dr.ellipse((46, 58, 58, 70), outline=(245, 238, 230, 230), width=2)
    dr.text((82, 104), "SILKSONG 3DS", fill=(248, 240, 232, 240))
    banner.save(banner_path)

    # Icon: 48x48 crimson badge with minimalist horned crest silhouette
    iw, ih = 48, 48
    icon = Image.new("RGBA", (iw, ih), (28, 8, 12, 255))
    di = ImageDraw.Draw(icon)
    di.rounded_rectangle((1, 1, 46, 46), radius=8, fill=(96, 18, 28, 255), outline=(240, 225, 215, 220), width=2)
    di.polygon([(14, 8), (19, 24), (24, 20), (29, 24), (34, 8), (32, 29), (24, 38), (16, 29)],
               fill=(248, 244, 238, 255))
    di.ellipse((18, 26, 22, 31), fill=(28, 8, 12, 255))
    di.ellipse((26, 26, 30, 31), fill=(28, 8, 12, 255))
    icon.save(icon_path)


def try_game_art(game_dir: Path, banner_path: Path, icon_path: Path) -> bool:
    aa_dir = game_dir / "Hollow Knight Silksong_Data" / "StreamingAssets" / "aa" / "StandaloneWindows64"
    atlas_p = aa_dir / "atlases_assets_assets" / "sprites" / "_atlases" / "title.spriteatlas.bundle"
    if not atlas_p.is_file():
        return False
    try:
        import warnings
        import UnityPy

        warnings.filterwarnings("ignore")
        UnityPy.config.FALLBACK_UNITY_VERSION = "6000.0.61f1"
        env = UnityPy.load(str(atlas_p))
        logo_im = None
        for obj in env.objects:
            if obj.type.name == "Sprite":
                sp = obj.read()
                nm = getattr(sp, "m_Name", "").lower()
                if "logo" in nm and ("white" in nm or "main" in nm or "silksong" in nm):
                    logo_im = sp.image.convert("RGBA")
                    break
        if logo_im is None:
            return False
        make_cleanroom_art(banner_path, icon_path)
        banner = Image.new("RGBA", (256, 128), (34, 8, 14, 255))
        bbox = logo_im.getbbox()
        if bbox:
            logo_im = logo_im.crop(bbox)
        lw, lh = logo_im.size
        sc = min(232 / max(1, lw), 104 / max(1, lh))
        logo_rs = logo_im.resize((max(1, int(lw * sc)), max(1, int(lh * sc))), Image.LANCZOS)
        banner.alpha_composite(logo_rs, ((256 - logo_rs.width) // 2, (128 - logo_rs.height) // 2))
        banner.save(banner_path)
        return True
    except Exception as exc:
        print(f"[WARN] Could not extract title art ({exc}); using clean-room art.")
        return False


def find_bannertool() -> str:
    bt = shutil.which("bannertool")
    if bt:
        return bt
    cand = Path.home() / ".local" / "bin" / "bannertool"
    if cand.is_file():
        return str(cand)
    return ""


def main() -> None:
    ap = argparse.ArgumentParser(description="Generate CIA banner.bnr, icon.icn, and icon_hd.icn")
    ap.add_argument("--cia-dir", default="cia", help="Output directory (default: cia)")
    ap.add_argument("--game-dir", default=os.environ.get("SS_GAME_DIR", ""),
                    help="Optional PC Hollow Knight: Silksong folder for official logo art")
    args = ap.parse_args()

    cia_dir = Path(args.cia_dir).resolve()
    cia_dir.mkdir(parents=True, exist_ok=True)
    banner_png = cia_dir / "banner.png"
    icon_png = cia_dir / "icon.png"
    banner_wav = cia_dir / "banner.wav"

    used_game = False
    if args.game_dir:
        used_game = try_game_art(Path(args.game_dir).resolve(), banner_png, icon_png)
    if not used_game:
        make_cleanroom_art(banner_png, icon_png)
    write_silent_wav(banner_wav)
    print(f"[BANNER] Generated art ({'official logo' if used_game else 'clean-room'}) in {cia_dir}")

    bannertool = find_bannertool()
    if not bannertool:
        sys.exit(
            "[ERROR] 'bannertool' not found in PATH or ~/.local/bin/bannertool.\n"
            "        Install bannertool (https://github.com/Steveice10/bannertool) to build .bnr/.icn files."
        )

    subprocess.run([
        bannertool, "makebanner",
        "-i", str(banner_png),
        "-a", str(banner_wav),
        "-o", str(cia_dir / "banner.bnr"),
    ], check=True)
    subprocess.run([
        bannertool, "makesmdh",
        "-s", "Silksong 3DS",
        "-l", "Hollow Knight: Silksong 3DS Port",
        "-p", "ss3ds (GPLv3)",
        "-i", str(icon_png),
        "-o", str(cia_dir / "icon.icn"),
    ], check=True)
    subprocess.run([
        bannertool, "makesmdh",
        "-s", "Silksong 3DS HD",
        "-l", "Hollow Knight: Silksong 3DS (New 3DS HD)",
        "-p", "ss3ds (GPLv3)",
        "-i", str(icon_png),
        "-o", str(cia_dir / "icon_hd.icn"),
    ], check=True)
    print(f"[BANNER] Built banner.bnr, icon.icn, icon_hd.icn in {cia_dir}")


if __name__ == "__main__":
    main()
