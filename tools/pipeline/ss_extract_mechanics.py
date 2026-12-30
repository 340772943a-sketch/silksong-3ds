#!/usr/bin/env python3
"""10-thread extractor for core Silksong world mechanics across all 612 playable rooms:
  1. hazards.txt     : room x0 y0 x1 y1 kind   (kind 0=spike/thorn/bramble pogo-bounceable, 1=lava/acid)
  2. updrafts.txt    : room x0 y0 x1 y1        (air current / thermal updraft regions for Float Cloak)
  3. mechanisms.txt  : room kind x y           (0=chest, 1=lever, 2=toll_machine, 3=wishboard, 4=lost_flea)

Uses rotation-aware Unity world transforms, whitelists "Normal World", skips "Black Thread World",
and guards against any hazard box overlapping the room's spawn point.
Writes to BOTH <work>/romfs/rooms/ and <work>/romfs_hd/rooms/.
"""
import glob
import math
import os
import struct
import warnings
from collections import Counter
from concurrent.futures import ProcessPoolExecutor, as_completed

import UnityPy

warnings.filterwarnings("ignore")
UnityPy.config.FALLBACK_UNITY_VERSION = "6000.0.61f1"

GAME_DIR = os.environ.get("SS_GAME_DIR", "")
WORK_DIR = os.environ.get("SS_WORK_DIR", os.path.join(os.getcwd(), "ss3ds_work"))
SCENES_DIR = os.path.join(
    GAME_DIR, "Hollow Knight Silksong_Data", "StreamingAssets", "aa", "StandaloneWindows64", "scenes_scenes_scenes"
)
SD_ROOMS = os.path.join(WORK_DIR, "romfs", "rooms")
HD_ROOMS = os.path.join(WORK_DIR, "romfs_hd", "rooms")

HAZ_SKIP = ("camlock", "detector", "particle", "respawn", "marker", "audio", "corpse", "sfx", "sound", "glow", "effect", "dust", "splat", "vine")
MECH_SKIP = ("empty", "part", "audio", "sfx", "camlock", "detector", "dust", "dish", "open", "glow", "light", "debris", "prompt", "ui")


def quat_to_z_deg(q):
    if isinstance(q, dict):
        qx, qy, qz, qw = q.get("x", 0.0), q.get("y", 0.0), q.get("z", 0.0), q.get("w", 1.0)
    else:
        qx, qy, qz, qw = getattr(q, "x", 0.0), getattr(q, "y", 0.0), getattr(q, "z", 0.0), getattr(q, "w", 1.0)
    siny = 2.0 * (qw * qz + qx * qy)
    cosy = 1.0 - 2.0 * (qy * qy + qz * qz)
    return math.degrees(math.atan2(siny, cosy))


def box_aabb_world(wx, wy, sx, sy, rot, ox, oy, hx, hy):
    rad = math.radians(rot)
    ca, sa = math.cos(rad), math.sin(rad)
    xs, ys = [], []
    for dx in (-hx, hx):
        for dy in (-hy, hy):
            lx = (ox + dx) * sx
            ly = (oy + dy) * sy
            xs.append(wx + lx * ca - ly * sa)
            ys.append(wy + lx * sa + ly * ca)
    return min(xs), min(ys), max(xs), max(ys)


def scan_scene(args):
    sname, rw, rh, spx, spy = args
    bp = os.path.join(SCENES_DIR, f"{sname}.bundle")
    if not os.path.isfile(bp):
        return sname, [], [], []
    try:
        env = UnityPy.load(bp)
    except Exception:
        return sname, [], [], []

    gos, trs, go_to_tr, col_off = {}, {}, {}, {}
    for o in env.objects:
        t = o.type.name
        if t == "GameObject":
            try:
                d = o.read_typetree()
                gos[o.path_id] = (d.get("m_Name", ""), bool(d.get("m_IsActive", 1)), int(d.get("m_Layer", 0)))
            except Exception:
                pass
        elif t == "Transform":
            try:
                d = o.read_typetree()
                lp, ls = d["m_LocalPosition"], d["m_LocalScale"]
                rot = quat_to_z_deg(d["m_LocalRotation"])
                par = d.get("m_Father", {}).get("m_PathID", 0)
                gid = d.get("m_GameObject", {}).get("m_PathID", 0)
                trs[o.path_id] = (lp["x"], lp["y"], ls["x"], ls["y"], rot, par, gid)
                go_to_tr[gid] = o.path_id
            except Exception:
                pass
        elif t in ("BoxCollider2D", "CircleCollider2D"):
            try:
                d = o.read_typetree()
                if not d.get("m_Enabled", 1):
                    continue
                gid = d.get("m_GameObject", {}).get("m_PathID", 0)
                if gid not in col_off:
                    off = d.get("m_Offset", {})
                    col_off[gid] = (float(off.get("x", 0.0)), float(off.get("y", 0.0)))
            except Exception:
                pass

    world_cache = {}
    def get_world(tid, depth=0):
        if tid in world_cache:
            return world_cache[tid]
        if not tid or tid not in trs or depth > 64:
            return (0.0, 0.0, 1.0, 1.0, 0.0)
        x, y, sx, sy, rot, par, _ = trs[tid]
        if par and par in trs:
            px, py, psx, psy, prot = get_world(par, depth + 1)
            rad = math.radians(prot)
            ca, sa = math.cos(rad), math.sin(rad)
            rx = (x * psx) * ca - (y * psy) * sa
            ry = (x * psx) * sa + (y * psy) * ca
            x, y = px + rx, py + ry
            sx *= psx
            sy *= psy
            rot += prot
        res = (x, y, sx, sy, rot)
        world_cache[tid] = res
        return res

    def is_valid_active(gid):
        tid = go_to_tr.get(gid, 0)
        seen = set()
        while tid and tid in trs and tid not in seen:
            seen.add(tid)
            g = trs[tid][6]
            nm, act, _ = gos.get(g, ("", True, 0))
            if "Black Thread World" in nm:
                return False
            if not act and nm != "Normal World":
                return False
            tid = trs[tid][5]
        return True

    hazards = []
    updrafts = []
    mechs = []

    # 1. Hazards & Updrafts from active colliders
    for o in env.objects:
        t = o.type.name
        if t not in ("BoxCollider2D", "PolygonCollider2D"):
            continue
        try:
            tt = o.read_typetree()
            if not tt.get("m_Enabled", 1):
                continue
            gid = tt["m_GameObject"]["m_PathID"]
            if not is_valid_active(gid):
                continue
            gn, _, glayer = gos.get(gid, ("", True, 0))
            low = gn.lower()
            wx, wy, sx, sy, rot = get_world(go_to_tr.get(gid, 0))

            if t == "BoxCollider2D":
                ox = tt.get("m_Offset", {}).get("x", 0.0)
                oy = tt.get("m_Offset", {}).get("y", 0.0)
                hx = tt.get("m_Size", {}).get("x", 0.0) * 0.5
                hy = tt.get("m_Size", {}).get("y", 0.0) * 0.5
                x0, y0, x1, y1 = box_aabb_world(wx, wy, sx, sy, rot, ox, oy, hx, hy)
            else:
                pts = [p for path in tt.get("m_Points", {}).get("m_Paths", []) for p in path]
                if not pts:
                    continue
                rad = math.radians(rot)
                ca, sa = math.cos(rad), math.sin(rad)
                ox = tt.get("m_Offset", {}).get("x", 0.0)
                oy = tt.get("m_Offset", {}).get("y", 0.0)
                xs, ys = [], []
                for p in pts:
                    lx = (ox + p["x"]) * sx
                    ly = (oy + p["y"]) * sy
                    xs.append(wx + lx * ca - ly * sa)
                    ys.append(wy + lx * sa + ly * ca)
                x0, y0, x1, y1 = min(xs), min(ys), max(xs), max(ys)

            bw, bh = x1 - x0, y1 - y0
            if x1 <= 0.2 or x0 >= rw - 0.2 or y1 <= 0.2 or y0 >= rh - 0.2:
                continue

            # Updrafts (BoxCollider2D only)
            if t == "BoxCollider2D" and any(k in low for k in ("updraft", "wind_zone", "air_current", "steam_vent", "thermal")):
                if bw >= 0.8 and bh >= 1.5 and bw <= 40.0 and bh <= 80.0:
                    updrafts.append((round(x0, 2), round(y0, 2), round(x1, 2), round(y1, 2)))
                continue

            # Hazards (skip triggers/markers/particles)
            if any(k in low for k in HAZ_SKIP):
                continue
            is_lava = any(k in low for k in ("lava", "acid", "magma")) or (glayer == 17 and any(k in low for k in ("coal", "ember", "steam_burn")))
            is_spike = any(k in low for k in ("spike", "thorn", "bramble"))
            if is_lava or is_spike:
                if 0.3 <= bw <= 320.0 and 0.2 <= bh <= 40.0:
                    # Spawn safety guard: never place a hazard overlapping room spawn point
                    if spx is not None and (x0 - 1.5 <= spx <= x1 + 1.5 and y0 - 1.5 <= spy <= y1 + 1.5):
                        continue
                    kind = 1 if is_lava else 0
                    hazards.append((round(x0, 2), round(y0, 2), round(x1, 2), round(y1, 2), kind))
        except Exception:
            pass

    # 2. Mechanisms from active GameObjects
    for gid, (gn, _, _) in gos.items():
        if not is_valid_active(gid):
            continue
        low = gn.lower()
        if any(k in low for k in MECH_SKIP):
            continue
        kind = -1
        if "chest" in low:
            kind = 0
        elif "lever" in low or "switch_gate" in low:
            kind = 1
        elif "toll_machine" in low or "bell_toll_machine" in low:
            kind = 2
        elif "wishboard" in low or "quest_board" in low or "questboard" in low:
            kind = 3
        elif any(k in low for k in ("flea_rescue", "lost_flea", "flea_cage", "trapped_flea")):
            kind = 4
        if kind < 0:
            continue
        wx, wy, sx, sy, rot = get_world(go_to_tr.get(gid, 0))
        if gid in col_off:
            ox, oy = col_off[gid]
            rad = math.radians(rot)
            ca, sa = math.cos(rad), math.sin(rad)
            lx, ly = ox * sx, oy * sy
            wx += lx * ca - ly * sa
            wy += lx * sa + ly * ca
        if 0.8 <= wx <= rw - 0.8 and 0.8 <= wy <= rh - 0.8:
            mechs.append((kind, round(wx, 2), round(wy, 2)))

    # Deduplicate
    hazards.sort()
    h_dedup = []
    for h in hazards:
        if any(dh[4] == h[4] and abs(dh[0] - h[0]) < 0.8 and abs(dh[1] - h[1]) < 0.8 and abs(dh[2] - h[2]) < 0.8 for dh in h_dedup):
            continue
        h_dedup.append(h)

    updrafts.sort()
    u_dedup = []
    for u in updrafts:
        if any(abs(du[0] - u[0]) < 1.0 and abs(du[1] - u[1]) < 1.0 for du in u_dedup):
            continue
        u_dedup.append(u)

    mechs.sort()
    m_dedup = []
    for m in mechs:
        if any(dm[0] == m[0] and abs(dm[1] - m[1]) < 2.5 and abs(dm[2] - m[2]) < 2.5 for dm in m_dedup):
            continue
        m_dedup.append(m)

    return sname, h_dedup[:48], u_dedup[:16], m_dedup[:24]


def main():
    rooms_ref = HD_ROOMS if os.path.isdir(HD_ROOMS) else SD_ROOMS
    spawns = {}
    sf = os.path.join(rooms_ref, "spawns.txt")
    if os.path.isfile(sf):
        for line in open(sf):
            p = line.split()
            if len(p) >= 3:
                spawns[p[0]] = (float(p[1]), float(p[2]))

    rooms = []
    for rp in sorted(glob.glob(os.path.join(rooms_ref, "*.room"))):
        rid = os.path.basename(rp)[:-5]
        hdr = open(rp, "rb").read(10)
        if len(hdr) >= 10:
            _, _, rw, rh = struct.unpack("<4sHHH", hdr)
            sp = spawns.get(rid, (None, None))
            rooms.append((rid, rw, rh, sp[0], sp[1]))

    all_h, all_u, all_m = [], [], []
    with ProcessPoolExecutor(max_workers=10) as ex:
        futs = [ex.submit(scan_scene, r) for r in rooms]
        for f in as_completed(futs):
            sid, hs, us, ms = f.result()
            for x0, y0, x1, y1, k in hs:
                all_h.append((sid, x0, y0, x1, y1, k))
            for x0, y0, x1, y1 in us:
                all_u.append((sid, x0, y0, x1, y1))
            for k, x, y in ms:
                all_m.append((sid, k, x, y))

    all_h.sort()
    all_u.sort()
    all_m.sort()

    hc = "".join(f"{r} {x0:.2f} {y0:.2f} {x1:.2f} {y1:.2f} {k}\n" for r, x0, y0, x1, y1, k in all_h)
    uc = "".join(f"{r} {x0:.2f} {y0:.2f} {x1:.2f} {y1:.2f}\n" for r, x0, y0, x1, y1 in all_u)
    mc = "".join(f"{r} {k} {x:.2f} {y:.2f}\n" for r, k, x, y in all_m)

    for out_dir in (SD_ROOMS, HD_ROOMS):
        if os.path.isdir(out_dir):
            open(os.path.join(out_dir, "hazards.txt"), "w", encoding="utf-8", newline="\n").write(hc)
            open(os.path.join(out_dir, "updrafts.txt"), "w", encoding="utf-8", newline="\n").write(uc)
            open(os.path.join(out_dir, "mechanisms.txt"), "w", encoding="utf-8", newline="\n").write(mc)

    print(f"hazards.txt    : {len(all_h)} boxes across {len({x[0] for x in all_h})} rooms "
          f"(spikes={sum(1 for x in all_h if x[5]==0)}, lava/acid={sum(1 for x in all_h if x[5]==1)})")
    print(f"updrafts.txt   : {len(all_u)} boxes across {len({x[0] for x in all_u})} rooms")
    mk = Counter(x[1] for x in all_m)
    print(f"mechanisms.txt : {len(all_m)} objects across {len({x[0] for x in all_m})} rooms "
          f"(chest={mk[0]}, lever={mk[1]}, toll={mk[2]}, wishboard={mk[3]}, flea={mk[4]})")
    for sid in ("tut_01", "bone_01", "dock_01", "greymoor_01", "bonetown", "belltown"):
        print(f"  {sid:12s}: haz={sum(1 for x in all_h if x[0]==sid):2d} upd={sum(1 for x in all_u if x[0]==sid):2d} "
              f"mech={[(x[1], x[2], x[3]) for x in all_m if x[0]==sid][:5]}")


if __name__ == "__main__":
    main()
