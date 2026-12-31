#!/usr/bin/env python3
"""Fast 10-thread full-world unpacker for ALL 662 Silksong scenes (including 71 bay_* DLC scenes).
Extracts for every playable scene (without slow .lyr PNG rendering):
  - romfs/rooms/<scene>.room   (HKRM v3 solid TileMap bitset, skips if already exists)
  - romfs/rooms/<scene>.meta   (SSM3 CameraLockAreas, TransitionPoint gates+safe entries, SceneManager colors)
  - romfs/rooms/spawns.txt     (guaranteed dry grounded spawn per room)
  - romfs/rooms/water.txt      (Surface Water Regions)
  - romfs/rooms/benches.txt    (authentic RestBenches)
  - romfs/rooms/enemies.txt    (ALL real HealthManager enemies & bosses with exact HP/geo/shards/archetype)
  - romfs/rooms/pickups.txt    (ability/crest/silk-skill pickup locations)
  - ss3ds-work/world_catalog.json (full inventory of playable rooms, enemies, elites, bosses)
"""
import os, sys, glob, json, math, struct, warnings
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
os.makedirs(ROOMS_DIR, exist_ok=True)

SKIP_SCENES = {
    "menu_title", "menu_credits", "pre_menu_intro", "quit_to_menu",
    "end_credits", "end_credits_scroll", "end_game_completion",
    "opening_sequence", "opening_sequence_act3", "permadeath", "demoend", "demostart",
    "cinematic_ending_a", "cinematic_ending_b", "cinematic_ending_c",
    "cinematic_ending_d", "cinematic_ending_e", "city_lace_cutscene",
}

def pad32(s: str) -> bytes:
    b = s.encode("utf-8")[:31]
    return b + b"\x00" * (32 - len(b))

def extract_tilemap(env):
    """Extract tk2dTileMap solid grid -> (rw, rh, solid_fn, solid_bytes) or None."""
    for o in env.objects:
        if o.type.name != "MonoBehaviour":
            continue
        try:
            d = o.read_typetree()
        except Exception:
            continue
        if "width" in d and "height" in d and "layers" in d and isinstance(d["layers"], list) and d["layers"]:
            rw = int(d["width"])
            rh = int(d["height"])
            if rw <= 4 or rh <= 4 or rw > 1024 or rh > 1024:
                continue
            grid = bytearray((rw * rh + 7) // 8)
            divx = int(d.get("partitionSizeX") or 32)
            divy = int(d.get("partitionSizeY") or 32)
            # Layer 0 is the solid collision layer in tk2dTileMap
            L0 = d["layers"][0]
            chunks = L0.get("spriteChannel", {}).get("chunks", [])
            nchunks_x = (rw + divx - 1) // divx
            solid_cnt = 0
            for ci, ch in enumerate(chunks):
                ids = ch.get("spriteIds") or []
                if not ids:
                    continue
                cx0 = (ci % nchunks_x) * divx
                cy0 = (ci // nchunks_x) * divy
                for idx, sid in enumerate(ids):
                    if sid >= 0:
                        lx = idx % divx
                        ly = idx // divx
                        gx = cx0 + lx
                        gy = cy0 + ly
                        if 0 <= gx < rw and 0 <= gy < rh:
                            bi = gy * rw + gx
                            grid[bi >> 3] |= (1 << (bi & 7))
                            solid_cnt += 1
            if solid_cnt < 10:
                continue
            def make_solid(g, w, h):
                def sfn(x, y):
                    if x < 0 or y < 0 or x >= w or y >= h: return True
                    bi = y * w + x
                    return (g[bi >> 3] >> (bi & 7)) & 1
                return sfn
            return rw, rh, make_solid(grid, rw, rh), bytes(grid), solid_cnt
    return None

def safe_pos(rw, rh, solid, waters, wx, wy, gname=""):
    def in_water(x, y):
        for x0, y0, x1, y1 in waters:
            if x0 <= x <= x1 and y0 <= y <= y1 - 0.2:
                return True
        return False
    def clear(ix, iy):
        return (1 < ix < rw - 2 and 1 < iy < rh - 3 and
                not solid(ix, iy) and not solid(ix, iy + 1) and
                not in_water(ix + 0.5, iy + 0.1))

    gn = gname.lower()
    ex, ey = wx, wy
    if gn.startswith("left"):    ex = max(2.2, wx + 2.4)
    elif gn.startswith("right"): ex = min(rw - 2.5, wx - 2.4)
    elif gn.startswith("top"):   ey = min(rh - 4.0, wy - 2.4)
    elif gn.startswith("bot"):   ey = max(2.2, wy + 2.2)
    ex = max(2.0, min(rw - 2.5, ex))
    ey = max(2.0, min(rh - 4.0, ey))

    ix, iy = int(round(ex)), int(round(ey))
    if not clear(ix, iy):
        best = None
        for r in range(1, 24):
            for dy in range(-r, r + 1):
                for dx in range(-r, r + 1):
                    if max(abs(dx), abs(dy)) != r: continue
                    nx, ny = ix + dx, iy + dy
                    if clear(nx, ny):
                        sc = r * 10 + (0 if solid(nx, ny - 1) else 3)
                        if best is None or sc < best[0]: best = (sc, nx, ny)
            if best is not None:
                _, nx, ny = best
                ex, ey = float(nx) + 0.1, float(ny) + 0.1
                break
        else:
            for r in range(24, max(rw, rh), 5):
                found = False
                for dy in range(-r, r + 1, 3):
                    for dx in range(-r, r + 1, 3):
                        nx, ny = ix + dx, iy + dy
                        if clear(nx, ny):
                            ex, ey = float(nx) + 0.1, float(ny) + 0.1
                            found = True; break
                    if found: break
                if found: break
    ix, iy = int(round(ex)), int(round(ey))
    for d in range(0, 6):
        if iy - d >= 2 and solid(ix, iy - d - 1) and clear(ix, iy - d):
            ey = float(iy - d) + 0.1
            break
    return ex, ey

def find_dry_spawn(rw, rh, solid, waters):
    def in_water(x, y):
        for x0, y0, x1, y1 in waters:
            if x0 - 1 <= x <= x1 + 1 and y0 - 1 <= y <= y1 + 1:
                return True
        return False
    spans = []
    for y in range(2, rh - 4):
        run_s = -1
        for x in range(2, rw - 2):
            ok = solid(x, y - 1) and not solid(x, y) and not solid(x, y + 1) and not solid(x, y + 2) and not in_water(x, y)
            if ok and run_s < 0: run_s = x
            elif not ok and run_s >= 0:
                if x - run_s >= 4: spans.append((x - run_s, y, run_s, x - 1))
                run_s = -1
        if run_s >= 0 and (rw - 2) - run_s >= 4:
            spans.append(((rw - 2) - run_s, y, run_s, rw - 3))
    if spans:
        spans.sort(reverse=True)
        _, y, x0, x1 = spans[0]
        return (x0 + x1) * 0.5, float(y) + 0.1
    return safe_pos(rw, rh, solid, waters, rw * 0.5, rh * 0.5)

def classify_enemy(gn, hp, sc):
    n = gn.lower()
    if "spike" not in n and (
        hp >= 110 or "boss" in sc or "mother" in n or "skull king" in n or
        "lace" in n or "bell beast" in n or "widow" in n or "splinter" in n or
        "chorus" in n or "moorwing" in n or "trobbio" in n or "phantom" in n or
        "first sinner" in n or "grand mother" in n or "last judge" in n):
        return "boss"
    if any(k in n for k in ("fly", "gull", "aspid", "mosquito", "wasp", "bat", "moth",
                            "bird", "spitter", "drone", "bee", "wisp", "crow", "vampire",
                            "bellfly", "hover", "float", "wing", "kite",
                            "jelly", "circler", "drifter", "swimmer", "clam air", "clam_air",
                            "flock", "puffer", "balloon", "squid", "ghost", "spirit")):
        return "fly"
    return "crawler"

def process_scene(bp, enemies_only=False, rooms_only=False):
    sc = os.path.basename(bp)[:-7].lower()
    if sc in SKIP_SCENES or sc.startswith("cinematic_"):
        return None
    try:
        env = UnityPy.load(bp)
    except Exception:
        return None

    tm = extract_tilemap(env)
    if tm is None:
        return None
    rw, rh, _solid_orig, solid_bytes, solid_cnt = tm
    solid_ba = bytearray(solid_bytes)
    def solid(x, y):
        if x < 0 or y < 0 or x >= rw or y >= rh:
            return True
        idx = y * rw + x
        return ((solid_ba[idx >> 3] >> (idx & 7)) & 1) != 0

    gos, go_layer, go_active, go_tf, tr, boxes = {}, {}, {}, {}, {}, {}
    for o in env.objects:
        t = o.type.name
        if t == "GameObject":
            gd = o.read_typetree()
            gos[o.path_id] = gd.get("m_Name", "")
            go_layer[o.path_id] = gd.get("m_Layer", -1)
            go_active[o.path_id] = bool(gd.get("m_IsActive", 1))
        elif t == "Transform":
            d = o.read_typetree()
            go_tf[d["m_GameObject"]["m_PathID"]] = o.path_id
            tr[o.path_id] = (
                d["m_LocalPosition"]["x"], d["m_LocalPosition"]["y"],
                d["m_LocalScale"]["x"], d["m_LocalScale"]["y"],
                quat_to_z_deg(d["m_LocalRotation"]),
                d["m_Father"]["m_PathID"],
                d["m_GameObject"]["m_PathID"]
            )
        elif t == "BoxCollider2D":
            d = o.read_typetree()
            boxes[d["m_GameObject"]["m_PathID"]] = (
                d["m_Offset"]["x"], d["m_Offset"]["y"],
                d["m_Size"]["x"], d["m_Size"]["y"]
            )

    world_cache = {}
    def get_world(tid, depth=0):
        if tid in world_cache:
            return world_cache[tid]
        if not tid or tid not in tr or depth > 64:
            return (0.0, 0.0, 1.0, 1.0, 0.0)
        x, y, sx, sy, rot, par, _ = tr[tid]
        if par and par in tr:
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

    def wpos_scale(gid):
        x, y, sx, sy, _ = get_world(go_tf.get(gid, 0))
        return x, y, sx, sy

    def wpos(gid):
        x, y, _, _, _ = get_world(go_tf.get(gid, 0))
        return x, y

    def is_black_thread(gid):
        cur = go_tf.get(gid, 0); seen = set()
        while cur and cur in tr and cur not in seen:
            seen.add(cur)
            g2 = tr[cur][6]
            nm2 = gos.get(g2, "")
            if "Black Thread World" in nm2:
                return True
            cur = tr[cur][5]
        return False

    DYN_COLL_KW = ("gate", "door", "lock", "arena", "battle", "breakable", "crumb", "secret",
                   "lift", "elev", "plat", "bridge", "trap", "switch", "lever", "blocker",
                   "one way", "oneway", "jumpthrough")
    def is_static_terrain_chain(gid):
        cur = go_tf.get(gid, 0); seen = set()
        while cur and cur in tr and cur not in seen:
            seen.add(cur)
            g2 = tr[cur][6]
            if not go_active.get(g2, True):
                return False
            nm2 = gos.get(g2, "").lower()
            if "black thread world" in nm2 or any(k in nm2 for k in DYN_COLL_KW):
                return False
            cur = tr[cur][5]
        return True

    # Stamp missing active non-trigger thick Layer-8 "terrain collider" BoxCollider2Ds into solid_ba!
    stamped_tiles = 0
    if not enemies_only:
        for o in env.objects:
            if o.type.name != "BoxCollider2D":
                continue
            d = o.read_typetree()
            if not d.get("m_Enabled", 1) or d.get("m_IsTrigger", 0):
                continue
            gid = d["m_GameObject"]["m_PathID"]
            if go_layer.get(gid, -1) != 8:
                continue
            nm_norm = " ".join(gos.get(gid, "").lower().replace("_", " ").split())
            if not nm_norm.startswith("terrain collider"):
                continue
            if not is_static_terrain_chain(gid):
                continue
            wx, wy, wsx, wsy, rot = get_world(go_tf.get(gid, 0))
            rm = abs(rot) % 90.0
            if rm > 12.0 and (90.0 - rm) > 12.0:
                continue
            ox, oy = d["m_Offset"]["x"], d["m_Offset"]["y"]
            bx, by = d["m_Size"]["x"], d["m_Size"]["y"]
            cx = wx + ox * wsx
            cy = wy + oy * wsy
            hw = abs(bx * wsx) * 0.5
            hh = abs(by * wsy) * 0.5
            if not ((hw >= 1.5 and hh >= 1.0) or (hw >= 3.0 and hh >= 0.45)):
                continue
            x0 = max(0, int(math.floor(cx - hw + 0.15)))
            x1 = min(rw - 1, int(math.ceil(cx + hw - 0.15)) - 1)
            y0 = max(0, int(math.floor(cy - hh + 0.15)))
            y1 = min(rh - 1, int(math.ceil(cy + hh - 0.15)) - 1)
            for iy in range(y0, y1 + 1):
                row_off = iy * rw
                for ix in range(x0, x1 + 1):
                    idx = row_off + ix
                    if ((solid_ba[idx >> 3] >> (idx & 7)) & 1) == 0:
                        solid_ba[idx >> 3] |= (1 << (idx & 7))
                        stamped_tiles += 1
        solid_bytes = bytes(solid_ba)

    waters, benches, enemies, locks, gates, pickups = [], [], [], [], [], []
    dc = (0.58, 0.63, 0.65, 0.78)
    hl = (0.87, 0.87, 0.85, 0.65)
    inten, sat = 0.65, 0.85

    # Pass 1: water regions first (apply Transform world scale & use visual waterline max(wy, box_top)!)
    for o in env.objects:
        if o.type.name == "BoxCollider2D":
            d = o.read_typetree()
            gid = d["m_GameObject"]["m_PathID"]
            nm = gos.get(gid, "").lower()
            if "surface water" in nm:
                if is_black_thread(gid): continue
                wx, wy, wsx, wsy = wpos_scale(gid)
                ox, oy, bx, by = d["m_Offset"]["x"], d["m_Offset"]["y"], d["m_Size"]["x"], d["m_Size"]["y"]
                cx = wx + ox * wsx
                cy = wy + oy * wsy
                hw = abs(bx * wsx) * 0.5
                hh = abs(by * wsy) * 0.5
                ytop = max(wy, cy + hh)
                waters.append((cx - hw, cy - hh, cx + hw, ytop))

    # Pass 2: benches, pickups, HealthManagers, CameraLockAreas, TransitionPoints, SceneManager
    for o in env.objects:
        if o.type.name == "GameObject":
            nm = gos[o.path_id]
            if nm == "RestBench":
                if is_black_thread(o.path_id): continue
                wx, wy = wpos(o.path_id)
                if 1.0 <= wx <= rw - 1.0 and 1.0 <= wy <= rh - 1.0:
                    benches.append((wx, wy))
            elif any(k in nm.lower() for k in ("ability pickup", "crest pickup", "silk heart", "weaver shrine", "brolly", "walljump", "double jump", "swift step", "silkspear")):
                if is_black_thread(o.path_id): continue
                wx, wy = wpos(o.path_id)
                if 1.0 <= wx <= rw - 1.0 and 1.0 <= wy <= rh - 1.0:
                    pickups.append((nm.replace(" ", "_")[:31], wx, wy))
        elif o.type.name == "MonoBehaviour":
            try:
                d = o.read_typetree()
            except Exception:
                continue
            if "hp" in d and ("smallGeoDrops" in d or "shellShardDrops" in d or "initHp" in d):
                gid = d["m_GameObject"]["m_PathID"]
                if is_black_thread(gid):
                    continue
                gn = gos.get(gid, "Enemy")
                glow = gn.lower()
                if any(skip in glow for skip in ("corpse", "cocoon", "summon", "blocker", "dummy",
                                                 "splinter queen spike", "splinter_queen_spike",
                                                 "pierce dmg receiver", "pierce_dmg_receiver",
                                                 "music box bell", "music_box_bell",
                                                 "red_memory_silk_pod")):
                    continue
                hp = int(d.get("hp") or d.get("initHp") or 15)
                if hp <= 0: hp = 15
                geo = (int(d.get("smallGeoDrops") or 0)
                       + 5 * int(d.get("mediumGeoDrops") or 0)
                       + 25 * int(d.get("largeGeoDrops") or 0))
                sh  = int(d.get("shellShardDrops") or 0)
                wx, wy = wpos(gid)
                kind = classify_enemy(gn, hp, sc)
                if kind == "boss" and (wx < 2 or wy < 2 or wx > rw - 2 or wy > rh - 2):
                    wx, wy = rw * 0.55, min(rh - 4.0, max(4.0, rh * 0.45))
                if not (1.5 <= wx <= rw - 1.5 and 1.5 <= wy <= rh - 1.5):
                    continue
                uw = any(x0 <= wx <= x1 and y0 <= wy <= y1 for x0, y0, x1, y1 in waters)
                if kind == "crawler" and uw:
                    continue
                clean = gn.replace(" ", "_")[:31]
                enemies.append((kind, hp, geo, sh, wx, wy, clean))
            elif "defaultColor" in d and "defaultIntensity" in d:
                c = d["defaultColor"]; h = d.get("heroLightColor", {})
                dc = (float(c["r"]), float(c["g"]), float(c["b"]), float(c.get("a", 1.0)))
                hl = (float(h.get("r", 1)), float(h.get("g", 1)), float(h.get("b", 1)), float(h.get("a", 0.5)))
                inten = float(d["defaultIntensity"]); sat = float(d.get("saturation", 1.0))
            elif "cameraXMin" in d and "cameraYMin" in d:
                x0, x1 = float(d["cameraXMin"]), float(d["cameraXMax"])
                y0, y1 = float(d["cameraYMin"]), float(d["cameraYMax"])
                if x0 >= 0 and x1 > x0 + 5 and y0 >= 0 and y1 > y0 + 5:
                    locks.append((x0, y0, x1, y1))
            elif "targetScene" in d and "entryPoint" in d:
                gid = d["m_GameObject"]["m_PathID"]
                if is_black_thread(gid):
                    continue
                gn = gos.get(gid, "").strip()
                if not gn or "firstEntry" in gn or "firstExit" in gn:
                    continue
                tgt = (d.get("targetScene") or "").lower().strip()
                ent = (d.get("entryPoint") or "").strip()
                wx, wy = wpos(gid)
                bx = boxes.get(gid, (0.0, 0.0, 2.0, 4.0))
                cx, cy = wx + bx[0], wy + bx[1]
                hw, hh = max(1.0, bx[2] * 0.5), max(1.5, bx[3] * 0.5)
                eo = d.get("entryOffset") or {}
                ex, ey = safe_pos(rw, rh, solid, waters, cx + float(eo.get("x", 0)), cy + float(eo.get("y", 0)), gn)
                gx0, gy0, gx1, gy1 = cx - hw, cy - hh, cx + hw, cy + hh
                if gn.lower().startswith(("left", "right")):
                    gy0 = min(gy0, ey - 0.5); gy1 = max(gy1, ey + 2.5)
                gates.append((gn[:15], tgt[:15], ent[:15], gx0, gy0, gx1, gy1, ex, ey))

    sx, sy = find_dry_spawn(rw, rh, solid, waters)
    if sc == "tut_01": sx, sy = 47.94, 6.57
    elif sc == "tut_02": sx, sy = 32.5, 31.2
    elif sc == "tut_03": sx, sy = 58.0, 16.5
    elif sc == "bonetown": sx, sy = 120.0, 6.5

    if rooms_only:
        import shutil
        rp = os.path.join(ROOMS_DIR, f"{sc}.room")
        if stamped_tiles > 0 and os.path.exists(rp):
            with open(rp, "rb") as f:
                old = bytearray(f.read())
            grid_off = 4 + 16 + 128 + 4 # 152 bytes
            sbytes = (rw * rh + 7) // 8
            if len(old) >= grid_off + sbytes:
                old[grid_off:grid_off + sbytes] = solid_bytes
                with open(rp, "wb") as f:
                    f.write(old)
                hd_rp = os.path.join(WORK_DIR, "romfs_hd", "rooms", f"{sc}.room")
                if os.path.isdir(os.path.dirname(hd_rp)):
                    shutil.copy2(rp, hd_rp)
        elif not os.path.exists(rp):
            with open(rp, "wb") as f:
                f.write(b"HKRM")
                f.write(struct.pack("<HHHHff", 3, rw, rh, 0, sx, sy))
                f.write(pad32("") + pad32("") + pad32(sc) + pad32(""))
                f.write(struct.pack("<HH", 1, 0))
                f.write(solid_bytes)
            hd_rp = os.path.join(WORK_DIR, "romfs_hd", "rooms", f"{sc}.room")
            if os.path.isdir(os.path.dirname(hd_rp)):
                shutil.copy2(rp, hd_rp)
        # Regenerate SSM3 .meta against updated solid grid so gate entry points (ex, ey) never clip in solid!
        mp = os.path.join(ROOMS_DIR, f"{sc}.meta")
        with open(mp, "wb") as f:
            f.write(b"SSM3")
            f.write(struct.pack("<HH", len(locks), len(gates)))
            for x0, y0, x1, y1 in locks:
                f.write(struct.pack("<ffff", x0, y0, x1, y1))
            for gn, tgt, ent, x0, y0, x1, y1, ex, ey in gates:
                f.write(struct.pack("<16s16s16sffffff",
                                    gn.encode()[:15], tgt.encode()[:15], ent.encode()[:15],
                                    x0, y0, x1, y1, ex, ey))
            f.write(struct.pack("<ffffffffff", dc[0], dc[1], dc[2], dc[3], hl[0], hl[1], hl[2], hl[3], inten, sat))
        hd_mp = os.path.join(WORK_DIR, "romfs_hd", "rooms", f"{sc}.meta")
        if os.path.isdir(os.path.dirname(hd_mp)):
            shutil.copy2(mp, hd_mp)
        return dict(scene=sc, stamped=stamped_tiles, w=rw, h=rh, spawn=(sx, sy), solid=solid_bytes)

    if not enemies_only:
        # Write .room (only if not already present so baked visual rooms keep exact header)
        rp = os.path.join(ROOMS_DIR, f"{sc}.room")
        if not os.path.exists(rp):
            with open(rp, "wb") as f:
                f.write(b"HKRM")
                f.write(struct.pack("<HHHHff", 3, rw, rh, 0, sx, sy))
                f.write(pad32("") + pad32("") + pad32(sc) + pad32(""))
                f.write(struct.pack("<HH", 1, 0))
                f.write(solid_bytes)

        # Write SSM3 .meta
        mp = os.path.join(ROOMS_DIR, f"{sc}.meta")
        with open(mp, "wb") as f:
            f.write(b"SSM3")
            f.write(struct.pack("<HH", len(locks), len(gates)))
            for x0, y0, x1, y1 in locks:
                f.write(struct.pack("<ffff", x0, y0, x1, y1))
            for gn, tgt, ent, x0, y0, x1, y1, ex, ey in gates:
                f.write(struct.pack("<16s16s16sffffff",
                                    gn.encode()[:15], tgt.encode()[:15], ent.encode()[:15],
                                    x0, y0, x1, y1, ex, ey))
            f.write(struct.pack("<ffffffffff", dc[0], dc[1], dc[2], dc[3], hl[0], hl[1], hl[2], hl[3], inten, sat))

    return dict(scene=sc, w=rw, h=rh, spawn=(sx, sy), waters=waters,
                benches=benches, enemies=enemies, pickups=pickups, ngates=len(gates))

def main():
    import shutil
    enemies_only = "--enemies-only" in sys.argv[1:]
    rooms_only = "--rooms-only" in sys.argv[1:]
    bundles = sorted(glob.glob(f"{SCENES_DIR}/*.bundle"))
    mode = "ROOMS-ONLY" if rooms_only else ("ENEMIES-ONLY" if enemies_only else "FULL")
    print(f"Unpacking ALL {len(bundles)} Silksong scenes ({mode}) across 10 workers...", flush=True)
    results = []
    with ProcessPoolExecutor(max_workers=10) as ex:
        futs = {ex.submit(process_scene, bp, enemies_only, rooms_only): bp for bp in bundles}
        done = 0
        for fut in as_completed(futs):
            done += 1
            res = fut.result()
            if res:
                results.append(res)
            if done % 100 == 0 or done == len(bundles):
                print(f"  [{done:3d}/{len(bundles)}] playable rooms so far: {len(results)}", flush=True)

    if rooms_only:
        results.sort(key=lambda r: r["scene"])
        hd_rooms = os.path.join(WORK_DIR, "romfs_hd", "rooms")
        # Refresh spawns.txt against updated solid grids
        all_spawns = [f"{r['scene']} {r['spawn'][0]:.2f} {r['spawn'][1]:.2f}\n" for r in results]
        sp_p = os.path.join(ROOMS_DIR, "spawns.txt")
        open(sp_p, "w").writelines(all_spawns)
        if os.path.isdir(hd_rooms):
            shutil.copy2(sp_p, os.path.join(hd_rooms, "spawns.txt"))
        # Snap any clipped bench in benches.txt up to open floor tile above solid
        grid_map = {r["scene"]: (r["w"], r["h"], r["solid"]) for r in results}
        bp_txt = os.path.join(ROOMS_DIR, "benches.txt")
        snapped_benches = 0
        if os.path.exists(bp_txt):
            out_lines = []
            for line in open(bp_txt):
                parts = line.split()
                if len(parts) >= 3 and parts[0] in grid_map:
                    rm, bx, by = parts[0], float(parts[1]), float(parts[2])
                    w, h, g = grid_map[rm]
                    ix, iy = int(bx), int(by)
                    def _sol(x, y):
                        if x < 0 or y < 0 or x >= w or y >= h: return True
                        idx = y * w + x
                        return ((g[idx >> 3] >> (idx & 7)) & 1) != 0
                    if _sol(ix, iy):
                        ny = iy
                        while _sol(ix, ny) and ny < h - 2:
                            ny += 1
                        if not _sol(ix, ny):
                            print(f"  Snapped clipped bench {rm}: ({bx:.2f},{by:.2f}) -> ({bx:.2f},{float(ny):.2f})")
                            by = float(ny)
                            snapped_benches += 1
                    out_lines.append(f"{rm} {bx:.2f} {by:.2f}\n")
                else:
                    out_lines.append(line)
            open(bp_txt, "w").writelines(out_lines)
            if os.path.isdir(hd_rooms):
                shutil.copy2(bp_txt, os.path.join(hd_rooms, "benches.txt"))
        updated = [r for r in results if r.get("stamped", 0) > 0]
        updated.sort(key=lambda r: -r["stamped"])
        print(f"\nDONE (rooms-only)! Updated {len(updated)}/{len(results)} rooms, refreshed .meta + spawns.txt, snapped {snapped_benches} bench(es):")
        for r in updated[:20]:
            print(f"  {r['scene']:30s} +{r['stamped']} solid tiles")
        return

    results.sort(key=lambda r: r["scene"])
    all_spawns, all_waters, all_benches, all_enemies, all_pickups = [], [], [], [], []
    species = {}
    for r in results:
        sc = r["scene"]
        all_spawns.append(f"{sc} {r['spawn'][0]:.2f} {r['spawn'][1]:.2f}\n")
        for x0, y0, x1, y1 in r["waters"]:
            all_waters.append(f"{sc} {x0:.2f} {y0:.2f} {x1:.2f} {y1:.2f}\n")
        for bx, by in sorted(set(r["benches"])):
            all_benches.append(f"{sc} {bx:.2f} {by:.2f}\n")
        for kind, hp, geo, sh, ex, ey, nm in r["enemies"]:
            all_enemies.append(f"{sc} {kind} {hp} {geo} {sh} {ex:.2f} {ey:.2f} {nm}\n")
            base_sp = nm.split("_(")[0]
            if base_sp not in species or hp > species[base_sp]["hp"]:
                species[base_sp] = dict(name=base_sp, kind=kind, hp=hp, geo=geo, shards=sh, room=sc, x=ex, y=ey)
        for pnm, px, py in r["pickups"]:
            all_pickups.append(f"{sc} {pnm} {px:.2f} {py:.2f}\n")

    if enemies_only:
        ep = f"{ROOMS_DIR}/enemies.txt"
        open(ep, "w").writelines(all_enemies)
        hd_rooms = os.path.join(WORK_DIR, "romfs_hd", "rooms")
        if os.path.isdir(hd_rooms):
            shutil.copy2(ep, os.path.join(hd_rooms, "enemies.txt"))
        kc = {}
        for l in all_enemies:
            k = l.split()[1]; kc[k] = kc.get(k, 0) + 1
        print(f"\nDONE (enemies-only)! enemies={len(all_enemies)} | kinds={kc} | species={len(species)}")
        return

    open(f"{ROOMS_DIR}/spawns.txt", "w").writelines(all_spawns)
    open(f"{ROOMS_DIR}/water.txt", "w").writelines(all_waters)
    open(f"{ROOMS_DIR}/benches.txt", "w").writelines(all_benches)
    open(f"{ROOMS_DIR}/enemies.txt", "w").writelines(all_enemies)
    open(f"{ROOMS_DIR}/pickups.txt", "w").writelines(all_pickups)

    small_mobs = [v for v in species.values() if v["kind"] != "boss" and v["hp"] <= 30]
    elites     = [v for v in species.values() if v["kind"] != "boss" and v["hp"] > 30]
    bosses     = [v for v in species.values() if v["kind"] == "boss"]
    cat = dict(
        playable_rooms=len(results),
        rooms=[r["scene"] for r in results],
        total_benches=len(all_benches),
        total_waters=len(all_waters),
        total_enemies=len(all_enemies),
        unique_species=len(species),
        small_mobs=sorted(small_mobs, key=lambda x: x["name"]),
        elites=sorted(elites, key=lambda x: -x["hp"]),
        bosses=sorted(bosses, key=lambda x: -x["hp"]),
    )
    json.dump(cat, open(f"{WORK_DIR}/world_catalog.json", "w"), indent=2)
    print(f"\nDONE! Playable rooms={len(results)} | benches={len(all_benches)} | waters={len(all_waters)} | enemies={len(all_enemies)}")
    print(f"Unique species={len(species)}: small_mobs={len(small_mobs)}, elites={len(elites)}, bosses={len(bosses)}")

if __name__ == "__main__":
    main()
