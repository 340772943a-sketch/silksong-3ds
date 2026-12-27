#!/usr/bin/env python3
"""Extract authentic Silksong cocoon and extra UI sprites into:
  - <work>/romfs/gfx/ss_cocoon.spr     (and romfs_hd/gfx/)
  - <work>/romfs/gfx/ss_extra_ui.spr   (and romfs_hd/gfx/)
Uses SS_GAME_DIR and SS_WORK_DIR environment variables.
"""
import os
import shutil
import struct
import sys
import warnings

from PIL import Image
import UnityPy

_HERE = os.path.dirname(os.path.abspath(__file__))
if _HERE not in sys.path:
    sys.path.insert(0, _HERE)
import texpack

warnings.filterwarnings("ignore")
UnityPy.config.FALLBACK_UNITY_VERSION = "6000.0.61f1"

GAME_DIR = os.environ.get("SS_GAME_DIR", "")
WORK = os.environ.get("SS_WORK_DIR", os.path.join(os.getcwd(), "ss3ds_work"))
AA_DIR = os.path.join(GAME_DIR, "Hollow Knight Silksong_Data", "StreamingAssets", "aa", "StandaloneWindows64")


def fit_max(im: Image.Image, max_dim: int) -> Image.Image:
    im = im.convert("RGBA")
    bbox = im.getbbox()
    if bbox:
        im = im.crop(bbox)
    w, h = im.size
    if max(w, h) > max_dim:
        sc = max_dim / max(w, h)
        im = im.resize((max(1, int(round(w * sc))), max(1, int(round(h * sc)))), Image.LANCZOS)
    return im


def load_bundle_sprites(rel_path: str) -> dict:
    p = os.path.join(AA_DIR, rel_path)
    out = {}
    if not os.path.isfile(p):
        print(f"  WARN missing bundle: {rel_path}")
        return out
    env = UnityPy.load(p)
    for o in env.objects:
        if o.type.name == "Sprite":
            try:
                sp = o.read()
                out[sp.m_Name] = sp.image.convert("RGBA")
            except Exception:
                pass
    return out


def crop_tk2d_from_bundle(rel_path: str, target_names: dict) -> dict:
    """Extract named tk2dSpriteCollection frames from an asset bundle."""
    p = os.path.join(AA_DIR, rel_path)
    out = {}
    if not os.path.isfile(p):
        print(f"  WARN missing bundle: {rel_path}")
        return out
    env = UnityPy.load(p)
    tex_by_pid, mat_to_tex, cols = {}, {}, []
    for o in env.objects:
        if o.type.name == "Texture2D":
            tex_by_pid[o.path_id] = o
        elif o.type.name == "Material":
            try:
                d = o.read_typetree()
                for k, v in d.get("m_SavedProperties", {}).get("m_TexEnvs", []):
                    if k == "_MainTex":
                        mat_to_tex[o.path_id] = v["m_Texture"]["m_PathID"]
            except Exception:
                pass
        elif o.type.name == "MonoBehaviour":
            try:
                d = o.read_typetree()
                if "spriteDefinitions" in d:
                    cols.append(d)
            except Exception:
                pass

    atlas_cache = {}
    for col in cols:
        mats = col.get("materials", [])
        for sdef in col["spriteDefinitions"]:
            sn = sdef.get("name", "").strip()
            if sn not in target_names:
                continue
            mid = sdef.get("materialId", 0)
            if mid >= len(mats):
                continue
            tpid = mat_to_tex.get(mats[mid].get("m_PathID", 0), 0)
            if tpid not in tex_by_pid:
                continue
            if tpid not in atlas_cache:
                atlas_cache[tpid] = tex_by_pid[tpid].read().image.convert("RGBA")
            atl = atlas_cache[tpid]
            uvs = sdef.get("uvs", [])
            if len(uvs) < 4:
                continue
            aw, ah = atl.size
            us = [u["x"] for u in uvs]
            vs = [u["y"] for u in uvs]
            x0 = max(0, int(round(min(us) * aw)))
            x1 = min(aw, int(round(max(us) * aw)))
            y0 = max(0, int(round((1.0 - max(vs)) * ah)))
            y1 = min(ah, int(round((1.0 - min(vs)) * ah)))
            if x1 <= x0 or y1 <= y0:
                continue
            im = atl.crop((x0, y0, x1, y1))
            if sdef.get("flipped", 0):
                im = im.transpose(Image.Transpose.ROTATE_90)
            out[target_names[sn]] = im
    return out


def write_hksp(out_path: str, items: list, maxsize: int = 512) -> None:
    os.makedirs(os.path.dirname(out_path), exist_ok=True)
    frames = []
    names = []
    for ename, im in items:
        names.append((ename, len(frames)))
        frames.append((im, -im.width // 2, -im.height // 2))
    imgs = [f[0] for f in frames]
    pages, place = texpack.pack(imgs, maxsize=maxsize)
    with open(out_path, "wb") as fp:
        fp.write(b"HKSP")
        fp.write(struct.pack("<HHHH", len(pages), len(frames), 0, len(names)))
        for pg in pages:
            raw = texpack.encode(pg, texpack.FMT_RGBA8)
            comp = texpack.rle(raw, 4)
            fp.write(struct.pack("<HHBBHI", pg.width, pg.height, texpack.FMT_RGBA8 | 0x80, 1, 0, len(comp)))
            fp.write(comp)
        for (im, ox, oy), (pi, x, y) in zip(frames, place):
            fp.write(struct.pack("<HHHHHhhH", pi, x, y, im.width, im.height, ox, oy, 1))
        for ename, fi in names:
            fp.write(struct.pack("<32sHH", ename.encode()[:31], fi, 0))
    print(f"Wrote {out_path}: {len(pages)} pages {[p.size for p in pages]}, {len(names)} sprites, {os.path.getsize(out_path)//1024} KB")


def main():
    if not os.path.isdir(AA_DIR):
        sys.exit(f"[ERROR] Invalid SS_GAME_DIR (missing {AA_DIR})")

    # 1. ss_cocoon.spr
    hero_sps = load_bundle_sprites("herostatic_assets_all.bundle")
    cocoon_items = []
    for src, dst, md in [
        ("Hornet_death_pieces_0000s_0001_6", "silk_cocoon", 44),
        ("cocoon_extra_rosaries", "silk_cocoon_rosary", 44),
        ("cocoon_cursed0000", "silk_cocoon_cursed", 44),
    ]:
        if src in hero_sps:
            cocoon_items.append((dst, fit_max(hero_sps[src], md)))
        else:
            print(f"  MISS cocoon sprite: {src}")
    if cocoon_items:
        sd_cocoon = os.path.join(WORK, "romfs", "gfx", "ss_cocoon.spr")
        write_hksp(sd_cocoon, cocoon_items, maxsize=128)
        hd_cocoon = os.path.join(WORK, "romfs_hd", "gfx", "ss_cocoon.spr")
        os.makedirs(os.path.dirname(hd_cocoon), exist_ok=True)
        shutil.copy2(sd_cocoon, hd_cocoon)

    # 2. ss_extra_ui.spr
    extra_items = [("save_icon", Image.new("RGBA", (4, 4), (255, 255, 255, 0)))]

    start_sps = load_bundle_sprites("startscene_assets_all.bundle")
    for src, dst, md in [
        ("Team Cherry Logo_large_chinese", "tc_logo_zh", 167),
        ("Team Cherry Logo_large", "tc_logo_en", 144),
    ]:
        if src in start_sps:
            extra_items.append((dst, fit_max(start_sps[src], md)))

    spool_sps = load_bundle_sprites("silkspoolupgrade_assets_all.bundle")
    for src, dst, md in [
        ("Spool_Upgrade_UI0000", "spool_upg_0", 72),
        ("Spool_Upgrade_UI0008", "spool_upg_2", 72),
        ("Spool_Upgrade_UI0015", "spool_upg_1", 72),
        ("Spool_UI_Fleur_appear0004", "spool_fleur", 48),
    ]:
        if src in spool_sps:
            extra_items.append((dst, fit_max(spool_sps[src], md)))

    prompt_sps = load_bundle_sprites("prompts_assets_all.bundle")
    for src, dst, md in [
        ("UI_tool_slot_extra_sockets_0000_full", "extra_socket_full", 24),
        ("UI_tool_slot_extra_sockets_single", "extra_socket_single", 20),
        ("Crest_Seafarer", "prompt_crest", 64),
        ("Fireball_prompt", "prompt_skill", 64),
    ]:
        if src in prompt_sps:
            extra_items.append((dst, fit_max(prompt_sps[src], md)))

    shop_sps = load_bundle_sprites("shopui_assets_all.bundle")
    if "cursor_swatch_selector0000" in shop_sps:
        extra_items.append(("shop_cursor", fit_max(shop_sps["cursor_swatch_selector0000"], 24)))
    shop_tk = crop_tk2d_from_bundle("shopui_assets_all.bundle", {"Shop_Menu_top0004": "shop_header"})
    if "shop_header" in shop_tk:
        extra_items.append(("shop_header", fit_max(shop_tk["shop_header"], 140)))

    gp_sps = load_bundle_sprites("globalpoolprefabs_assets_all.bundle")
    for src, dst, md in [
        ("map_mark_0000_scarab", "map_scarab", 18),
        ("hit_white", "hit_white", 48),
    ]:
        if src in gp_sps:
            extra_items.append((dst, fit_max(gp_sps[src], md)))

    fx_sps = load_bundle_sprites("sharedeffects_assets_all.bundle")
    if "gate_resize0002" in fx_sps:
        extra_items.append(("gate_fx", fit_max(fx_sps["gate_resize0002"], 48)))

    hp_tk = crop_tk2d_from_bundle("heartpieceupgrade_assets_all.bundle", {"HP_UI_Fleur_appear0004": "mask_upg"})
    if "mask_upg" not in hp_tk:
        hp_tk = crop_tk2d_from_bundle("heartpieceupgrade_assets_all.bundle", {"HP_UI_fuse0004": "mask_upg"})
    if "mask_upg" in hp_tk:
        extra_items.append(("mask_upg", fit_max(hp_tk["mask_upg"], 64)))

    if len(extra_items) > 1:
        sd_extra = os.path.join(WORK, "romfs", "gfx", "ss_extra_ui.spr")
        write_hksp(sd_extra, extra_items, maxsize=512)
        hd_extra = os.path.join(WORK, "romfs_hd", "gfx", "ss_extra_ui.spr")
        os.makedirs(os.path.dirname(hd_extra), exist_ok=True)
        shutil.copy2(sd_extra, hd_extra)


if __name__ == "__main__":
    main()
