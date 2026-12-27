#!/usr/bin/env python3
"""
Silksong 3DS — Full 612-Room Renderer & Automated Visual/Structural QA Detector (GPLv3)

Renders a full-room overview PNG for EVERY room in romfs_hd/rooms/ using the exact
HKL2 PICA200 Morton-swizzled RGBA4/RGBA8/RGB565 tile decoding algorithm, then runs
automated pixel-level + collision + gate + enemy QA checks across all 612 rooms and
generates a ranked anomaly report + a Top-12 visual contact sheet.
"""
import argparse
import json
import os
import struct
import time
import zlib
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path
import numpy as np
from PIL import Image, ImageDraw

# 3DS PICA200 8x8 Morton LUT (matches texpack.py 1:1)
_MORTON = np.zeros(64, np.int32)
for _y in range(8):
    for _x in range(8):
        _MORTON[_y * 8 + _x] = (
            (_x & 1) | ((_y & 1) << 1) | ((_x & 2) << 1) | ((_y & 2) << 2) | ((_x & 4) << 2) | ((_y & 4) << 3)
        )


def decode_3ds_tile(raw: bytes, tp: int, fmt: int) -> np.ndarray:
    """Decode a 3DS PICA200 Morton-swizzled tile into (tp, tp, 4) uint8 RGBA."""
    g = tp // 8
    if fmt == 0:  # RGBA8 (A, B, G, R bytes)
        t = np.frombuffer(raw, dtype=np.uint8).reshape(g, g, 64, 4)
        u = t[:, :, _MORTON, :].reshape(g, g, 8, 8, 4).transpose(0, 2, 1, 3, 4).reshape(tp, tp, 4)
        return np.stack([u[..., 3], u[..., 2], u[..., 1], u[..., 0]], axis=-1)
    t = np.frombuffer(raw, dtype='<u2').reshape(g, g, 64)
    v = t[:, :, _MORTON].reshape(g, g, 8, 8).transpose(0, 2, 1, 3).reshape(tp, tp)
    if fmt == 2:  # RGBA4
        r = ((v >> 12) & 0xF) * 17
        g_ = ((v >> 8) & 0xF) * 17
        b = ((v >> 4) & 0xF) * 17
        a = (v & 0xF) * 17
        return np.stack([r, g_, b, a], axis=-1).astype(np.uint8)
    # RGB565 (fmt == 1)
    r = ((v >> 11) & 0x1F) * 255 // 31
    g_ = ((v >> 5) & 0x3F) * 255 // 63
    b = (v & 0x1F) * 255 // 31
    a = np.full_like(r, 255)
    return np.stack([r, g_, b, a], axis=-1).astype(np.uint8)


def _load_aux_tables(rooms_dir: str):
    spawns = {}
    sf = os.path.join(rooms_dir, "spawns.txt")
    if os.path.exists(sf):
        for l in open(sf):
            p = l.split()
            if len(p) >= 3:
                spawns[p[0]] = (float(p[1]), float(p[2]))

    enemies = {}
    ef = os.path.join(rooms_dir, "enemies.txt")
    if os.path.exists(ef):
        for l in open(ef):
            p = l.split()
            if len(p) >= 8:
                enemies.setdefault(p[0], []).append((p[1], int(p[2]), float(p[5]), float(p[6]), p[7]))

    pickups = {}
    pf = os.path.join(rooms_dir, "pickups.txt")
    if os.path.exists(pf):
        for l in open(pf):
            p = l.split()
            if len(p) >= 4:
                pickups.setdefault(p[0], []).append((p[1], float(p[2]), float(p[3])))

    long_gates = {}
    lgf = os.path.join(rooms_dir, "long_gates.txt")
    if os.path.exists(lgf):
        for l in open(lgf):
            p = l.split()
            if len(p) >= 4:
                long_gates[(p[0], p[1])] = (p[2], "" if p[3] == "-" else p[3])

    all_rooms = sorted(f[:-5] for f in os.listdir(rooms_dir) if f.endswith(".room"))
    long_rooms = [s for s in all_rooms if len(s) > 15]
    return all_rooms, long_rooms, spawns, enemies, pickups, long_gates


UNUSED_EXTERNAL_TARGETS = {
    "belltown_room_f",
    "belltown_room_fisher",
    "cog_11_destroye",
    "cog_11_destroyed",
    "bay_armada",
}
VOID_EXEMPT_ROOMS = {"last_dive", "last_dive_return"}


def _render_and_qa_one(args):
    sid, rooms_dir, out_dir, spawn_ov, room_enemies, room_pickups, all_set, long_rooms, long_gates = args
    rp = os.path.join(rooms_dir, f"{sid}.room")
    lp = os.path.join(rooms_dir, f"{sid}.lyr")
    mp = os.path.join(rooms_dir, f"{sid}.meta")

    d = open(rp, "rb").read()
    rw, rh = struct.unpack_from("<HH", d, 6)
    sx, sy = struct.unpack_from("<ff", d, 12)
    if spawn_ov:
        sx, sy = spawn_ov
    solid_bytes = d[20 + 32 * 4 + 4:]
    bits = np.unpackbits(
        np.frombuffer(solid_bytes[: (rw * rh + 7) // 8], dtype=np.uint8), bitorder="little"
    )[: rw * rh].reshape(rh, rw)

    def is_s(x, y):
        if x < 0 or y < 0 or x >= rw or y >= rh:
            return 1
        return int(bits[y, x])

    # Choose overview scale (target 6 px/unit, capped at 1440x1080)
    ppu_out = min(6.0, 1440.0 / max(1, rw), 1080.0 / max(1, rh))
    ppu_out = max(1.0, ppu_out)
    out_w = max(16, int(round(rw * ppu_out)))
    out_h = max(16, int(round(rh * ppu_out)))

    canvas = Image.new("RGBA", (out_w, out_h), (0, 0, 0, 255))
    has_art_mask = np.zeros((out_h, out_w), dtype=np.uint8)
    total_tiles = 0
    layer_ppu = 16

    if os.path.exists(lp):
        ld = open(lp, "rb").read()
        if ld[:4] == b"HKL2":
            nl, tilePx, layer_ppu = struct.unpack_from("<HHH", ld, 4)
            off = 10
            scale = ppu_out / max(1.0, float(layer_ppu))
            tw_out = max(1, int(round(tilePx * scale)))
            layers = []
            for _ in range(nl):
                F, x0, y0, res, tx, ty, ntiles, fmt, front = struct.unpack_from("<ffffHHHBB", ld, off)
                off += 24
                tlist = []
                for _ in range(ntiles):
                    ti, tj, cz = struct.unpack_from("<HHI", ld, off)
                    tlist.append((ti, tj, ld[off + 8 : off + 8 + cz]))
                    off += 8 + cz
                layers.append((front, F, fmt, tlist))
            layers.sort(key=lambda x: (x[0], x[1]))
            for front, F, fmt, tlist in layers:
                total_tiles += len(tlist)
                for ti, tj, comp in tlist:
                    try:
                        raw = zlib.decompress(comp)
                        rgba = decode_3ds_tile(raw, tilePx, fmt)
                    except Exception:
                        continue
                    tim = Image.fromarray(rgba, "RGBA")
                    if tw_out != tilePx:
                        tim = tim.resize((tw_out, tw_out), Image.Resampling.BILINEAR)
                    px = int(round(ti * tilePx * scale))
                    py = int(round(tj * tilePx * scale))
                    if px >= out_w or py >= out_h or px + tw_out <= 0 or py + tw_out <= 0:
                        continue
                    canvas.alpha_composite(tim, (px, py))
                    a_sub = np.asarray(tim)[..., 3]
                    x0c, y0c = max(0, px), max(0, py)
                    x1c, y1c = min(out_w, px + tw_out), min(out_h, py + tw_out)
                    if x1c > x0c and y1c > y0c:
                        has_art_mask[y0c:y1c, x0c:x1c] = np.maximum(
                            has_art_mask[y0c:y1c, x0c:x1c],
                            a_sub[y0c - py : y1c - py, x0c - px : x1c - px],
                        )

    out_png = os.path.join(out_dir, f"{sid}.png")
    canvas.convert("RGB").save(out_png, optimize=False)

    # ---- AUTOMATED VISUAL & STRUCTURAL QA METRICS ----
    rgb = np.asarray(canvas.convert("RGB"), dtype=np.float32)
    luma = 0.299 * rgb[..., 0] + 0.587 * rgb[..., 1] + 0.114 * rgb[..., 2]

    # 1. Walkable floor visual coverage (alpha-based check on floor surface band: top of solid + bottom of air above)
    walk_floors = (bits[1:, :] == 0) & (bits[:-1, :] == 1)  # y=1..rh-1 where air above solid
    fy_idx, fx_idx = np.nonzero(walk_floors)
    n_floors = len(fx_idx)
    floor_vis = 0
    if n_floors > 0:
        pxs = np.clip((fx_idx * ppu_out + ppu_out * 0.5).astype(np.int32), 0, out_w - 1)
        pys_solid = np.clip(((rh - 1 - fy_idx) * ppu_out + ppu_out * 0.25).astype(np.int32), 0, out_h - 1)
        pys_air = np.clip(((rh - 2 - fy_idx) * ppu_out + ppu_out * 0.75).astype(np.int32), 0, out_h - 1)
        floor_vis = int(np.sum((has_art_mask[pys_solid, pxs] > 24) | (has_art_mask[pys_air, pxs] > 24)))
    floor_vis_pct = (100.0 * floor_vis / n_floors) if n_floors > 0 else 100.0

    # 2. Playable near-terrain air luminance (within 10 tiles of solid terrain, avoiding 95% empty sky/ocean)
    from PIL import ImageFilter
    solid_img = Image.fromarray((bits * 255).astype(np.uint8), "L")
    near_solid = np.asarray(solid_img.filter(ImageFilter.MaxFilter(21))) > 0
    air_y, air_x = np.nonzero((bits == 0) & near_solid)
    if len(air_x) == 0:
        air_y, air_x = np.nonzero(bits == 0)
    mean_luma = 0.0
    nonblack_pct = 0.0
    white_pct = 0.0
    if len(air_x) > 0:
        pxs = np.clip((air_x * ppu_out + ppu_out * 0.5).astype(np.int32), 0, out_w - 1)
        pys = np.clip(((rh - 1 - air_y) * ppu_out + ppu_out * 0.5).astype(np.int32), 0, out_h - 1)
        al = luma[pys, pxs]
        mean_luma = float(np.mean(al))
        nonblack_pct = float(100.0 * np.mean(al > 6.0))
        white_pct = float(100.0 * np.mean(al > 240.0))

    # 2b. Collision density & spawn floor checks
    solid_count = int(bits.sum())
    solid_ratio = solid_count / max(1, rw * rh)
    col_empty = solid_count == 0
    col_full = solid_ratio > 0.98

    # 3. Spawn validity
    ix, iy = int(sx), int(sy)
    spawn_in_solid = bool(is_s(ix, iy))
    spawn_oob = not (0 <= ix < rw and 0 <= iy < rh)
    spawn_no_floor = False
    if not spawn_in_solid and not spawn_oob:
        spawn_no_floor = not any(bits[y, ix] for y in range(max(0, iy - 35), iy))

    # 4. Gate validity
    bad_gates = []
    if os.path.exists(mp):
        md = open(mp, "rb").read()
        if md[:4] == b"SSM3":
            nlk, ng = struct.unpack_from("<HH", md, 4)
            off = 8 + nlk * 16
            for _ in range(ng):
                nm = md[off : off + 16].split(b"\x00", 1)[0].decode("ascii", "ignore")
                tgt = md[off + 16 : off + 32].split(b"\x00", 1)[0].decode("ascii", "ignore")
                off += 48
                x0, y0, x1, y1, ex, ey = struct.unpack_from("<ffffff", md, off)
                off += 24
                if x1 <= x0 or y1 <= y0:
                    bad_gates.append(f"zero_area:{nm}")
                if ex < -3 or ex > rw + 3 or ey < -3 or ey > rh + 3:
                    bad_gates.append(f"gate_oob:{nm}@({ex:.1f},{ey:.1f})")
                if (sid, nm) in long_gates:
                    tgt = long_gates[(sid, nm)][0]
                if tgt and tgt != "[dynamic]" and tgt not in UNUSED_EXTERNAL_TARGETS:
                    ok_t = (tgt in all_set) or (len(tgt) >= 15 and any(lr.startswith(tgt) for lr in long_rooms))
                    if not ok_t:
                        bad_gates.append(f"missing_target:{nm}->{tgt}")
                if 0 <= int(ex) < rw and 0 <= int(ey) < rh and is_s(int(ex), int(ey)):
                    if is_s(int(ex), int(ey) + 1):
                        bad_gates.append(f"entry_in_solid:{nm}@({ex:.1f},{ey:.1f})")

    # 5. Enemy placement validity (excluding filtered ambient/helper bosses)
    stuck_enemies = 0
    for ek, hp, ex, ey, enm in room_enemies:
        if ek.startswith("boss") and (
            any(k in enm.lower() for k in ("ambient", "receiver", "_coil", "_butt", "_spike", "replaced", "centipede_trap"))
            or hp >= 9999
        ):
            continue
        eix, eiy = int(ex), int(ey)
        if not (0 <= eix < rw and 0 <= eiy < rh):
            stuck_enemies += 1
        elif is_s(eix, eiy) and is_s(eix, eiy + 1) and is_s(eix, eiy - 1):
            stuck_enemies += 1

    # Score anomaly severity (higher = worse)
    issues = []
    score = 0.0
    if col_empty:
        issues.append("EMPTY_COLLISION")
        score += 80
    if col_full:
        issues.append("FULL_SOLID_COLLISION")
        score += 80
    if total_tiles == 0:
        issues.append("EMPTY_NO_TILES")
        score += 100
    if n_floors >= 15 and floor_vis_pct < 75.0:
        issues.append(f"UNBAKED_FLOOR({floor_vis_pct:.0f}%)")
        score += (75.0 - floor_vis_pct) * 1.2
    is_exempt_void = sid.endswith("_additive") or sid in VOID_EXEMPT_ROOMS
    if nonblack_pct < 7.5 and n_floors >= 10 and not is_exempt_void:
        issues.append(f"DARK_OR_BLACK({nonblack_pct:.0f}%vis)")
        score += (7.5 - nonblack_pct) * 3.0
    if white_pct > 55.0:
        issues.append(f"OVEREXPOSED_WHITE({white_pct:.0f}%)")
        score += (white_pct - 55.0)
    if spawn_in_solid or spawn_oob or spawn_no_floor:
        issues.append(f"BAD_SPAWN({sx:.1f},{sy:.1f})")
        score += 35
    if bad_gates:
        issues.append(f"BAD_GATES({len(bad_gates)})")
        score += 15 * min(3, len(bad_gates))
    if stuck_enemies > 0:
        issues.append(f"STUCK_ENEMIES({stuck_enemies})")
        score += 8 * min(4, stuck_enemies)

    return {
        "id": sid,
        "size": f"{rw}x{rh}",
        "ppu": layer_ppu,
        "tiles": total_tiles,
        "n_floors": n_floors,
        "floor_vis_pct": round(floor_vis_pct, 1),
        "nonblack_pct": round(nonblack_pct, 1),
        "mean_luma": round(mean_luma, 1),
        "white_pct": round(white_pct, 1),
        "spawn": [round(sx, 1), round(sy, 1)],
        "spawn_bad": spawn_in_solid or spawn_oob,
        "bad_gates": bad_gates,
        "stuck_enemies": stuck_enemies,
        "issues": issues,
        "score": round(score, 1),
        "png": out_png,
    }


def make_contact_sheet(top_items, out_path: str):
    cols, rows = 3, 4
    cw, ch = 420, 250
    sheet = Image.new("RGB", (cols * cw, rows * ch), (14, 14, 18))
    draw = ImageDraw.Draw(sheet)
    for idx, it in enumerate(top_items[: cols * rows]):
        r, c = divmod(idx, cols)
        x0, y0 = c * cw, r * ch
        try:
            im = Image.open(it["png"]).convert("RGB")
            im.thumbnail((cw - 12, ch - 42), Image.Resampling.BILINEAR)
            sheet.paste(im, (x0 + (cw - im.width) // 2, y0 + 34 + (ch - 42 - im.height) // 2))
        except Exception:
            pass
        draw.rectangle([x0 + 2, y0 + 2, x0 + cw - 3, y0 + ch - 3], outline=(70, 75, 90), width=1)
        label = f"#{idx+1} {it['id']} ({it['size']}) score={it['score']}"
        sub = " ".join(it["issues"][:3])[:56]
        draw.text((x0 + 8, y0 + 5), label, fill=(255, 240, 180))
        draw.text((x0 + 8, y0 + 19), sub, fill=(255, 130, 130))
    os.makedirs(os.path.dirname(out_path), exist_ok=True)
    sheet.save(out_path)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--rooms-dir", default="output/romfs_hd/rooms")
    ap.add_argument("--out-dir", default="output/room_renders")
    ap.add_argument("--report", default="output/room_qa_report.json")
    ap.add_argument(
        "--sheet",
        default="output/qa_top12_anomalies.png",
    )
    ap.add_argument("--workers", type=int, default=10)
    args = ap.parse_args()

    t0 = time.time()
    os.makedirs(args.out_dir, exist_ok=True)
    all_rooms, long_rooms, spawns, enemies, pickups, long_gates = _load_aux_tables(args.rooms_dir)
    all_set = set(all_rooms)
    tasks = [
        (sid, args.rooms_dir, args.out_dir, spawns.get(sid), enemies.get(sid, []), pickups.get(sid, []), all_set, long_rooms, long_gates)
        for sid in all_rooms
    ]

    with ProcessPoolExecutor(max_workers=args.workers) as ex:
        results = list(ex.map(_render_and_qa_one, tasks, chunksize=8))

    results.sort(key=lambda r: (-r["score"], r["id"]))
    flagged = [r for r in results if r["score"] > 0]
    Path(args.report).write_text(json.dumps({"total": len(results), "flagged": len(flagged), "rooms": results}, indent=2))
    make_contact_sheet(flagged[:12], args.sheet)

    dt = time.time() - t0
    print(f"Rendered & audited ALL {len(results)} rooms in {dt:.1f}s -> {args.out_dir}")
    print(f"Clean rooms (0 issues): {len(results) - len(flagged)} / {len(results)} ({100*(len(results)-len(flagged))/len(results):.1f}%)")
    print(f"Flagged rooms         : {len(flagged)}")
    cats = {}
    for r in flagged:
        for iss in r["issues"]:
            k = iss.split("(")[0]
            cats[k] = cats.get(k, 0) + 1
    print("Issue breakdown:", cats)
    print("\n=== TOP 20 ANOMALOUS ROOMS ===")
    for i, r in enumerate(flagged[:20], 1):
        print(f"  {i:2d}. {r['id']:28s} {r['size']:9s} score={r['score']:5.1f}  {', '.join(r['issues'])}")
    print(f"\nReport : {args.report}")
    print(f"Sheet  : {args.sheet}")


if __name__ == "__main__":
    main()
