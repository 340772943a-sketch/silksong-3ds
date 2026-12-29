#!/usr/bin/env python3
"""Extract authentic Hollow Knight: Silksong cutscene, combat, upgrade, and boss VFX into:
  - <work>/romfs/gfx/ss_vfx.spr
  - <work>/romfs_hd/gfx/ss_vfx.spr
Uses SS_GAME_DIR and SS_WORK_DIR environment variables.
"""
import os
import re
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


def pick_even(items: list, count: int) -> list:
    if not items:
        return []
    if len(items) <= count:
        return items
    if count == 1:
        return [items[len(items) // 2]]
    idxs = [int(round(i * (len(items) - 1) / (count - 1))) for i in range(count)]
    return [items[i] for i in idxs]


def load_bundle_tex_and_sprites(rel_path: str):
    p = os.path.join(AA_DIR, rel_path)
    texs, sprs, tk2d_frames = {}, {}, {}
    if not os.path.isfile(p):
        print(f"  WARN missing bundle: {rel_path}")
        return texs, sprs, tk2d_frames
    env = UnityPy.load(p)
    tex_by_pid, mat_to_tex, cols = {}, {}, []
    for o in env.objects:
        if o.type.name == "Texture2D":
            tex_by_pid[o.path_id] = o
            try:
                t = o.read()
                if t.m_Name and t.m_Name != "atlas0":
                    texs[t.m_Name] = o
            except Exception:
                pass
        elif o.type.name == "Sprite":
            try:
                sp = o.read()
                if sp.m_Name and sp.m_Name != "atlas0":
                    sprs[sp.m_Name] = sp
            except Exception:
                pass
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
            if not sn:
                continue
            mid = sdef.get("materialId", 0)
            if mid >= len(mats):
                continue
            tpid = mat_to_tex.get(mats[mid].get("m_PathID", 0), 0)
            if tpid not in tex_by_pid:
                continue
            tk2d_frames[sn] = (sdef, tpid, tex_by_pid, atlas_cache)
    return texs, sprs, tk2d_frames


def crop_tk2d_entry(entry) -> Image.Image:
    sdef, tpid, tex_by_pid, atlas_cache = entry
    if tpid not in atlas_cache:
        atlas_cache[tpid] = tex_by_pid[tpid].read().image.convert("RGBA")
    atl = atlas_cache[tpid]
    uvs = sdef.get("uvs", [])
    pos = sdef.get("positions", [])
    if len(uvs) < 4 or len(pos) < 4:
        return None
    aw, ah = atl.size
    us = [u["x"] for u in uvs]
    vs = [u["y"] for u in uvs]
    x0 = max(0, int(round(min(us) * aw)))
    x1 = min(aw, int(round(max(us) * aw)))
    y0 = max(0, int(round((1.0 - max(vs)) * ah)))
    y1 = min(ah, int(round((1.0 - min(vs)) * ah)))
    if x1 <= x0 or y1 <= y0:
        return None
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
    return crop


def extract_seq(tk2d_frames: dict, prefixes: tuple, count: int, dst_prefix: str, max_dim: int, out_items: list) -> int:
    cands = []
    for pref in prefixes:
        hits = sorted(k for k in tk2d_frames if k.startswith(pref))
        if hits:
            cands = hits
            break
    chosen = pick_even(cands, count)
    added = 0
    for i, name in enumerate(chosen):
        im = crop_tk2d_entry(tk2d_frames[name])
        if im is not None:
            dst = dst_prefix if count == 1 else f"{dst_prefix}_{i}"
            out_items.append((dst, fit_max(im, max_dim)))
            added += 1
    if added == 0:
        print(f"  MISS vfx seq {dst_prefix}: tried {prefixes}")
    else:
        print(f"  OK {dst_prefix}: {added} frames from {chosen}")
    return added


def write_hksp_rgba4(out_path: str, items: list, maxsize: int = 1024, maxh: int = 512) -> None:
    os.makedirs(os.path.dirname(out_path), exist_ok=True)
    frames = []
    names = []
    for ename, im in items:
        names.append((ename, len(frames)))
        frames.append((im, -im.width // 2, -im.height // 2))
    imgs = [f[0] for f in frames]
    pages, place = texpack.pack(imgs, maxsize=maxh if maxsize > maxh else maxsize)
    with open(out_path, "wb") as fp:
        fp.write(b"HKSP")
        fp.write(struct.pack("<HHHH", len(pages), len(frames), 0, len(names)))
        for pg in pages:
            raw = texpack.encode(pg, texpack.FMT_RGBA4)
            comp = texpack.rle(raw, 2)
            fp.write(struct.pack("<HHBBHI", pg.width, pg.height, texpack.FMT_RGBA4 | 0x80, 1, 0, len(comp)))
            fp.write(comp)
        for (im, ox, oy), (pi, x, y) in zip(frames, place):
            fp.write(struct.pack("<HHHHHhhH", pi, x, y, im.width, im.height, ox, oy, 1))
        for ename, fi in names:
            fp.write(struct.pack("<32sHH", ename.encode()[:31], fi, 0))
    print(f"Wrote {out_path}: {len(pages)} pages {[p.size for p in pages]}, {len(names)} sprites, {os.path.getsize(out_path)//1024} KB")


def main():
    if not os.path.isdir(AA_DIR):
        sys.exit(f"[ERROR] Invalid SS_GAME_DIR (missing {AA_DIR})")

    items = []

    # 1. sharedeffects_assets_all.bundle
    _, _, se_tk = load_bundle_tex_and_sprites("sharedeffects_assets_all.bundle")
    extract_seq(se_tk, ("scream_blast_level_02", "scream_blast_level_", "scream_effect"), 4, "roar", 96, items)
    extract_seq(se_tk, ("power_blast",), 4, "pblast", 96, items)
    extract_seq(se_tk, ("stun_effect",), 4, "stun", 72, items)
    extract_seq(se_tk, ("burst_effect_small", "burst_effect_wide", "burst_effect"), 4, "hitb", 64, items)
    extract_seq(se_tk, ("Silk_thread_snap_effect",), 4, "snap", 96, items)
    extract_seq(se_tk, ("parry_connect_effect", "sword_tink_effect"), 3, "parry", 64, items)
    extract_seq(se_tk, ("dash_impact",), 3, "dash", 64, items)
    extract_seq(se_tk, ("double_jump_wings",), 4, "wings", 72, items)
    extract_seq(se_tk, ("sharp_flash",), 3, "flash", 72, items)
    extract_seq(se_tk, ("Bone_Ant_Battle_Gate0000", "bone_gate_"), 1, "gate_bar", 80, items)
    extract_seq(se_tk, ("fireball_spiral",), 4, "fball", 64, items)
    extract_seq(se_tk, ("quake_lvl2_blast_", "quake_impact_"), 4, "quake", 88, items)
    extract_seq(se_tk, ("dream_nail_impact",), 4, "dream", 72, items)
    extract_seq(se_tk, ("shellwood_root_gate",), 1, "gate_shell", 72, items)
    extract_seq(se_tk, ("cog_core_battle_gate",), 1, "gate_cog", 72, items)
    extract_seq(se_tk, ("clover_gate",), 1, "gate_clover", 72, items)
    extract_seq(se_tk, ("battle_gate_swamp",), 1, "gate_swamp", 72, items)
    extract_seq(se_tk, ("Coral_Tower_Gate",), 1, "gate_coral", 72, items)

    # 2. blackthread_assets_all.bundle
    bt_tex, _, bt_tk = load_bundle_tex_and_sprites("blackthread_assets_all.bundle")
    extract_seq(bt_tk, ("cast",), 4, "shade", 72, items)
    if "low_health_hit_white0002" in bt_tex:
        im = bt_tex["low_health_hit_white0002"].read().image.convert("RGBA")
        items.append(("weak_flash", fit_max(im, 96)))
        print("  OK weak_flash: low_health_hit_white0002")
    else:
        print("  MISS weak_flash")
    if "black_thread_tiled" in bt_tex:
        im = bt_tex["black_thread_tiled"].read().image.convert("RGBA")
        im = im.crop((0, 0, im.width, min(im.height, 256))).resize((24, 96), Image.LANCZOS)
        items.append(("black_thread", im))
        print("  OK black_thread: black_thread_tiled")
    else:
        print("  MISS black_thread")

    # 3. herostatic_assets_all.bundle
    hs_tex, hs_spr, _ = load_bundle_tex_and_sprites("herostatic_assets_all.bundle")
    for src, dst, md in [
        ("focus_ring_thick", "focus_ring", 72),
        ("water_bomb_burst", "water_splash", 64),
        ("dust_particle_effect_thick", "dust_puff", 48),
    ]:
        im = None
        if src in hs_tex:
            try:
                im = hs_tex[src].read().image.convert("RGBA")
            except Exception:
                im = None
        if im is None and src in hs_spr:
            try:
                im = hs_spr[src].image.convert("RGBA")
            except Exception:
                im = None
        if im is None:
            # Fallback to burst_effect_small or skip cleanly
            continue
        items.append((dst, fit_max(im, md)))
        print(f"  OK {dst}: {src}")

    # 4. silkspoolupgrade_assets_all.bundle
    _, sp_spr, _ = load_bundle_tex_and_sprites("silkspoolupgrade_assets_all.bundle")
    sp_names = sorted(k for k in sp_spr if k.startswith("Spool_Upgrade_UI"))
    sp_chosen = pick_even(sp_names, 4)
    for i, nm in enumerate(sp_chosen):
        items.append((f"spool_upg_{i}", fit_max(sp_spr[nm].image.convert("RGBA"), 72)))
    if sp_chosen:
        print(f"  OK spool_upg: {len(sp_chosen)} frames from {sp_chosen}")
    else:
        print("  MISS spool_upg")

    # 5. heartpieceupgrade_assets_all.bundle
    _, _, hp_tk = load_bundle_tex_and_sprites("heartpieceupgrade_assets_all.bundle")
    extract_seq(hp_tk, ("HP_UI_fuse", "HP_UI_Fleur_appear"), 4, "hp_fuse", 72, items)

    def add_spr_safe(spr_dict, tex_dict, src, dst, md):
        im = None
        if tex_dict and src in tex_dict:
            try:
                im = tex_dict[src].read().image.convert("RGBA")
            except Exception:
                im = None
        if im is None and spr_dict and src in spr_dict:
            try:
                im = spr_dict[src].image.convert("RGBA")
            except Exception:
                im = None
        if im is not None:
            items.append((dst, fit_max(im, md)))
            return True
        return False

    def add_atlas_seq(rel_path, prefix, count, dst_prefix, md):
        tx, sp, _ = load_bundle_tex_and_sprites(rel_path)
        names = sorted(k for k in set(list(tx.keys()) + list(sp.keys())) if k.startswith(prefix))
        chosen = pick_even(names, count)
        added = 0
        for i, nm in enumerate(chosen):
            dst = dst_prefix if count == 1 else f"{dst_prefix}_{i}"
            if add_spr_safe(sp, tx, nm, dst, md):
                added += 1
        if added:
            print(f"  OK {dst_prefix}: {added} frames from {chosen[:added]}")
        else:
            print(f"  MISS atlas seq {dst_prefix} ({rel_path}:{prefix})")

    # 6. globalpoolprefabs_assets_all.bundle (sprint wind, stun loop, rosary flash, dream wisp)
    gp_tex, gp_spr, _ = load_bundle_tex_and_sprites("globalpoolprefabs_assets_all.bundle")
    for src, dst, md in [
        ("Hornet_sprint_particle_02", "sprint_wind", 72),
        ("stun_effect_loop_particle", "stun_loop", 48),
        ("dream_particle_03", "dream_wisp", 48),
    ]:
        if add_spr_safe(gp_spr, gp_tex, src, dst, md):
            print(f"  OK {dst}: {src}")
    rf_names = sorted(k for k in gp_spr if k.startswith("thief_mark_rosary_flash"))
    for i, nm in enumerate(pick_even(rf_names, 3)):
        add_spr_safe(gp_spr, gp_tex, nm, f"rflash_{i}", 48)
    if rf_names:
        print(f"  OK rflash: {min(3, len(rf_names))} frames")

    # 7. Real-time cutscene & ability spriteatlases
    add_atlas_seq("atlases_assets_assets/sprites/_atlases/bind_bell.spriteatlas.bundle", "bind_bell_shield_02", 4, "bell_sh", 72)
    add_atlas_seq("atlases_assets_assets/sprites/_atlases/hornetsuperjumpsilk.spriteatlas.bundle", "rune_ping", 3, "rping", 64)
    add_atlas_seq("atlases_assets_assets/sprites/_atlases/hornetsuperjumpsilk.spriteatlas.bundle", "super_jump_extra_silk", 3, "sjump", 76)
    add_atlas_seq("atlases_assets_assets/sprites/_atlases/silk.spriteatlas.bundle", "death_ground_effect", 4, "death_fx", 76)
    add_atlas_seq("atlases_assets_assets/sprites/_atlases/silk_death_cursed.spriteatlas.bundle", "Silk_cursed_death_slashes", 4, "cslash", 76)
    add_atlas_seq("atlases_assets_assets/sprites/_atlases/silk_beast_slash.spriteatlas.bundle", "Beast_Slash_Web", 4, "web", 76)

    # 8. Ancestral prompt emblems & prompts bundle
    pr_tex, pr_spr, _ = load_bundle_tex_and_sprites("prompts_assets_all.bundle")
    for src, dst in [("Dash_Prompt", "pr_dash"), ("Eva_heal_prompt", "pr_eva"), ("Crest_Seafarer", "pr_seafarer")]:
        if add_spr_safe(pr_spr, pr_tex, src, dst, 64):
            print(f"  OK {dst}: {src}")
    aa_tex, aa_spr, _ = load_bundle_tex_and_sprites("atlases_assets_assets/sprites/_atlases/ancestral_art_prompts.spriteatlas.bundle")
    if add_spr_safe(aa_spr, aa_tex, "Art_Rune__0000_silk_spear_glow", "pr_spear", 64):
        print("  OK pr_spear: Art_Rune__0000_silk_spear_glow")

    sd_out = os.path.join(WORK, "romfs", "gfx", "ss_vfx.spr")
    write_hksp_rgba4(sd_out, items, maxsize=512, maxh=512)
    hd_out = os.path.join(WORK, "romfs_hd", "gfx", "ss_vfx.spr")
    os.makedirs(os.path.dirname(hd_out), exist_ok=True)
    shutil.copy2(sd_out, hd_out)

    # 9. ss_journal.spr (reelbugboard specimens + bellway_map + tube_map UI art)
    jitems = []
    bw_tex, bw_spr, _ = load_bundle_tex_and_sprites("atlases_assets_assets/sprites/_atlases/bellway_map.spriteatlas.bundle")
    for src, dst, md in [
        ("List_Selection_Glow", "bw_glow", 140),
        ("knight_icon", "bw_icon", 24),
        ("Bellway_Map_0012_Core_Bell_town", "bw_map_bell", 96),
        ("Bellway_Map_0003_Bone_Forest_core", "bw_map_bone", 96),
        ("Bellway_Map_0002_City_of_Song_left", "bw_map_song", 96),
    ]:
        im = None
        if src in bw_spr:
            try: im = bw_spr[src].image.convert("RGBA")
            except Exception: im = None
        if im is None and src in bw_tex:
            try: im = bw_tex[src].read().image.convert("RGBA")
            except Exception: im = None
        if im is not None:
            jitems.append((dst, fit_max(im, md)))

    tb_tex, tb_spr, _ = load_bundle_tex_and_sprites("atlases_assets_assets/sprites/_atlases/tube_map.spriteatlas.bundle")
    if "tube_cursor0000" in tb_spr:
        try: jitems.append(("tube_cur", fit_max(tb_spr["tube_cursor0000"].image.convert("RGBA"), 24)))
        except Exception: pass

    rb_tex, rb_spr, _ = load_bundle_tex_and_sprites("reelbugboard_assets_all.bundle")
    rb_names = sorted(k for k in set(list(rb_tex.keys()) + list(rb_spr.keys())) if k.startswith("reelbug_board__"))
    for i, nm in enumerate(pick_even(rb_names, 16)):
        im = None
        if nm in rb_tex:
            try: im = rb_tex[nm].read().image.convert("RGBA")
            except Exception: im = None
        if im is None and nm in rb_spr:
            try: im = rb_spr[nm].image.convert("RGBA")
            except Exception: im = None
        if im is not None:
            jitems.append((f"spec_{i}", fit_max(im, 76)))

    if jitems:
        sd_j = os.path.join(WORK, "romfs", "gfx", "ss_journal.spr")
        write_hksp_rgba4(sd_j, jitems, maxsize=512, maxh=512)
        hd_j = os.path.join(WORK, "romfs_hd", "gfx", "ss_journal.spr")
        os.makedirs(os.path.dirname(hd_j), exist_ok=True)
        shutil.copy2(sd_j, hd_j)


if __name__ == "__main__":
    main()
