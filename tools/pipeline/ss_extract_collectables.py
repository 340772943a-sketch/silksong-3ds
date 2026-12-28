#!/usr/bin/env python3
"""10-thread extractor for ALL authentic Hollow Knight: Silksong collectibles
across all 612 playable rooms:
  - moss_berry      (moss_berry_fruit / Mossberry Pickup / Berry items)
  - mask_shard      (Heart Piece / Mask Shard)
  - spool_fragment  (Silk Spool Fragment / Spool Piece)
  - memory_locket   (Crest Socket Unlocker / Memory Locket)
  - needle_upgrade  (Pale Oil)
  - craftmetal      (Craftmetal / Tool Metal)
  - simple_key      (Simple Key)
  - rosary_bundle   (Rosary_Set / Rosary Necklace / Rosary String item pickup)
  - shard_bundle    (Shard Pouch / Shell Shard Bundle)
  - relic           (Weaver Totem / Ancient Egg / Relic / Psalm Cylinder / Journal / etc.)

Merges cleanly with existing canonical ability/skill pickups (has* / skill_*) in
romfs/rooms/pickups.txt and romfs_hd/rooms/pickups.txt without duplicating them or
adding fake tut_01 ability orbs.
"""
import glob
import json
import math
import os
import shutil
import struct
import warnings
from collections import Counter
from concurrent.futures import ProcessPoolExecutor, as_completed

import UnityPy

warnings.filterwarnings("ignore")
UnityPy.config.FALLBACK_UNITY_VERSION = "6000.0.61f1"

GAME_DIR = os.environ.get("SS_GAME_DIR", "")
WORK_DIR = os.environ.get("SS_WORK_DIR", os.path.join(os.getcwd(), "ss3ds_work"))
AA_DIR = os.path.join(GAME_DIR, "Hollow Knight Silksong_Data", "StreamingAssets", "aa", "StandaloneWindows64")
SCENES_DIR = os.path.join(AA_DIR, "scenes_scenes_scenes")
SD_ROOMS = os.path.join(WORK_DIR, "romfs", "rooms")
HD_ROOMS = os.path.join(WORK_DIR, "romfs_hd", "rooms")
COLLECT_DIR = os.path.join(AA_DIR, "dataassets_assets_assets", "dataassets", "collectables")


def quat_to_z_deg(q):
    if isinstance(q, dict):
        qx, qy, qz, qw = q.get("x", 0.0), q.get("y", 0.0), q.get("z", 0.0), q.get("w", 1.0)
    else:
        qx, qy, qz, qw = getattr(q, "x", 0.0), getattr(q, "y", 0.0), getattr(q, "z", 0.0), getattr(q, "w", 1.0)
    siny = 2.0 * (qw * qz + qx * qy)
    cosy = 1.0 - 2.0 * (qy * qy + qz * qz)
    return math.degrees(math.atan2(siny, cosy))


def build_item_index():
    """Map (normalized_bundle_rel, path_id) -> item m_Name."""
    idx = {}
    if not os.path.isdir(COLLECT_DIR):
        return idx
    for bp in sorted(glob.glob(os.path.join(COLLECT_DIR, "*.bundle"))):
        rel = os.path.relpath(bp, AA_DIR).replace("\\", "/")
        try:
            env = UnityPy.load(bp)
            for o in env.objects:
                if o.type.name == "MonoBehaviour":
                    try:
                        d = o.read_typetree()
                        nm = d.get("m_Name", "")
                        if nm:
                            idx[(rel, o.path_id)] = nm
                    except Exception:
                        pass
        except Exception:
            pass
    return idx


def classify_item(item_name: str, go_name: str = "") -> str:
    low = (item_name + " " + go_name).lower()
    if "mossberry" in low or "moss_berry" in low or "moss berry" in low or "berry" in low:
        return "moss_berry"
    if "pale_oil" in low or "pale oil" in low or "oil" in item_name.lower():
        return "needle_upgrade"
    if "heart piece" in low or "heart_piece" in low or "mask shard" in low or "mask_shard" in low:
        return "mask_shard"
    if "spool fragment" in low or "spool_fragment" in low or "spool piece" in low or "silkspoolpiece" in low or "spool_piece" in low:
        return "spool_fragment"
    if "crest socket unlocker" in low or "memory locket" in low or "locket" in low:
        return "memory_locket"
    if "craftmetal" in low or "tool metal" in low or "tool_metal" in low:
        return "craftmetal"
    if "simple key" in low or "simple_key" in low or "ward key" in low or "slab key" in low or "key" in item_name.lower():
        return "simple_key"
    if "rosary" in low:
        return "rosary_bundle"
    if "shard" in low and ("pouch" in low or "bundle" in low or "pack" in low or "set" in low):
        return "shard_bundle"
    if any(k in low for k in ("totem", "relic", "cylinder", "egg", "seal", "idol", "psalm", "chorus", "brooch", "tablet", "scroll", "hymn", "choral", "crest")):
        return "relic"
    return "relic"


_CAB_MAP = None
_ITEM_IDX = None
_ROOMS_REF = None


def _init_worker(cab_map, item_idx, rooms_ref):
    global _CAB_MAP, _ITEM_IDX, _ROOMS_REF
    _CAB_MAP = cab_map
    _ITEM_IDX = item_idx
    _ROOMS_REF = rooms_ref


def snap_open(sid, x, y, rw, rh):
    rp = os.path.join(_ROOMS_REF, f"{sid}.room")
    if not os.path.isfile(rp):
        return x, y
    d = open(rp, "rb").read()
    solid = d[152:]
    stride = rw
    def is_s(ix, iy):
        if ix < 0 or iy < 0 or ix >= rw or iy >= rh:
            return True
        idx = iy * stride + ix
        byte_i = idx >> 3
        if byte_i >= len(solid):
            return True
        return bool((solid[byte_i] >> (idx & 7)) & 1)

    ix, iy = int(x), int(y)
    # Only snap if deeply buried inside solid terrain (center AND all 4 cardinal neighbors solid).
    if not (is_s(ix, iy) and is_s(ix - 1, iy) and is_s(ix + 1, iy) and is_s(ix, iy - 1) and is_s(ix, iy + 1)):
        return x, y
    for r in range(1, 7):
        for dy in range(-r, r + 1):
            for dx in range(-r, r + 1):
                tx, ty = ix + dx, iy + dy
                if 0 <= tx < rw and 0 <= ty < rh and not is_s(tx, ty):
                    return float(tx) + 0.5, float(ty) + 0.5
    return x, y


def scan_scene(args):
    sname, rw, rh = args
    bp = os.path.join(SCENES_DIR, f"{sname}.bundle")
    if not os.path.isfile(bp):
        return sname, []
    try:
        env = UnityPy.load(bp)
    except Exception:
        return sname, []

    gos, trs, go_to_tr, col_off = {}, {}, {}, {}
    for o in env.objects:
        t = o.type.name
        if t == "GameObject":
            try:
                d = o.read_typetree()
                gos[o.path_id] = (d.get("m_Name", ""), bool(d.get("m_IsActive", 1)))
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

    def get_col_pos(gid):
        wx, wy, sx, sy, rot = get_world(go_to_tr.get(gid, 0))
        if gid in col_off:
            ox, oy = col_off[gid]
            rad = math.radians(rot)
            ca, sa = math.cos(rad), math.sin(rad)
            lx, ly = ox * sx, oy * sy
            wx += lx * ca - ly * sa
            wy += lx * sa + ly * ca
        return wx, wy

    def is_valid_active(gid):
        tid = go_to_tr.get(gid, 0)
        seen = set()
        while tid and tid in trs and tid not in seen:
            seen.add(tid)
            g = trs[tid][6]
            nm, act = gos.get(g, ("", True))
            if "Black Thread World" in nm:
                return False
            if not act and nm != "Normal World":
                return False
            tid = trs[tid][5]
        return True

    found = []

    # 1. All CollectableItemPickup MonoBehaviours
    for o in env.objects:
        if o.type.name != "MonoBehaviour":
            continue
        try:
            d = o.read_typetree()
        except Exception:
            continue
        if "OnPickedUp" in d and "item" in d:
            gid = d.get("m_GameObject", {}).get("m_PathID", 0)
            if not is_valid_active(gid):
                continue
            gn = gos.get(gid, ("", True))[0]
            it = d.get("item", {})
            fid = it.get("m_FileID", 0)
            pid = it.get("m_PathID", 0)
            item_name = ""
            if fid > 0:
                try:
                    exts = [e.path for e in o.assets_file.externals]
                    if fid <= len(exts):
                        rel = _CAB_MAP.get(os.path.basename(exts[fid - 1]), "").replace("\\", "/")
                        item_name = _ITEM_IDX.get((rel, pid), "")
                except Exception:
                    pass
            kind = classify_item(item_name, gn)
            panim = 1 if int(d.get("pickupAnim", 0)) == 1 else 0
            wx, wy = get_col_pos(gid)
            if 0.8 <= wx <= rw - 0.8 and 0.8 <= wy <= rh - 0.8:
                wx, wy = snap_open(sname, wx, wy, rw, rh)
                found.append((kind, round(wx, 2), round(wy, 2), panim))

    # 2. All moss_berry_fruit / Mossberry Pickup GameObjects
    for gid, (gn, _) in gos.items():
        low = gn.lower()
        if low in ("moss_berry_fruit", "mossberry pickup") or "mossberry_pickup" in low:
            if not is_valid_active(gid):
                continue
            wx, wy = get_col_pos(gid)
            if 0.8 <= wx <= rw - 0.8 and 0.8 <= wy <= rh - 0.8:
                wx, wy = snap_open(sname, wx, wy, rw, rh)
                found.append(("moss_berry", round(wx, 2), round(wy, 2), 0))

    # Deduplicate within 2.5 units per room (same kind)
    found.sort()
    dedup = []
    for kind, x, y, panim in found:
        if any(dk == kind and abs(dx - x) < 2.5 and abs(dy - y) < 2.5 for dk, dx, dy, _ in dedup):
            continue
        dedup.append((kind, x, y, panim))
    return sname, dedup


def main():
    rooms_ref = HD_ROOMS if os.path.isdir(HD_ROOMS) else SD_ROOMS
    cab_path = os.path.join(WORK_DIR, "cab_index.json")
    cab_map = json.load(open(cab_path)) if os.path.isfile(cab_path) else {}
    item_idx = build_item_index()
    print(f"Indexed {len(item_idx)} collectable item assets from {COLLECT_DIR}", flush=True)

    # Preserve existing canonical ability/skill pickups (has* / skill_*)
    canonical = []
    existing_pf = os.path.join(rooms_ref, "pickups.txt")
    if os.path.isfile(existing_pf):
        for line in open(existing_pf):
            p = line.split()
            if len(p) >= 4 and (p[1].startswith("has") or p[1].startswith("skill_")):
                canonical.append((p[0], p[1], float(p[2]), float(p[3]), 1))

    rooms = []
    for rp in sorted(glob.glob(os.path.join(rooms_ref, "*.room"))):
        rid = os.path.basename(rp)[:-5]
        hdr = open(rp, "rb").read(10)
        if len(hdr) >= 10:
            _, _, rw, rh = struct.unpack("<4sHHH", hdr)
            rooms.append((rid, rw, rh))

    extracted = []
    with ProcessPoolExecutor(
        max_workers=10, initializer=_init_worker, initargs=(cab_map, item_idx, rooms_ref)
    ) as ex:
        futs = [ex.submit(scan_scene, r) for r in rooms]
        for f in as_completed(futs):
            sname, items = f.result()
            for kind, x, y, panim in items:
                extracted.append((sname, kind, x, y, panim))

    all_pickups = canonical + extracted
    all_pickups.sort()

    content = "".join(f"{r} {k} {x:.2f} {y:.2f} {a}\n" for r, k, x, y, a in all_pickups)
    for out_dir in (SD_ROOMS, HD_ROOMS):
        if os.path.isdir(out_dir):
            op = os.path.join(out_dir, "pickups.txt")
            with open(op, "w", encoding="utf-8", newline="\n") as fp:
                fp.write(content)
            print(f"Wrote {op}: {len(all_pickups)} total pickups ({len(canonical)} canonical + {len(extracted)} world)")

    kc = Counter(k for _, k, _, _, _ in all_pickups)
    rc = Counter(r for r, _, _, _, _ in all_pickups)
    print("\nCounts by kind:")
    for k, v in sorted(kc.items(), key=lambda x: -x[1]):
        print(f"  {k:18s}: {v}")
    print(f"\nMax pickups in one room: {rc.most_common(5)}")
    for sid in ("tut_01", "tut_01b", "tut_02", "bonetown", "bone_10"):
        hits = [(k, x, y, a) for r, k, x, y, a in all_pickups if r == sid]
        print(f"  {sid:10s}: {hits}")


if __name__ == "__main__":
    main()
