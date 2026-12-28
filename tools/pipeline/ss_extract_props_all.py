#!/usr/bin/env python3
"""10-thread extractor for ALL small interactive room elements across 612 Silksong rooms:
  kind 0: Rosary String / Shrine (slash -> drops Rosaries!)
  kind 1: Shell Shard Fossil (slash 3x -> drops Shell Shards!)
  kind 2: Breakable Pot / Bell Pile / Moss Ball / Skull (slash -> shatters!)
  kind 3: Pogo Bouncer / Bud (down-slash -> high bounce!)
  kind 4: Glowing Lantern / Lamp Bug (warm atmospheric glow + slash flicker!)
  kind 5: Lore Tablet / Signpost (press UP -> inspect!)
Writes romfs_hd/rooms/props.txt and romfs/rooms/props.txt:
  room kind x y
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

def classify_prop(name_low, layer):
    if any(b in name_low for b in ("empty", "part", "audio", "sfx", "camlock", "detector", "splat", "corpse", "light_ray", "glow")):
        return -1
    if any(k in name_low for k in ("rosary_string", "rosary_shrine", "rosary_cache", "rosary_pile")):
        return 0
    if any(k in name_low for k in ("shell shard fossil", "shard_fossil", "shard_rock", "geo_rock", "geo rock", "shell_shard_node")):
        return 1
    if any(k in name_low for k in ("generic_break_pot", "bell_pile_breakable", "moss_ball_break", "barnacle_basic_break", "bone_goomba_skull_break", "break_pot", "break_barrel", "break_crate", "breakable_pot")):
        return 2
    if name_low == "bouncer" or any(k in name_low for k in ("bouncer", "pogo_bud", "bounce_pod", "bounce_bell", "bounce_flower")):
        if layer in (0, 8, 11, 19, 20):
            return 3
    if any(k in name_low for k in ("lamp_bug", "shop_lamp_bug", "hanging_lamp", "street_lamp")):
        return 4
    if any(k in name_low for k in ("lore_tablet", "lore tablet", "signpost", "inspect_tablet", "tablet_inspect")):
        return 5
    return -1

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

    def wpos(gid):
        wx, wy, _, _, _ = get_world(go_to_tr.get(gid, 0))
        return wx, wy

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

    props = []
    seen_cell = set()
    for gid, (gn, lay, act) in gos.items():
        if not act or not is_active_chain(gid): continue
        kind = classify_prop(gn.lower(), lay)
        if kind < 0: continue
        wx, wy = wpos(gid)
        if not (1.0 < wx < rw - 1.0 and 1.0 < wy < rh - 1.0):
            continue
        key = (kind, int(round(wx * 0.5)), int(round(wy * 0.5)))
        if key in seen_cell: continue
        seen_cell.add(key)
        props.append((kind, round(wx, 2), round(wy, 2)))

    # Cap per room to 48 most-relevant props (prioritizing caches, fossils, bouncers, lore, pots, lamps)
    props.sort(key=lambda p: (p[0], p[1], p[2]))
    return sname, props[:48]

def main():
    rooms = []
    for rp in sorted(glob.glob(os.path.join(HD_ROOMS, "*.room"))):
        rid = os.path.basename(rp)[:-5]
        with open(rp, "rb") as rf:
            hdr = rf.read(10)
        if len(hdr) >= 10:
            _, _, rw, rh = struct.unpack("<4sHHH", hdr)
            rooms.append((rid, rw, rh))

    all_p = []
    by_kind = [0] * 6
    with ProcessPoolExecutor(max_workers=10) as ex:
        futs = [ex.submit(scan_scene, r) for r in rooms]
        for f in as_completed(futs):
            sname, pl = f.result()
            for kind, x, y in pl:
                all_p.append((sname, kind, x, y))
                by_kind[kind] += 1
    all_p.sort()

    out_hd = os.path.join(HD_ROOMS, "props.txt")
    with open(out_hd, "w") as f:
        for sname, kind, x, y in all_p:
            f.write(f"{sname} {kind} {x:.2f} {y:.2f}\n")
    shutil.copy2(out_hd, os.path.join(SD_ROOMS, "props.txt"))
    n_rooms = len(set(x[0] for x in all_p))
    print(f"Extracted {len(all_p)} interactive small room props across {n_rooms} rooms:")
    labels = ["RosaryStrings/Shrines", "ShellShardFossils", "BreakablePots/Piles/Balls", "PogoBouncers", "Lanterns/LampBugs", "LoreTablets/Signs"]
    for i, lb in enumerate(labels):
        print(f"  kind {i} ({lb:26s}): {by_kind[i]}")
    print("Sample tut_01:", [x for x in all_p if x[0] == "tut_01"][:10])
    print("Sample bonetown:", [x for x in all_p if x[0] == "bonetown"][:10])

if __name__ == "__main__":
    main()
