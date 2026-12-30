#!/usr/bin/env python3
"""Extract authentic Silksong cocoon, extra UI, title, map, prop, FX, and barrier sprites into:
  - <work>/romfs/gfx/ss_cocoon.spr     (and romfs_hd/gfx/)
  - <work>/romfs/gfx/ss_extra_ui.spr   (and romfs_hd/gfx/)
  - <work>/romfs/gfx/ss_title.spr      (and romfs_hd/gfx/)
  - <work>/romfs/gfx/ss_maps.spr       (and romfs_hd/gfx/)
  - <work>/romfs/gfx/ss_props.spr      (and romfs_hd/gfx/)
  - <work>/romfs/gfx/ss_fx.spr         (and romfs_hd/gfx/)
  - <work>/romfs/gfx/ss_barrier.spr    (and romfs_hd/gfx/)
Uses SS_GAME_DIR and SS_WORK_DIR environment variables.
"""
import math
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


def fit_box(im: Image.Image, max_w: int, max_h: int) -> Image.Image:
    im = im.convert("RGBA")
    bbox = im.getbbox()
    if bbox:
        im = im.crop(bbox)
    w, h = im.size
    sc = min(max_w / max(1, w), max_h / max(1, h), 1.0)
    if sc < 1.0:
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


def crop_tk2d_by_ids(rel_path: str, col_name: str, ids: list) -> dict:
    """Extract tk2dSpriteCollection frames by integer spriteId with exact 8-dihedral orientation."""
    p = os.path.join(AA_DIR, rel_path)
    out = {}
    if not os.path.isfile(p):
        print(f"  WARN missing bundle: {rel_path}")
        return out
    env = UnityPy.load(p)
    tex_by_pid, mat_to_tex, target_col = {}, {}, None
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
                if "spriteDefinitions" in d and d.get("spriteCollectionName") == col_name:
                    target_col = d
            except Exception:
                pass
    if target_col is None:
        print(f"  WARN missing tk2d collection '{col_name}' in {rel_path}")
        return out
    mats = target_col.get("materials", [])
    sdefs = target_col["spriteDefinitions"]
    atlas_cache = {}
    for sid in ids:
        if sid < 0 or sid >= len(sdefs):
            continue
        sdef = sdefs[sid]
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
        pos = sdef.get("positions", [])
        if len(uvs) < 4 or len(pos) < 4:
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
        crop = atl.crop((x0, y0, x1, y1))
        pxs = [pt["x"] for pt in pos]
        pys = [pt["y"] for pt in pos]
        wx0, wx1, wy0, wy1 = min(pxs), max(pxs), min(pys), max(pys)

        def corner_uv(tx, ty):
            bi = min(range(4), key=lambda i: abs(pos[i]["x"] - tx) + abs(pos[i]["y"] - ty))
            return uvs[bi]["x"], uvs[bi]["y"]

        u_tl, v_tl = corner_uv(wx0, wy1)
        u_tr, v_tr = corner_uv(wx1, wy1)
        u_bl, v_bl = corner_uv(wx0, wy0)

        def to_dir(du, dv):
            if abs(du) >= abs(dv):
                return (1 if du > 0 else -1, 0)
            return (0, -1 if dv > 0 else 1)

        DIH = {
            ((1, 0), (0, 1)): None,
            ((-1, 0), (0, 1)): Image.FLIP_LEFT_RIGHT,
            ((1, 0), (0, -1)): Image.FLIP_TOP_BOTTOM,
            ((-1, 0), (0, -1)): Image.ROTATE_180,
            ((0, -1), (1, 0)): Image.ROTATE_90,
            ((0, 1), (-1, 0)): Image.ROTATE_270,
            ((0, 1), (1, 0)): Image.TRANSPOSE,
            ((0, -1), (-1, 0)): Image.TRANSVERSE,
        }
        op = DIH.get((to_dir(u_tr - u_tl, v_tr - v_tl), to_dir(u_bl - u_tl, v_bl - v_tl)))
        if op is not None:
            crop = crop.transpose(op)
        # Scale to exact 24 PPU world-unit size for crisp compositing
        dw = max(2, int(round((wx1 - wx0) * 24.0)))
        dh = max(2, int(round((wy1 - wy0) * 24.0)))
        out[sid] = crop.resize((dw, dh), Image.LANCZOS)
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

    # Authentic Team Cherry Silksong Quest / Wish / Objective ornate fleurs & crests
    quest_ui_sps = load_bundle_sprites("atlases_assets_assets/sprites/_atlases/quest_ui.spriteatlas.bundle")
    for src, dst, md in [
        ("Quest_Board_top_fleur0006", "wish_fleur_top", 240),
        ("Quest_Board_bottom_fleur0006", "wish_fleur_bot", 220),
        ("Quest_Board_backing", "quest_board_bg", 320),
    ]:
        if src in quest_ui_sps:
            extra_items.append((dst, fit_max(quest_ui_sps[src], md)))

    fleur_ui_sps = load_bundle_sprites("atlases_assets_assets/sprites/_atlases/titlefleurs.spriteatlas.bundle")
    for src, dst, md in [
        ("Hornet_Title_Fleur_top0010", "goal_fleur_top", 220),
        ("Hornet_Title_Fleur_bot0013", "goal_fleur_bot", 250),
    ]:
        if src in fleur_ui_sps:
            extra_items.append((dst, fit_max(fleur_ui_sps[src], md)))

    wish_icon_sps = load_bundle_sprites("atlases_assets_assets/sprites/_atlases/wish.spriteatlas.bundle")
    if "quest_icon_large__0003_gather_glow" in wish_icon_sps:
        extra_items.append(("wish_emblem", fit_max(wish_icon_sps["quest_icon_large__0003_gather_glow"], 48)))
    for src, dst, md in [
        ("quest_icon_large__0008_gather", "wish_ic_gather", 34),
        ("quest_icon_large__0009_hunt", "wish_ic_hunt", 34),
        ("quest_icon_large__0005_donate", "wish_ic_donate", 34),
        ("quest_icon_large_0006_courier", "wish_ic_courier", 34),
    ]:
        if src in wish_icon_sps:
            extra_items.append((dst, fit_max(wish_icon_sps[src], md)))

    dlg_tk = crop_tk2d_from_bundle("hud_assets_all.bundle", {
        "dialogue_fleur_top0008": "dlg_fleur_top",
        "dialogue_fleur_bottom0008": "dlg_fleur_bot",
        "arrow_down0005": "dlg_arrow",
        "fullstop0003": "dlg_stop",
    })
    for dst, md in [
        ("dlg_fleur_top", 300),
        ("dlg_fleur_bot", 220),
        ("dlg_arrow", 22),
        ("dlg_stop", 20),
    ]:
        if dst in dlg_tk:
            extra_items.append((dst, fit_max(dlg_tk[dst], md)))

    mainq_sps = load_bundle_sprites("dataassets_assets_assets/dataassets/questsystem/mainquests.bundle")
    if "QI_Main_bellshrines" in mainq_sps:
        extra_items.append(("goal_crest", fit_max(mainq_sps["QI_Main_bellshrines"], 44)))

    if len(extra_items) > 1:
        sd_extra = os.path.join(WORK, "romfs", "gfx", "ss_extra_ui.spr")
        write_hksp(sd_extra, extra_items, maxsize=512)
        hd_extra = os.path.join(WORK, "romfs_hd", "gfx", "ss_extra_ui.spr")
        os.makedirs(os.path.dirname(hd_extra), exist_ok=True)
        shutil.copy2(sd_extra, hd_extra)

    def write_both(fname: str, items: list, maxsize: int = 512) -> None:
        if not items:
            return
        sd_p = os.path.join(WORK, "romfs", "gfx", fname)
        write_hksp(sd_p, items, maxsize=maxsize)
        hd_p = os.path.join(WORK, "romfs_hd", "gfx", fname)
        os.makedirs(os.path.dirname(hd_p), exist_ok=True)
        shutil.copy2(sd_p, hd_p)

    # 3. ss_title.spr (title_logo_en, title_logo_zh, title_fleur, authentic composited title_bg)
    title_items = []
    tex_menu_sps = load_bundle_sprites("textures_assets_menu.bundle")
    title_zh_sps = load_bundle_sprites("atlases_assets_assets/sprites/_atlases/title.spriteatlas.bundle")
    menu_art_sps = load_bundle_sprites("atlases_assets_assets/sprites/_atlases/menu.spriteatlas.bundle")
    fleur_sps = load_bundle_sprites("atlases_assets_assets/sprites/_atlases/titlefleurs.spriteatlas.bundle")

    if "title_large" in tex_menu_sps:
        title_items.append(("title_logo_en", fit_box(tex_menu_sps["title_large"], 250, 86)))
    else:
        print("  MISS title sprite: title_logo_en (title_large)")

    if "title_chinese" in title_zh_sps:
        title_items.append(("title_logo_zh", fit_box(title_zh_sps["title_chinese"], 230, 88)))
    else:
        menu_sps = load_bundle_sprites("scenes_scenes_scenes/menu_title.bundle")
        for k in ("title_chinese_traditional_chinese_large",):
            if k in menu_sps:
                title_items.append(("title_logo_zh", fit_box(menu_sps[k], 230, 88)))
                break
        else:
            print("  MISS title sprite: title_logo_zh")

    if "credits fleur" in tex_menu_sps:
        title_items.append(("title_fleur", fit_box(tex_menu_sps["credits fleur"], 210, 18)))
    else:
        for k in ("Hornet_Title_Fleur_bot0004", "Hornet_Title_Fleur_bot0000", "COS_title_fleur_bot0004", "COS_title_fleur_bot0000"):
            if k in fleur_sps:
                title_items.append(("title_fleur", fit_box(fleur_sps[k], 210, 18)))
                break
        else:
            print("  MISS title sprite: title_fleur")

    # Authentic 400x240 composited Silksong Boneforest title backdrop (scaled to 256x154 to fit 512x512 atlas!)
    bg_full = Image.new("RGBA", (400, 240), (10, 4, 7, 255))
    bpx = bg_full.load()
    for yy in range(240):
        t = yy / 239.0
        if t < 0.55:
            u = t / 0.55
            r, g, b = int(14 + 20 * u), int(6 + 4 * u), int(10 + 6 * u)
        else:
            u = (t - 0.55) / 0.45
            r, g, b = int(34 - 26 * u), int(10 - 6 * u), int(16 - 9 * u)
        for xx in range(400):
            # Subtle horizontal crimson glow near center
            hx = abs(xx - 200.0) / 200.0
            boost = int(max(0.0, 1.0 - hx * 1.1) * max(0.0, 1.0 - abs(t - 0.42) * 2.2) * 22)
            bpx[xx, yy] = (min(255, r + boost), min(255, g + boost // 4), min(255, b + boost // 3), 255)

    def _darken(im: Image.Image, factor: float) -> Image.Image:
        out = im.convert("RGBA").copy()
        px = out.load()
        for yy in range(out.height):
            for xx in range(out.width):
                rr, gg, bb, aa = px[xx, yy]
                if aa:
                    px[xx, yy] = (int(rr * factor), int(gg * factor), int(bb * factor), aa)
        return out

    if "Hornet_title_screen_surface" in menu_art_sps:
        surf = menu_art_sps["Hornet_title_screen_surface"].convert("RGBA")
        sh = max(1, int(round(surf.height * (400.0 / surf.width))))
        surf = _darken(surf.resize((400, sh), Image.LANCZOS), 0.72)
        bg_full.alpha_composite(surf, (0, 240 - sh + 28))
    if "Hornet_title_screen_boneforest_0000_bone_cliff_01" in menu_art_sps:
        cliff = menu_art_sps["Hornet_title_screen_boneforest_0000_bone_cliff_01"].convert("RGBA")
        cw = 210
        ch = max(1, int(round(cliff.height * (cw / cliff.width))))
        cliff = _darken(cliff.resize((cw, ch), Image.LANCZOS), 0.78)
        bg_full.alpha_composite(cliff, (-18, 240 - ch + 18))
    if "Hornet_title_screen_boneforest_0003_hornet_needle" in menu_art_sps:
        ndl = menu_art_sps["Hornet_title_screen_boneforest_0003_hornet_needle"].convert("RGBA")
        nh = 215
        nw = max(1, int(round(ndl.width * (nh / ndl.height))))
        ndl = _darken(ndl.resize((nw, nh), Image.LANCZOS), 0.88)
        bg_full.alpha_composite(ndl, (318, 240 - nh + 8))

    # Soft dark scrim over center-bottom (y=105..235) for crisp white menu readability
    scrim = Image.new("RGBA", (400, 240), (0, 0, 0, 0))
    spx = scrim.load()
    for yy in range(95, 240):
        vy = min(1.0, (yy - 95) / 55.0)
        for xx in range(400):
            vx = max(0.0, 1.0 - abs(xx - 200.0) / 185.0)
            al = int(125 * vy * (0.45 + 0.55 * vx))
            spx[xx, yy] = (6, 3, 6, al)
    bg_full.alpha_composite(scrim, (0, 0))
    title_items.append(("title_bg", bg_full.resize((256, 154), Image.LANCZOS)))
    write_both("ss_title.spr", title_items, maxsize=512)

    # 4. ss_maps.spr (core tut/bonetown + 15 major area hand-drawn map slices)
    map_sps = load_bundle_sprites("atlases_assets_assets/sprites/_atlases/hornet_map.spriteatlas.bundle")
    map_patch_sps = load_bundle_sprites("atlases_assets_assets/sprites/_atlases/hornet_map_patch.spriteatlas.bundle")
    for k, v in map_patch_sps.items():
        map_sps.setdefault(k, v)
    map_lower = {k.lower(): k for k in map_sps}
    map_items = []
    for src, dst, md in [
        ("Tut_01", "map_tut01", 195),
        ("Tut_02", "map_tut02", 232),
        ("Tut_03", "map_tut03", 202),
        ("Bonetown", "map_bonetown", 280),
    ]:
        if src in map_sps:
            map_items.append((dst, fit_max(map_sps[src], md)))
        else:
            print(f"  MISS map sprite: {src}")
    EXTRA_MAPS = [
        ("tut_01b",  "Tut_01b"),
        ("bone_01",  "bone_01"),
        ("bone_10",  "bone_10"),
        ("dock_01",  "dock_01"),
        ("greymoor_01", "greymoor_01"),
        ("belltown", "belltown"),
        ("shellwood_01", "shellwood_01"),
        ("song_01",  "song_01"),
        ("library_01", "library_01"),
        ("coral",    "Coral_02"),
        ("abyss_01", "abyss_01"),
        ("peak_01",  "peak_01"),
        ("dust",     "Dust_01"),
        ("swamp",    "Wide_map__0015_Swamp"),
        ("ant",      "Ant_02"),
        ("slab",     "Slab_01"),
        ("bay_01",   "bay_01"),
    ]
    for dst_id, src_rm in EXTRA_MAPS:
        key = map_lower.get(src_rm.lower())
        if not key:
            cands = sorted(k for kl, k in map_lower.items() if kl.startswith(src_rm.lower()))
            key = cands[0] if cands else None
        if key:
            map_items.append((f"map_{dst_id}", fit_max(map_sps[key], 124)))
        else:
            print(f"  MISS extra map slice: {dst_id} ({src_rm})")
    write_both("ss_maps.spr", map_items, maxsize=512)

    # 5. ss_props.spr (cage, bench, grass)
    core_sps = load_bundle_sprites("atlases_assets_assets/sprites/_atlases/core.spriteatlas.bundle")
    aspid_sps = load_bundle_sprites("atlases_assets_assets/sprites/_atlases/aspid.spriteatlas.bundle")
    prop_items = []
    cage_sps = load_bundle_sprites("atlases_assets_assets/sprites/_atlases/cage.spriteatlas.bundle")
    for k in ("Bonechurch_middle_bits_0013_cage_back", "Bonechurch_middle_bits_0010_cage_break"):
        if k in cage_sps:
            prop_items.append(("cage", fit_max(cage_sps[k], 96)))
            break
    if "town_bench_lit" in core_sps:
        prop_items.append(("bench", fit_max(core_sps["town_bench_lit"], 56)))
    else:
        bench_sps = load_bundle_sprites("atlases_assets_assets/sprites/_atlases/swamp_bell_bench.spriteatlas.bundle")
        for k in ("SC_0004_bell_bench_swamp", "SC_0004_bell_bench_swamp_second"):
            if k in bench_sps:
                prop_items.append(("bench", fit_max(bench_sps[k], 56)))
                break
        else:
            print("  MISS prop sprite: bench")
    for k in ("simple_grass0000", "grass_01_idle0000", "grass_02_idle0000"):
        if k in aspid_sps:
            prop_items.append(("grass", fit_max(aspid_sps[k], 28)))
            break
    else:
        print("  MISS prop sprite: grass")
    caravan_sps = load_bundle_sprites("atlases_assets_assets/sprites/_atlases/caravan.spriteatlas.bundle")
    if "Caravan_0006_ladder" in caravan_sps:
        prop_items.append(("ladder", fit_max(caravan_sps["Caravan_0006_ladder"], 48)))
    else:
        print("  MISS prop sprite: ladder")
    bonetown_sps = load_bundle_sprites("atlases_assets_assets/sprites/_atlases/bonetown.spriteatlas.bundle")
    if "Hornet_Core__0057_bone_51_lift" in bonetown_sps:
        prop_items.append(("lift", fit_max(bonetown_sps["Hornet_Core__0057_bone_51_lift"], 48)))
    else:
        print("  MISS prop sprite: lift")
    write_both("ss_props.spr", prop_items, maxsize=256)

    # 6. ss_fx.spr (glow 64x64 soft radial glow)
    fx_im = Image.new("RGBA", (64, 64), (0, 0, 0, 0))
    fpx = fx_im.load()
    for yy in range(64):
        for xx in range(64):
            dx = (xx - 31.5) / 31.5
            dy = (yy - 31.5) / 31.5
            d = min(1.0, math.sqrt(dx * dx + dy * dy))
            a = int(255 * ((1.0 - d) ** 2.2))
            fpx[xx, yy] = (255, 255, 255, a)
    write_both("ss_fx.spr", [("glow", fx_im)], maxsize=128)

    # 7. ss_barrier.spr — EXACT 15-strand Unity Moss Vine Cluster composite from tk2dcollections_assets_areatutorial.bundle!
    mv_frames = crop_tk2d_by_ids(
        "tk2dcollections_assets_areatutorial.bundle", "Moss Vine Cln", [2, 3, 6, 10, 11, 14]
    )
    # (name, spriteId, lp.x, lp.y, lp.z, ls.x, ls.y, lrz_quat) from tut_01 'Moss Vine Cluster'
    MV_STRANDS = [
        ("FG2 (1)",    3,  1.00,  0.13,  5.44,  0.20, 0.25,  0.17),
        ("Extra (3)",  6,  1.02, -0.61,  0.50,  1.00, 1.00,  0.99),
        ("Standard",   3,  0.02,  1.41,  0.01,  1.00, 1.00, -0.09),
        ("Standard 2", 3,  0.03,  1.26,  0.01, -1.00, 1.00,  0.06),
        ("Extra A",    3, -0.98, -0.93,  0.01,  1.00, 1.00, -0.15),
        ("Extra B",    6, -0.98, -0.93,  0.01,  1.00, 1.00, -0.15),
        ("Extra (1)",  6,  0.31,  1.18,  0.01,  1.00, 1.00, -0.15),
        ("FG",        11,  1.40,  0.28,  0.00,  0.20, 0.24, -0.01),
        ("FG2",        3,  1.47,  0.03,  0.00,  0.14, 0.17,  0.17),
        ("Twirl",     11,  0.00,  1.28, -0.50,  1.00, 1.00, -0.05),
        ("Extra (2)", 14, -0.49,  0.59, -0.50,  0.93, 0.93, -0.05),
        ("Thick",      2,  0.05,  1.10, -1.00,  1.00, 1.00, -0.04),
        ("Thick (1)", 10, -0.40,  0.33, -1.00,  0.92, 0.92, -0.08),
        ("Extra (4)",  6, -0.27,  0.42, -2.00,  0.98, 0.98,  0.99),
        ("Extra 2",    3, -1.33,  0.77, -3.00, -1.00, 1.00,  0.41),
    ]
    DMG_OMIT = {"Standard", "Standard 2", "Twirl", "Thick"}

    def build_vine_cluster(omit_names: set, dim: float = 1.0) -> Image.Image:
        cw, ch = 220, 260
        can = Image.new("RGBA", (cw, ch), (0, 0, 0, 0))
        ppu = 24.0
        for sname, sid, lpx, lpy, lpz, lsx, lsy, lrz in sorted(MV_STRANDS, key=lambda t: -t[4]):
            if sname in omit_names or sid not in mv_frames:
                continue
            im = mv_frames[sid]
            dw = max(2, int(round(im.width * abs(lsx))))
            dh = max(2, int(round(im.height * abs(lsy))))
            sim = im.resize((dw, dh), Image.LANCZOS)
            if lsx < 0:
                sim = sim.transpose(Image.FLIP_LEFT_RIGHT)
            if lsy < 0:
                sim = sim.transpose(Image.FLIP_TOP_BOTTOM)
            deg = math.degrees(2.0 * math.asin(max(-1.0, min(1.0, lrz))))
            if abs(deg) > 1.0:
                sim = sim.rotate(deg, resample=Image.BILINEAR, expand=True)
            px = int(round(cw * 0.5 + lpx * ppu - sim.width * 0.5))
            py = int(round(ch * 0.55 - lpy * ppu - sim.height * 0.5))
            can.alpha_composite(sim, (px, py))
        if dim < 0.99:
            pxs = can.load()
            for yy in range(can.height):
                for xx in range(can.width):
                    rr, gg, bb, aa = pxs[xx, yy]
                    if aa:
                        pxs[xx, yy] = (int(rr * dim), int(gg * dim), int(bb * dim), aa)
        return fit_max(can, 128)

    bar_items = []
    if mv_frames:
        bar_items.append(("vine_wall", build_vine_cluster(set(), 1.0)))
        bar_items.append(("vine_damaged", build_vine_cluster(DMG_OMIT, 0.85)))
    else:
        print("  MISS barrier tk2d collection: Moss Vine Cln")
    write_both("ss_barrier.spr", bar_items, maxsize=256)

    # 8. ss_collectables.spr — ALL 7 collectible archetypes' authentic world sprites, UI icons, and FX!
    inv_sps = load_bundle_sprites("atlases_assets_assets/sprites/_atlases/inventory.spriteatlas.bundle")
    shell_sps = load_bundle_sprites("atlases_assets_assets/sprites/_atlases/shell_shard.spriteatlas.bundle")
    flea_sps = load_bundle_sprites("atlases_assets_assets/sprites/_atlases/flea_travel.spriteatlas.bundle")
    col_items = []

    def add_sprite(dst: str, src_dict: dict, candidates: tuple, max_dim: int) -> None:
        for src in candidates:
            if src in src_dict:
                col_items.append((dst, fit_max(src_dict[src], max_dim)))
                return
        print(f"  MISS collectable sprite: {dst} ({candidates})")

    # Archetype 1: CollectableItemPickup UI icons (for CollectableUIMsg popup) + WhiteWave burst
    add_sprite("white_wave",     core_sps, ("WhiteWave_01",), 48)
    add_sprite("icon_moss_berry", inv_sps, ("I_moss_berry", "I_moss_berry_tiny"), 26)
    add_sprite("rosary_bundle",  inv_sps,  ("I_rosary_necklace_0002_1_frayed", "I_rosary_icon_clean"), 26)
    add_sprite("shard_bundle",   inv_sps,  ("I_shell_shard_icon_large", "Shell_shard_icon"), 24)
    add_sprite("memory_locket",  inv_sps,  ("Hornet_icon_0005_R_saint_locket",), 26)
    add_sprite("relic",          inv_sps,  ("Hornet_icon_0006_R_psalm_spool",), 26)
    add_sprite("simple_key",     inv_sps,  ("I_slab_key", "I_key_whiteward"), 26)
    add_sprite("craftmetal",     inv_sps,  ("Hornet_Tool_Metal",), 26)
    add_sprite("mask_shard",     inv_sps,  ("Inv_0030_inv_health_backboard_mask_1",), 26)
    add_sprite("spool_fragment", inv_sps,  ("Hornet_Spool_Upgrade_Shop_Icon_full",), 26)
    add_sprite("needle_upgrade", inv_sps,  ("oil_phial", "Hornet_Tool_Metal"), 26)
    add_sprite("ability",        inv_sps,  ("Hornet_Spool_Upgrade_Shop_Icon_full",), 26)

    # Archetype 2: Mossberry hanging/dropped world sprite
    add_sprite("moss_berry",     core_sps, ("moss_berry_fruit0000",), 32)

    # Archetype 3: Silk Spool & Heart Piece world sprites
    add_sprite("world_spool",    core_sps, ("spool_upgrade_pickup",), 36)
    add_sprite("world_heart",    core_sps, ("Heart_Piece_01",), 34)

    # Archetype 4: Rosary bead + Shell Shard Fossil (intact & broken)
    add_sprite("world_rosary",   core_sps, ("rosary_cache__0002_rosary_red0000-copy-8",), 14)
    add_sprite("world_shard",    inv_sps,  ("I_shell_shard_icon_large", "Shell_shard_icon"), 14)
    add_sprite("fossil_intact",  shell_sps, ("shell_shard_fossil__0009_large_uni", "shell_shard_fossil__0006_large_uni"), 44)
    add_sprite("fossil_broken",  shell_sps, ("shell_shard_fossil__0005_large_uni_base", "shell_shard_fossil__0000_large_round_base"), 32)

    # Archetype 5: Real Bone Chest Moss (closed id=0, opened id=6 from tk2dcollections_assets_areatutorial.bundle)
    chest_tk = crop_tk2d_by_ids("tk2dcollections_assets_areatutorial.bundle", "Bone Chest Moss Cln", [0, 6])
    if 0 in chest_tk:
        col_items.append(("chest_closed", fit_max(chest_tk[0], 46)))
    else:
        add_sprite("chest_closed", core_sps, ("song_shard__0011_under_chest",), 46)
    if 6 in chest_tk:
        col_items.append(("chest_opened", fit_max(chest_tk[6], 46)))
    else:
        add_sprite("chest_opened", core_sps, ("song_shard__0006_under_chest_piece1",), 42)

    # Archetype 7: Lost Flea idle + fly-away frames
    add_sprite("flea_0",         flea_sps, ("flea_travel_left0000",), 32)
    add_sprite("flea_fly0",      flea_sps, ("flea_travel_right0000",), 34)
    add_sprite("flea_fly1",      flea_sps, ("flea_travel_right0002",), 34)
    add_sprite("flea_fly2",      flea_sps, ("flea_travel_right0004",), 34)

    shiny_sps = load_bundle_sprites("atlases_assets_assets/sprites/_atlases/shiny_item_anims.spriteatlas.bundle")
    def _fit_shiny(src_im):
        im = src_im.convert("RGBA")
        w, h = im.size
        if max(w, h) > 36:
            sc = 36.0 / max(w, h)
            im = im.resize((max(1, int(round(w * sc))), max(1, int(round(h * sc)))), Image.LANCZOS)
        return im
    if "ground_plink_smaller0010" in shiny_sps:
        col_items.append(("shiny_idle", _fit_shiny(shiny_sps["ground_plink_smaller0010"])))
    else:
        print("  MISS shiny sprite: ground_plink_smaller0010 (shiny_idle)")
    shiny_keys = [
        "ground_plink_smaller0000",
        "ground_plink_smaller0002",
        "ground_plink_smaller0005",
        "ground_plink_smaller0007",
        "ground_plink_smaller0009",
        "ground_plink_smaller0011",
        "ground_plink_smaller0013",
        "ground_plink_smaller0015",
    ]
    for idx, sk in enumerate(shiny_keys):
        if sk in shiny_sps:
            col_items.append((f"shiny_{idx}", _fit_shiny(shiny_sps[sk])))
        else:
            print(f"  MISS shiny sprite: {sk}")
    write_both("ss_collectables.spr", col_items, maxsize=512)


if __name__ == "__main__":
    main()
