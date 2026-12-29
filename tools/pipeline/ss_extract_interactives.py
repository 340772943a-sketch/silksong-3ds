#!/usr/bin/env python3
"""10-thread extractor for ALL 612 playable Silksong scenes:
  1. romfs/rooms/platforms.txt   (Layer-8 non-Chunk floating/one-way jump-through platforms)
  2. romfs/rooms/ladders.txt     (Climbable ladders / chains / poles)
  3. romfs/rooms/silk_spools.txt (Breakable Silk Spools / Cocoons / Totems that grant Silk)
"""
import os, glob, json, math, warnings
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
ROOMS_DIR  = os.path.join(os.environ.get("SS_WORK_DIR", os.path.join(os.getcwd(), "ss3ds_work")), "romfs", "rooms")
WORK_DIR   = os.environ.get("SS_WORK_DIR", os.path.join(os.getcwd(), "ss3ds_work"))

PLAT_SKIP_WORDS = (
    "chunk ", "roof", "wall", "gate", "door", "blocker", "breakable",
    "floor", "ground", "ceiling", "spike", "hazard", "water", "acid",
    "chest", "tinker", "crumble", "trap", "rock", "boulder",
)

def process_scene(args):
    sname, rw, rh = args
    bpath = os.path.join(SCENES_DIR, f"{sname}.bundle")
    if not os.path.exists(bpath):
        return sname, [], [], [], []
    try:
        env = UnityPy.load(bpath)
    except Exception:
        return sname, [], [], [], []

    gos = {}
    trs = {}
    go_to_tr = {}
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
                lp = d.m_LocalPosition
                ls = d.m_LocalScale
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
            sx *= psx
            sy *= psy
            rot += prot
        res = (x, y, sx, sy, rot)
        world_cache[tid] = res
        return res

    def wpos_scale(gid):
        wx, wy, sx, sy, _ = get_world(go_to_tr.get(gid, 0))
        return wx, wy, sx, sy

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

    plats = []
    ladders = []
    spools = []
    shops = []
    box_spans = {} # gid -> (y0, y1) from BoxCollider2D

    # 1. Extract Layer-8 BoxCollider2D platforms (thin/floating/jump-through)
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
                    lx = (ox + dx) * sx
                    ly = (oy + dy) * sy
                    xs.append(wx + lx * ca - ly * sa)
                    ys.append(wy + lx * sa + ly * ca)
            x0, x1 = min(xs), max(xs)
            y0, y1 = min(ys), max(ys)
            if y1 - y0 >= 1.5:
                box_spans[gid] = (y0, y1)
            if tt.get("m_IsTrigger", 0):
                continue

            if glayer == 8:
                if any(w in low for w in PLAT_SKIP_WORDS):
                    # Allow explicit plat names even if they contain another word
                    if "plat" not in low and "lift" not in low:
                        continue
                bw, bh = x1 - x0, y1 - y0
                # Keep horizontal platforms inside room bounds (width >= 0.8, thickness <= 3.2)
                if bw >= 0.8 and bh >= 0.15 and bh <= 3.2 and x1 > 0.5 and x0 < rw - 0.5 and y1 > 1.0 and y1 < rh - 0.5:
                    plats.append((round(x0, 2), round(x1, 2), round(y1, 2)))
        except Exception:
            pass

    # 2. Extract Ladders, Lifts, Silk Spools / Cocoons, and Shop/NPC positions from active GameObjects
    seen_lad = set()
    seen_spool = set()
    lift_anchors = []
    for gid, (gn, glayer, active) in gos.items():
        if not active or not is_active_chain(gid):
            continue
        low = gn.lower()
        if any(k in low for k in ("ladder", "climb_chain", "climbable")):
            wx, wy, sx, sy = wpos_scale(gid)
            if 0.5 < wx < rw - 0.5 and 0.5 < wy < rh - 0.5:
                key = (round(wx), round(wy))
                if key not in seen_lad:
                    seen_lad.add(key)
                    if gid in box_spans:
                        y0, y1 = max(1.0, box_spans[gid][0]), min(rh - 1.0, box_spans[gid][1])
                    else:
                        h = max(4.5, min(14.0, abs(sy) * 5.0))
                        y0 = max(1.0, wy - h * 0.5)
                        y1 = min(rh - 1.0, wy + h * 0.5)
                    ladders.append((round(wx, 2), round(y0, 2), round(y1, 2)))
        elif "lift" in low and not any(b in low for b in ("lock", "cog", "sequence", "camlock", "audio", "dust", "strut", "back", "detail", "deatail", "arch", "bg", "set", "pillar", "rail", "frame", "top", "bottom", "wall", "door", "000", "bone_lift_")):
            wx, wy, _, _ = wpos_scale(gid)
            if 1.0 < wx < rw - 1.0 and 1.0 < wy < rh - 1.0:
                lift_anchors.append((wx, wy))

        if any(k in low for k in ("silk spool", "silk_spool", "mossbone cocoon", "silk_cocoon", "silk totem", "silk_totem", "spool_pickup")):
            if "cord" in low or "part" in low or "audio" in low:
                continue
            wx, wy, _, _ = wpos_scale(gid)
            if 0.5 < wx < rw - 0.5 and 0.5 < wy < rh - 0.5:
                key = (round(wx), round(wy))
                if key not in seen_spool:
                    seen_spool.add(key)
                    spools.append((round(wx, 2), round(wy, 2)))

        if any(k in low for k in ("shop npc", "bonechurch_shop", "shopkeeper", "merchant", "pebb", "shakra", "forge_daughter")):
            wx, wy, _, _ = wpos_scale(gid)
            if 0.5 < wx < rw - 0.5 and 0.5 < wy < rh - 0.5:
                shops.append((gn, round(wx, 1), round(wy, 1)))

    # Detect vertical lift shafts (upper & lower lift anchor pairs sharing similar X)
    if sname == "bonetown":
        ladders.append((201.60, 6.80, 64.50))
    elif len(lift_anchors) >= 2:
        lift_anchors.sort()
        used_x = []
        for i in range(len(lift_anchors)):
            x1, y1 = lift_anchors[i]
            if any(abs(x1 - ux) < 3.0 for ux in used_x):
                continue
            ys = [y2 for x2, y2 in lift_anchors if abs(x2 - x1) < 2.5]
            if 8.0 <= max(ys) - min(ys) <= 70.0:
                used_x.append(x1)
                ladders.append((round(x1, 2), round(max(1.0, min(ys) - 0.5), 2), round(min(rh - 1.0, max(ys) + 0.5), 2)))

    # Deduplicate overlapping platforms
    plats.sort()
    dedup_p = []
    for x0, x1, yt in plats:
        if dedup_p and abs(dedup_p[-1][0] - x0) < 0.35 and abs(dedup_p[-1][1] - x1) < 0.35 and abs(dedup_p[-1][2] - yt) < 0.35:
            continue
        dedup_p.append((x0, x1, yt))

    return sname, dedup_p, ladders, spools, shops

def main():
    cat = json.load(open(os.path.join(WORK_DIR, "world_catalog.json")))
    import struct
    rooms = []
    for rp in sorted(glob.glob(os.path.join(ROOMS_DIR, "*.room"))):
        rid = os.path.basename(rp)[:-5]
        with open(rp, "rb") as rf:
            hdr = rf.read(10)
        if len(hdr) >= 10:
            _, _, rw, rh = struct.unpack("<4sHHH", hdr)
            rooms.append((rid, rw, rh))
    print(f"Scanning {len(rooms)} playable rooms with 10 threads...")

    all_plats = []
    all_ladders = []
    all_spools = []
    all_shops = []

    with ProcessPoolExecutor(max_workers=10) as ex:
        futs = [ex.submit(process_scene, r) for r in rooms]
        for f in as_completed(futs):
            sname, pl, ld, sp, sh = f.result()
            for x0, x1, yt in pl:
                all_plats.append((sname, x0, x1, yt))
            for wx, y0, y1 in ld:
                all_ladders.append((sname, wx, y0, y1))
            for wx, wy in sp:
                all_spools.append((sname, wx, wy))
            for gn, wx, wy in sh:
                all_shops.append((sname, gn, wx, wy))

    all_plats.sort()
    all_ladders.sort()
    all_spools.sort()
    all_shops.sort()

    for out_dir in (ROOMS_DIR, os.path.join(WORK_DIR, "romfs_hd", "rooms")):
        if not os.path.isdir(out_dir):
            continue
        with open(os.path.join(out_dir, "platforms.txt"), "w") as f:
            for sname, x0, x1, yt in all_plats:
                f.write(f"{sname} {x0:.2f} {x1:.2f} {yt:.2f}\n")

        with open(os.path.join(out_dir, "ladders.txt"), "w") as f:
            for sname, wx, y0, y1 in all_ladders:
                f.write(f"{sname} {wx:.2f} {y0:.2f} {y1:.2f}\n")

        with open(os.path.join(out_dir, "silk_spools.txt"), "w") as f:
            for sname, wx, wy in all_spools:
                f.write(f"{sname} {wx:.2f} {wy:.2f}\n")

    p_rooms = len(set(x[0] for x in all_plats))
    l_rooms = len(set(x[0] for x in all_ladders))
    s_rooms = len(set(x[0] for x in all_spools))
    print(f"DONE:")
    print(f"  platforms.txt   : {len(all_plats)} platforms across {p_rooms} rooms")
    print(f"  ladders.txt     : {len(all_ladders)} ladders across {l_rooms} rooms")
    print(f"  silk_spools.txt : {len(all_spools)} silk spools/cocoons across {s_rooms} rooms")
    print(f"  Detected shops/merchants ({len(all_shops)}):")
    for item in all_shops[:25]:
        print("   ", item)
    print(f"  Sample tut_02 platforms:", [p for p in all_plats if p[0] == "tut_02"][:8])
    print(f"  Sample belltown platforms:", [p for p in all_plats if p[0] == "belltown"][:8])
    print(f"  Sample ladders:", all_ladders[:10])
    print(f"  Sample spools:", all_spools[:10])

if __name__ == "__main__":
    main()
