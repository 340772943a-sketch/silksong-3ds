#!/usr/bin/env python3
"""10-thread extractor for ALL breakable vine walls / breakable barriers across 612 Silksong rooms.
Writes romfs_hd/rooms/barriers.txt and romfs/rooms/barriers.txt:
  room x0 y0 x1 y1 hp kind  (kind: 0=vine, 1=wall/bone/silk)
"""
import glob, math, os, shutil, struct, warnings
from concurrent.futures import ProcessPoolExecutor, as_completed
import UnityPy

def quat_to_z_deg(q):
    if isinstance(q, dict):
        qx, qy, qz, qw = q.get("x", 0.0), q.get("y", 0.0), q.get("z", 0.0), q.get("w", 1.0)
    else:
        qx, qy, qz, qw = getattr(q, "x", 0.0), getattr(q, "y", 0.0), getattr(q, "z", 0.0), getattr(q, "w", 1.0)
    siny = 2.0 * (qw * qz + qx * qy)
    cosy = 1.0 - 2.0 * (qy * qy + qz * qz)
    return math.degrees(math.atan2(siny, cosy))

warnings.filterwarnings("ignore")
UnityPy.config.FALLBACK_UNITY_VERSION = '6000.0.61f1'

SCENES_DIR = os.path.join(os.environ.get("SS_GAME_DIR", ""), "Hollow Knight Silksong_Data", "StreamingAssets", "aa", "StandaloneWindows64", "scenes_scenes_scenes")
HD_ROOMS   = os.path.join(os.environ.get("SS_WORK_DIR", os.path.join(os.getcwd(), "ss3ds_work")), "romfs_hd", "rooms")
SD_ROOMS   = os.path.join(os.environ.get("SS_WORK_DIR", os.path.join(os.getcwd(), "ss3ds_work")), "romfs", "rooms")

BARRIER_KW = (
    "moss vine cluster", "vinewall", "vine wall", "vine_wall",
    "breakable wall", "breakable_wall", "break_wall", "silk_wall",
    "bramble_wall", "thorn_wall", "bone_barrier", "breakable barrier",
)

def scan_scene(args):
    sname, rw, rh = args
    bpath = os.path.join(SCENES_DIR, f"{sname}.bundle")
    if not os.path.exists(bpath):
        return sname, []
    try:
        env = UnityPy.load(bpath)
    except Exception:
        return sname, []

    gos, trs, go_to_tr = {}, {}, {}
    for obj in env.objects:
        t = obj.type.name
        if t == "GameObject":
            try:
                d = obj.read()
                gos[obj.path_id] = (d.m_Name, getattr(d, "m_Layer", -1), getattr(d, "m_IsActive", True))
            except Exception:
                pass
        elif t == "Transform":
            try:
                d = obj.read()
                lp, ls = d.m_LocalPosition, d.m_LocalScale
                lr = getattr(d, "m_LocalRotation", None)
                rot = quat_to_z_deg(lr) if lr is not None else 0.0
                par = d.m_Father.path_id if d.m_Father else 0
                gid = d.m_GameObject.path_id if d.m_GameObject else 0
                trs[obj.path_id] = (lp.x, lp.y, ls.x, ls.y, rot, par, gid)
                go_to_tr[gid] = obj.path_id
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
            sx *= psx; sy *= psy; rot += prot
        res = (x, y, sx, sy, rot)
        world_cache[tid] = res
        return res

    def is_active_chain(gid):
        tid = go_to_tr.get(gid, 0)
        seen = set()
        while tid and tid in trs and tid not in seen:
            seen.add(tid)
            g = trs[tid][6]
            if g in gos and not gos[g][2]:
                if gos[g][0] != "Normal World":
                    return False
            tid = trs[tid][5]
        return True

    bars = []
    for obj in env.objects:
        if obj.type.name != "BoxCollider2D":
            continue
        try:
            tt = obj.read_typetree()
            if not tt.get("m_Enabled", 1):
                continue
            gid = tt["m_GameObject"]["m_PathID"]
            gn, glayer, active = gos.get(gid, ("?", -1, True))
            if not active or not is_active_chain(gid):
                continue
            low = gn.lower()
            if "camlock" in low or "detector" in low or "particle" in low:
                continue
            if not any(k in low for k in BARRIER_KW):
                continue
            wx, wy, sx, sy, rot = get_world(go_to_tr.get(gid, 0))
            ox = tt.get("m_Offset", {}).get("x", 0.0)
            oy = tt.get("m_Offset", {}).get("y", 0.0)
            hx = tt.get("m_Size", {}).get("x", 0.0) * 0.5
            hy = tt.get("m_Size", {}).get("y", 0.0) * 0.5
            rad = math.radians(rot)
            ca, sa = math.cos(rad), math.sin(rad)
            xs, ys = [], []
            for dx in (-hx, hx):
                for dy in (-hy, hy):
                    lx = (ox + dx) * sx; ly = (oy + dy) * sy
                    xs.append(wx + lx * ca - ly * sa)
                    ys.append(wy + lx * sa + ly * ca)
            x0, x1 = min(xs), max(xs)
            y0, y1 = min(ys), max(ys)
            bw, bh = x1 - x0, y1 - y0
            if bw >= 0.4 and bh >= 1.2 and bw <= 10.0 and bh <= 16.0 and x1 > 0.5 and x0 < rw - 0.5 and y1 > 0.5 and y0 < rh - 0.5:
                kind = 0 if ("vine" in low or "bramble" in low or "moss" in low) else 1
                hp = 2 if kind == 0 else 3
                bars.append((round(x0, 2), round(y0, 2), round(x1, 2), round(y1, 2), hp, kind))
        except Exception:
            pass

    bars.sort()
    dedup = []
    for b in bars:
        if dedup and abs(dedup[-1][0] - b[0]) < 0.8 and abs(dedup[-1][1] - b[1]) < 0.8:
            continue
        dedup.append(b)
    return sname, dedup

def main():
    rooms = []
    for rp in sorted(glob.glob(os.path.join(HD_ROOMS, "*.room"))):
        rid = os.path.basename(rp)[:-5]
        with open(rp, "rb") as rf:
            hdr = rf.read(10)
        if len(hdr) >= 10:
            _, _, rw, rh = struct.unpack("<4sHHH", hdr)
            rooms.append((rid, rw, rh))

    all_b = []
    with ProcessPoolExecutor(max_workers=10) as ex:
        futs = [ex.submit(scan_scene, r) for r in rooms]
        for f in as_completed(futs):
            sname, bl = f.result()
            for b in bl:
                all_b.append((sname, *b))
    all_b.sort()

    out_hd = os.path.join(HD_ROOMS, "barriers.txt")
    with open(out_hd, "w") as f:
        for row in all_b:
            f.write(f"{row[0]} {row[1]:.2f} {row[2]:.2f} {row[3]:.2f} {row[4]:.2f} {row[5]} {row[6]}\n")
    shutil.copy2(out_hd, os.path.join(SD_ROOMS, "barriers.txt"))
    b_rooms = len(set(x[0] for x in all_b))
    print(f"Extracted {len(all_b)} breakable barriers across {b_rooms} rooms")
    print("Sample tut_01/tut_02:", [x for x in all_b if x[0] in ("tut_01", "tut_02")][:10])
    print("Sample others:", [x for x in all_b if x[0] not in ("tut_01", "tut_02")][:10])

if __name__ == "__main__":
    main()
