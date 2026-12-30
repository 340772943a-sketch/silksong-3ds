#!/usr/bin/env python3
"""
Silksong 3DS — Real-Player Playtest & PC-vs-3DS Differential Bug Discovery System
=================================================================================
Simulates real human gameplay via `ss3ds_host` AND cross-checks 3DS RomFS/C source
against the original PC Unity 6000.0.61f1 scene bundles (`scenes_scenes_scenes/*.bundle`)
to uncover real gameplay, physics, collision, sprite, and progression bugs.
"""
import glob
import json
import math
import os
import re
import struct
import subprocess
import sys
import warnings

warnings.filterwarnings("ignore")

ROOT_APP   = "/home/name/workspace/ss3ds-app"
ROOT_REPO  = "/home/name/workspace/silksong-3ds"
HOST_BIN   = os.path.join(ROOT_APP, "host", "ss3ds_host")
MAIN_C     = os.path.join(ROOT_APP, "source", "main.c")
ROMFS_DIR  = "/home/name/workspace/ss3ds-work/romfs_hd"
ROOMS_DIR  = os.path.join(ROMFS_DIR, "rooms")
PC_BUNDLES = "/home/name/sizhige/Hollow Knight Silksong_Data/StreamingAssets/aa/StandaloneWindows64/scenes_scenes_scenes"
OUT_DIR    = "/home/name/.gemini/antigravity/brain/7ec97e78-f296-422c-8911-7daee767ede3/scratch/qa_diff"

os.makedirs(OUT_DIR, exist_ok=True)

BUGS = []  # list of dict(severity, suite, room, title, detail)

def report_bug(severity, suite, room, title, detail):
    BUGS.append({
        "severity": severity,
        "suite": suite,
        "room": room,
        "title": title,
        "detail": detail,
    })
    print(f"  [{severity}] ({suite}) {room}: {title} — {detail}")


# ==================== Helpers: .room solid grid & .spr parser ====================
ROOM_CACHE = {}

def load_room_grid(room_id):
    if room_id in ROOM_CACHE:
        return ROOM_CACHE[room_id]
    rp = os.path.join(ROOMS_DIR, f"{room_id}.room")
    if not os.path.exists(rp):
        ROOM_CACHE[room_id] = None
        return None
    d = open(rp, "rb").read()
    w, h = struct.unpack_from("<HH", d, 6)
    sx, sy = struct.unpack_from("<ff", d, 12)
    sbits = d[152:]
    ROOM_CACHE[room_id] = (w, h, sx, sy, sbits)
    return ROOM_CACHE[room_id]

def room_solid(grid, x, y):
    if not grid:
        return False
    w, h, _, _, sbits = grid
    ix, iy = int(math.floor(x)), int(math.floor(y))
    if ix < 0 or ix >= w or iy < 0 or iy >= h:
        return True
    idx = iy * w + ix
    if (idx >> 3) >= len(sbits):
        return False
    return bool(sbits[idx >> 3] & (1 << (idx & 7)))

def floor_dist(grid, x, y):
    """Returns distance downward from y to highest solid tile below y, or None if void."""
    if not grid:
        return None
    w, h, _, _, _ = grid
    ix = int(math.floor(x))
    iy = int(math.floor(y))
    for dy in range(0, 12):
        ty = iy - 1 - dy
        if ty < 0:
            return None
        if room_solid(grid, ix, ty):
            return y - (ty + 1)
    return None

def parse_hksp_names(spr_path):
    """Return dict(name -> (w, h, ox, oy)) and list of anim names from an HKSP .spr file."""
    if not os.path.exists(spr_path):
        return {}, []
    d = open(spr_path, "rb").read()
    npages, nframes, nanims, nnames = struct.unpack_from("<HHHH", d, 4)
    off = 12
    for _ in range(npages):
        _, _, _, _, _, dsz = struct.unpack_from("<HHBBHI", d, off)
        off += 12 + dsz
    frames = []
    for _ in range(nframes):
        pg, x, y, w, h, ox, oy, _ = struct.unpack_from("<HHHHHhhH", d, off)
        frames.append((w, h, ox, oy))
        off += 16
    anims = []
    total_af = 0
    for _ in range(nanims):
        nm = d[off:off+32].split(b"\0", 1)[0].decode("utf-8", "ignore")
        _, _, _, first, cnt, _ = struct.unpack_from("<fBBHHH", d, off + 32)
        if first + cnt > total_af:
            total_af = first + cnt
        anims.append((nm, cnt))
        off += 44
    off += total_af * 4
    names = {}
    for _ in range(nnames):
        nm = d[off:off+32].split(b"\0", 1)[0].decode("utf-8", "ignore")
        fi, = struct.unpack_from("<H", d, off + 32)
        names[nm] = frames[fi] if fi < len(frames) else (0, 0, 0, 0)
        off += 36
    return names, anims

def enemy_norm_key(raw):
    s = raw.strip()
    m = re.match(r"^(.*?)_\(\d+\)$", s)
    if m:
        s = m.group(1)
    m = re.match(r"^(.*?)_\d+$", s)
    if m:
        s = m.group(1)
    s = re.sub(r"[^a-zA-Z0-9]+", "_", s.lower()).strip("_")
    return s[:31]


# ==================== SUITE 1: Placement & Gate Reachability Audit ====================
def run_suite1_placements():
    print("\n=== [Suite 1] Placement, Solid-Clip & Gate Integrity Audit (All 612 Rooms) ===")
    src = open(MAIN_C, encoding="utf-8", errors="ignore").read()

    # Parse NPCS[], WISH_BOARDS[], TUBES[], SUBS[] directly from main.c!
    def check_table(tname, pattern):
        m = re.search(pattern, src, re.S)
        if not m:
            return
        body = m.group(1)
        for row in re.finditer(r'\{\s*"([^"]+)"\s*,\s*([0-9.\-]+)f?\s*,\s*([0-9.\-]+)f?', body):
            rm, xs, ys = row.group(1), float(row.group(2)), float(row.group(3))
            g = load_room_grid(rm)
            if not g:
                report_bug("P0", "Suite1", rm, f"{tname} points to missing room", f"pos=({xs},{ys})")
                continue
            w, h, _, _, _ = g
            if xs < 0.5 or xs > w - 0.5 or ys < 0.5 or ys > h - 0.5:
                report_bug("P0", "Suite1", rm, f"{tname} out of room bounds", f"pos=({xs},{ys}) room={w}x{h}")
            elif room_solid(g, xs, ys + 0.5):
                report_bug("P1", "Suite1", rm, f"{tname} buried inside solid tile", f"pos=({xs},{ys})")
            else:
                fd = floor_dist(g, xs, ys)
                if fd is not None and fd > 2.5:
                    report_bug("P1", "Suite1", rm, f"{tname} floating above floor", f"pos=({xs},{ys}) gap={fd:.1f}u")
                elif fd is None and rm != "bay_01":
                    report_bug("P1", "Suite1", rm, f"{tname} over void (no floor below)", f"pos=({xs},{ys})")

    check_table("NPCS", r"static const NpcDef NPCS\[\] = \{(.*?)\n\};")
    check_table("WISH_BOARDS", r"static const WishBoardDef WISH_BOARDS\[\] = \{(.*?)\n\};")
    check_table("TUBES", r"static const TravelNode TUBES\[\] = \{(.*?)\n\};")
    check_table("SUBS", r"static const TravelNode SUBS\[\] = \{(.*?)\n\};")

    # Audit long_gates.txt & .meta gate targets across all 612 rooms
    all_rooms = {os.path.basename(p)[:-5] for p in glob.glob(os.path.join(ROOMS_DIR, "*.room"))}
    long_gates = {}
    lgp = os.path.join(ROOMS_DIR, "long_gates.txt")
    if os.path.exists(lgp):
        for l in open(lgp):
            ps = l.split()
            if len(ps) >= 4:
                long_gates[(ps[0], ps[1])] = (ps[2], ps[3])

    broken_targets = 0
    broken_samples = []
    for rm in sorted(all_rooms):
        mp = os.path.join(ROOMS_DIR, f"{rm}.meta")
        if not os.path.exists(mp):
            continue
        md = open(mp, "rb").read()
        if len(md) < 8 or md[:4] != b"SSM3":
            continue
        nlocks, ngates = struct.unpack_from("<HH", md, 4)
        off = 8 + nlocks * 16
        for _ in range(ngates):
            if off + 72 > len(md):
                break
            gname = md[off:off+16].split(b"\0", 1)[0].decode("utf-8", "ignore")
            gtgt  = md[off+16:off+32].split(b"\0", 1)[0].decode("utf-8", "ignore")
            off += 72
            if not gtgt or gtgt == rm or gtgt == "[dynamic]":
                continue
            full_tgt = long_gates.get((rm, gname), (gtgt, ""))[0]
            if full_tgt not in all_rooms:
                # Ignore PC cut-content targets (no .bundle in PC install) and safely-rerouted interiors
                if rm == "bay_island_tavern_interior" and gname in ("left1", "left2"):
                    continue
                if full_tgt in ("bay_island_base", "belltown_room_f", "cog_11_destroye", "bay_armada"):
                    continue
                broken_targets += 1
                if len(broken_samples) < 8:
                    broken_samples.append(f"{rm}:{gname}->{full_tgt}")
    if broken_targets:
        report_bug("P1", "Suite1", "GLOBAL", f"{broken_targets} room gates point to non-existent/truncated rooms",
                   ", ".join(broken_samples))

    # Audit benches.txt & pickups.txt for solid burial / OOB
    for fname in ("benches.txt", "pickups.txt"):
        fp = os.path.join(ROOMS_DIR, fname)
        if not os.path.exists(fp):
            continue
        bad = []
        for l in open(fp):
            ps = l.split()
            if len(ps) < 3:
                continue
            rm = ps[0]
            try:
                x, y = float(ps[1]), float(ps[2])
            except ValueError:
                continue
            g = load_room_grid(rm)
            if not g:
                continue
            w, h, _, _, _ = g
            if x < 0 or x >= w or y < 0 or y >= h:
                bad.append(f"{rm}({x:.1f},{y:.1f})")
        if bad:
            report_bug("P2", "Suite1", "GLOBAL", f"{fname} has {len(bad)} out-of-bounds entries", ", ".join(bad[:6]))


# ==================== SUITE 2: PC Unity Scene vs 3DS Differential Audit ====================
def run_suite2_pc_diff():
    print("\n=== [Suite 2] PC Unity Bundle vs 3DS Extracted Data Differential Audit ===")
    try:
        import UnityPy
        UnityPy.config.FALLBACK_UNITY_VERSION = "6000.0.61f1"
    except Exception as e:
        print(f"  [SKIP] UnityPy unavailable: {e}")
        return

    # Load our extracted 3DS tables
    def load_room_table(fname):
        res = {}
        fp = os.path.join(ROOMS_DIR, fname)
        if not os.path.exists(fp):
            return res
        for l in open(fp):
            ps = l.split()
            if ps:
                res.setdefault(ps[0], []).append(ps[1:])
        return res

    haz_3ds  = load_room_table("hazards.txt")
    plat_3ds = load_room_table("platforms.txt")
    bar_3ds  = load_room_table("barriers.txt")
    enm_3ds  = load_room_table("enemies.txt")

    crit_rooms = [
        "tut_01", "tut_01b", "tut_02", "tut_03", "tut_04",
        "bonetown", "bone_01", "bone_02", "bone_03", "bone_04", "bone_05",
        "mosstown_01", "mosstown_02c", "belltown", "room_forge"
    ]

    for sc in crit_rooms:
        bp = os.path.join(PC_BUNDLES, f"{sc}.bundle")
        if not os.path.exists(bp):
            continue
        env = UnityPy.load(bp)
        tfs = {o.path_id: o for o in env.objects if o.type.name == "Transform"}
        gos = {o.path_id: o for o in env.objects if o.type.name == "GameObject"}
        tf_c = {}
        def gtf(pid):
            if pid not in tf_c:
                o = tfs.get(pid)
                tf_c[pid] = o.read_typetree() if o else None
            return tf_c[pid]
        def wpos_scale(pid):
            x = y = 0.0
            sx = sy = 1.0
            for _ in range(24):
                if not pid: break
                t = gtf(pid)
                if not t: break
                lp = t.get("m_LocalPosition", {})
                ls = t.get("m_LocalScale", {})
                x += lp.get("x", 0.0); y += lp.get("y", 0.0)
                sx *= ls.get("x", 1.0); sy *= ls.get("y", 1.0)
                pid = t.get("m_Father", {}).get("m_PathID", 0)
            return x, y, abs(sx), abs(sy)
        def chain_active(pid):
            cur = pid
            for _ in range(24):
                if not cur: break
                t = gtf(cur)
                if not t: break
                go_pid = t.get("m_GameObject", {}).get("m_PathID", 0)
                go = gos.get(go_pid)
                if go:
                    gtt = go.read_typetree()
                    nm = gtt.get("m_Name", "")
                    if "black thread" in nm.lower():
                        return False
                    if not gtt.get("m_IsActive", 1) and nm != "Normal World":
                        return False
                cur = t.get("m_Father", {}).get("m_PathID", 0)
            return True

        pc_hazards = []
        pc_terrain = []
        g = load_room_grid(sc)
        if not g:
            continue
        w, h, _, _, _ = g
        for o in env.objects:
            if o.type.name not in ("BoxCollider2D", "PolygonCollider2D", "EdgeCollider2D"):
                continue
            tt = o.read_typetree()
            if not tt.get("m_Enabled", 1):
                continue
            go_pid = tt.get("m_GameObject", {}).get("m_PathID", 0)
            go = gos.get(go_pid)
            if not go:
                continue
            gtt = go.read_typetree()
            nm = gtt.get("m_Name", "")
            layer = gtt.get("m_Layer", 0)
            trig = tt.get("m_IsTrigger", False)
            tfp = 0
            for c in gtt.get("m_Component", []):
                cp = c.get("component", {}).get("m_PathID", 0)
                if cp in tfs:
                    tfp = cp
                    break
            if not tfp or not chain_active(tfp):
                continue
            wx, wy, sx, sy = wpos_scale(tfp)
            if wx < 1 or wx > w - 1 or wy < 1 or wy > h - 1:
                continue
            # Layer 17 = Authentic PC Silksong Hazards (Spikes / Acid / Lava / Thorns / Coal)
            if layer == 17:
                low_nm = nm.lower()
                if any(k in low_nm for k in ("enemy kill", "breaker", "damager", "camlock", "detector", "respawn")):
                    continue
                covered = False
                for hz in haz_3ds.get(sc, []):
                    x0, y0, x1, y1 = map(float, hz[:4])
                    if x0 - 4.0 <= wx <= x1 + 4.0 and y0 - 4.0 <= wy <= y1 + 4.0:
                        covered = True
                        break
                if not covered:
                    pc_hazards.append((nm, round(wx, 1), round(wy, 1)))
            # Layer 8 non-trigger BoxCollider2D = Authentic PC Terrain / Platforms (excluding thick walls/pillars/props)
            elif layer == 8 and not trig and o.type.name == "BoxCollider2D":
                low_nm = nm.lower()
                if any(k in low_nm for k in ("roof", "wall", "gate", "door", "blocker", "chest", "pot", "lever", "collider drop", "temp_gate")):
                    continue
                sz = tt.get("m_Size", {})
                sw, sh = sz.get("x", 0.0) * sx, sz.get("y", 0.0) * sy
                if 1.0 <= sw <= 18.0 and 0.3 <= sh <= 3.2:
                    covered = room_solid(g, wx, wy) or room_solid(g, wx, wy - 0.8) or room_solid(g, wx, wy + 0.8)
                    if not covered:
                        # platforms.txt columns: x0 x1 yt
                        covered = any(float(p[0]) - 2.5 <= wx <= float(p[1]) + 2.5 and abs(float(p[2]) - wy) < 3.0 for p in plat_3ds.get(sc, []))
                    if not covered:
                        pc_terrain.append((nm, round(wx, 1), round(wy, 1), round(sw, 1), round(sh, 1)))

        if pc_hazards:
            report_bug("P0", "Suite2-PC-Diff", sc,
                       f"{len(pc_hazards)} real PC Layer-17 Hazard colliders missing from 3DS hazards.txt",
                       ", ".join(f"{n}({x},{y})" for n, x, y in pc_hazards[:6]))
        if pc_terrain:
            report_bug("P1", "Suite2-PC-Diff", sc,
                       f"{len(pc_terrain)} real PC Layer-8 BoxCollider2D platforms missing from 3DS terrain/platforms",
                       ", ".join(f"{n}({x},{y} {sw}x{sh})" for n, x, y, sw, sh in pc_terrain[:6]))


# ==================== SUITE 3: Sprite Integrity Audit (Invisible Enemies!) ====================
def run_suite3_sprites():
    print("\n=== [Suite 3] Enemy & Boss Sprite Coverage Audit (All 612 Rooms) ===")
    ew_names, _ = parse_hksp_names(os.path.join(ROMFS_DIR, "gfx", "enemies_world.spr"))
    print(f"  Loaded enemies_world.spr: {len(ew_names)} named enemy sprites")

    fp = os.path.join(ROOMS_DIR, "enemies.txt")
    missing_species = {}
    tiny_sprites = []
    for l in open(fp):
        ps = l.split()
        if len(ps) < 8:
            continue
        rm, raw = ps[0], ps[7]
        if any(k in raw for k in ("MossBone_Fly", "Mossbone_Fly", "MossBone_Crawler", "Mossbone_Crawler", "Mossbone_Mother", "MossBone_Mother")):
            continue
        key = enemy_norm_key(raw)
        key = {"splinter_queen": "flower_queen_boss", "control": "shellwood_wasp", "enemy": "flower_drifter"}.get(key, key)
        matched = key in ew_names
        if not matched and key:
            for nm in ew_names:
                if len(nm) >= 4 and key.startswith(nm) and (len(key) == len(nm) or key[len(nm)] == "_"):
                    matched = True
                    break
        if not matched:
            missing_species.setdefault(raw, []).append(rm)
    if missing_species:
        top = sorted(missing_species.items(), key=lambda kv: -len(kv[1]))[:10]
        report_bug("P1", "Suite3-Sprites", "GLOBAL",
                   f"{len(missing_species)} enemy species missing from enemies_world.spr (fallback to mossgrub/fly!)",
                   ", ".join(f"{k}({len(v)}x in {v[0]})" for k, v in top))
    for nm, (w, h, ox, oy) in ew_names.items():
        if w < 6 or h < 6:
            tiny_sprites.append(f"{nm}({w}x{h})")
    if tiny_sprites:
        report_bug("P1", "Suite3-Sprites", "GLOBAL",
                   f"{len(tiny_sprites)} near-invisible/tiny sprites (<6px) in enemies_world.spr",
                   ", ".join(tiny_sprites[:10]))

    # Suite 3b: Audit ALL NPC sprites in ss_npcs.spr & ensure distinct characters NEVER share stand-in sprites!
    npc_names, _ = parse_hksp_names(os.path.join(ROMFS_DIR, "gfx", "ss_npcs.spr"))
    print(f"  Loaded ss_npcs.spr: {len(npc_names)} named NPC frames")
    src = open(MAIN_C, encoding="utf-8", errors="ignore").read()
    m_npcs = re.search(r"static const NpcDef NPCS\[\]\s*=\s*\{(.*?)\};", src, re.S)
    if m_npcs:
        by_sid = {}
        for ln in m_npcs.group(1).splitlines():
            mm = re.search(r'\{\s*"([^"]+)"\s*,\s*([-0-9.]+)f?\s*,\s*([-0-9.]+)f?\s*,\s*"([^"]+)"\s*,\s*"([^"]+)"[^}]*,\s*(\d+)\s*,\s*\w+\s*,\s*\w+\s*\}', ln)
            if not mm:
                continue
            rm, _, _, nzh, nen, sid = mm.group(1), mm.group(2), mm.group(3), mm.group(4), mm.group(5), int(mm.group(6))
            if f"npc_{sid}_i0" not in npc_names or f"npc_{sid}_t0" not in npc_names:
                report_bug("P0", "Suite3-Sprites", rm, f"NPC '{nen}' spriteId={sid} missing from ss_npcs.spr!", f"npc_{sid}_i0/t0")
            base_char = nen.split("(")[0].strip()
            by_sid.setdefault(sid, set()).add(base_char)
        for sid, chars in sorted(by_sid.items()):
            if len(chars) > 1:
                report_bug("P0", "Suite3-Sprites", "NPCS", f"Distinct NPCs share stand-in spriteId={sid}!", ", ".join(sorted(chars)))
        npc_py = open("/home/name/workspace/silksong-3ds/tools/pipeline/ss_build_npc_sprites.py", encoding="utf-8").read()
        if "Churchkeeper Cln" not in npc_py:
            report_bug("P0", "Suite3-Sprites", "bonetown", "Chapel Maid (Churchkeeper Cln) missing from ss_build_npc_sprites.py!", "")


# ==================== SUITE 4: Simulated Real-Player Playthroughs ====================
def run_host(label, room_start, script="", env_extra=None, shot_frames=None):
    env = os.environ.copy()
    env["SS_ROMFS"] = ROMFS_DIR
    env["SS_SDMC"] = OUT_DIR
    env["SS_OUT"] = OUT_DIR
    env["SS_SHOT_PREFIX"] = label
    env["SS_SHOT_TOP_ONLY"] = "1"
    env["SS_START"] = room_start
    env["SS_DUMP_METRICS"] = "1"
    if script:
        env["SS_SCRIPT"] = script
    if shot_frames:
        env["SS_SHOTS"] = ",".join(str(f) for f in shot_frames)
    if env_extra:
        env.update(env_extra)
    p = subprocess.run([HOST_BIN], env=env, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, timeout=20)
    metrics = None
    for line in p.stdout.splitlines():
        if line.startswith("{") and '"room":' in line:
            try:
                metrics = json.loads(line)
            except Exception:
                pass
    return p.returncode, metrics, p.stderr


def run_suite4_playtests():
    print("\n=== [Suite 4] Simulated Real-Player Playthroughs (ss3ds_host) ===")

    # Test 1: tut_01 real player auto-chase combat right beside Bone_Thumper (101.1, 17.4)
    rc, m, _ = run_host("pt_tut01_combat", "tut_01 92.0 17.5",
                        script="180:NONE",
                        env_extra={"SS_AUTO_CHASE": "1", "SS_GODMODE": "1"}, shot_frames=[45, 90])
    if rc != 0 or not m:
        report_bug("P0", "Suite4-Play", "tut_01", "Host crash or missing metrics in tut_01 combat", f"rc={rc}")
    else:
        print(f"  [tut_01 combat] kills={m['enemiesKilled']} hits={m['hitsLanded']} slashes={m['slashes']} stuck={m['enemiesStuckSolid']}")
        if m["enemiesStuckSolid"] > 0:
            report_bug("P1", "Suite4-Play", "tut_01", f"{m['enemiesStuckSolid']} enemies stuck in solid tiles", str(m))
        if m["hitsLanded"] == 0:
            report_bug("P1", "Suite4-Play", "tut_01", "Auto-chase player landed 0 hits in tut_01", str(m))

    # Test 2: tut_01b Spike Hazard damage check!
    rc, m, _ = run_host("pt_tut01b_spikes", "tut_01b 126.0 36.8",
                        script="40:NONE;30:RIGHT", shot_frames=[20])
    if m:
        print(f"  [tut_01b spikes] hp={m['hp']}/{m['maxHp']} y={m['y']:.2f} minY={m['minY']:.2f}")
        if m["hp"] >= m["maxHp"]:
            report_bug("P0", "Suite4-Play", "tut_01b", "Spikes at (126,36.8) dealt 0 damage to Hornet!",
                       f"hp={m['hp']}/{m['maxHp']} y={m['y']:.2f}")

    # Test 2b: bone_02 Lava Box hazard damage check (open lava pit at x=85, y<=2.74)!
    rc, m, _ = run_host("pt_bone02_lava", "bone_02 85.0 4.0",
                        script="35:NONE", shot_frames=[15])
    if m:
        print(f"  [bone_02 lava] hp={m['hp']}/{m['maxHp']} y={m['y']:.2f}")
        if m["hp"] >= m["maxHp"]:
            report_bug("P0", "Suite4-Play", "bone_02", "Lava Box in bone_02 dealt 0 damage!",
                       f"hp={m['hp']}/{m['maxHp']} y={m['y']:.2f}")

    # Test 3: tut_01b Down-slash Pogo & Up-slash check!
    rc, m, _ = run_host("pt_tut01b_pogo", "tut_01b 60.0 15.0",
                        script="12:B;6:DOWN+Y;15:NONE;10:UP+Y", shot_frames=[18])
    if m:
        print(f"  [tut_01b pogo/up-slash] jumps={m['jumps']} slashes={m['slashes']}")
        if m["slashes"] < 2:
            report_bug("P1", "Suite4-Play", "tut_01b", "Down-slash or Up-slash failed to trigger", str(m))

    # Test 4: tut_03 Moss Mother boss fight (must move, attack, stay in arena, take hits!)
    rc, m, _ = run_host("pt_tut03_boss", "tut_03 55.0 14.0",
                        script="240:NONE",
                        env_extra={"SS_AUTO_CHASE": "1", "SS_TARGET_BOSS": "1", "SS_GODMODE": "1", "SS_NAIL_DMG": "12"},
                        shot_frames=[90, 160])
    if m:
        print(f"  [tut_03 Moss Mother] bossMoved={m['bossesMoved']}/{m['bossesTotal']} roars={m['bossRoars']} hits={m['hitsLanded']} dmg={m['totalDmgDealt']} def={m['bossDefeated']}")
        if m["bossesTotal"] == 0:
            report_bug("P0", "Suite4-Play", "tut_03", "Moss Mother failed to spawn!", str(m))
        elif m["bossesMoved"] == 0:
            report_bug("P0", "Suite4-Play", "tut_03", "Moss Mother stayed frozen / did not move!", str(m))
        if m["hitsLanded"] == 0:
            report_bug("P1", "Suite4-Play", "tut_03", "Could not land hits on Moss Mother", str(m))

    # Test 5: bonetown Bench Sit & Save (real bench at 238.78, 6.87)
    rc, m, _ = run_host("pt_bonetown_bench", "bonetown 238.8 7.0",
                        script="10:NONE;6:UP;20:NONE;15:RIGHT", shot_frames=[22])
    if m:
        print(f"  [bonetown bench] rested={m['benchesRested']} benchRoom={m['benchRoom']}")
        if m["benchesRested"] < 1:
            report_bug("P1", "Suite4-Play", "bonetown", "Pressing UP at bonetown bench (238.8,7.0) did not sit/save", str(m))

    # Test 6: bonetown -> bone_01 gate transition (right edge of bonetown)
    rc, m, _ = run_host("pt_gate_bonetown", "bonetown 310.0 6.0",
                        script="70:RIGHT", shot_frames=[50])
    if m:
        print(f"  [bonetown->bone_01 gate] endRoom={m['room']} trans={m['gateTransitions']} last={m['lastTrans']}")
        if m["gateTransitions"] == 0:
            report_bug("P1", "Suite4-Play", "bonetown", "Walking right from bonetown(310,6) did not trigger bone_01 transition", str(m))

    # Test 7: bonetown collapse -> Chapel Maid full 4-stage dialogue -> AFTER dialogue closes, Chapel Maid MUST STILL BE VISIBLE!
    a_taps = ";".join(["4:A;4:NONE"] * 26)
    rc, m, _ = run_host("pt_bonetown_chapel_maid", "bonetown 55.0 6.0",
                        script=f"260:RIGHT;120:NONE;{a_taps};20:NONE", shot_frames=[385, 595])
    if m:
        print(f"  [bonetown Chapel Maid] x={m['x']:.1f} dlgs={m['dialoguesOpened']} dlgOpen={m['dlgOpen']} visNpcs={m['visibleNpcs']} nearNpcVis={m['nearNpcVisible']}")
        if m["dialoguesOpened"] < 1:
            report_bug("P0", "Suite4-Play", "bonetown", "Chapel Maid wakeup dialogue did not trigger after bonetown collapse!", str(m))
        if m["dlgOpen"] != 0:
            report_bug("P1", "Suite4-Play", "bonetown", "Chapel Maid dialogue stayed stuck open after 22 A-taps", str(m))
        if m["nearNpcVisible"] < 1:
            report_bug("P0", "Suite4-Play", "bonetown", "Chapel Maid VANISHED right after dialogue finished!", str(m))

    # Test 7b: bone_04 Shakra dialogue -> AFTER dialogue closes, Shakra MUST NOT VANISH mid-room!
    rc, m, _ = run_host("pt_bone04_shakra", "bone_04 56.5 12.0",
                        script="10:NONE;4:UP;6:NONE;" + ";".join(["4:A;4:NONE"] * 12) + ";15:NONE", shot_frames=[20, 125])
    if m:
        print(f"  [bone_04 Shakra] dlgs={m['dialoguesOpened']} dlgOpen={m['dlgOpen']} visNpcs={m['visibleNpcs']} nearNpcVis={m['nearNpcVisible']}")
        if m["dialoguesOpened"] < 1:
            report_bug("P0", "Suite4-Play", "bone_04", "Pressing UP beside Shakra did not open dialogue!", str(m))
        if m["nearNpcVisible"] < 1:
            report_bug("P0", "Suite4-Play", "bone_04", "Shakra VANISHED immediately after talking to her in bone_04!", str(m))

    # Test 8: Belltown door5 -> belltown_room_spare (skip bellhart_intro cutscene after 1.0s=60f with B, then press UP at door5!)
    rc, m, _ = run_host("pt_belltown_door5", "belltown 60.8 39.5",
                        script="68:NONE;4:B;15:NONE;6:UP;25:NONE", shot_frames=[105])
    if m:
        print(f"  [belltown->Bellhome] endRoom={m['room']} trans={m['gateTransitions']}")
        if m["room"] != "belltown_room_spare":
            report_bug("P1", "Suite4-Play", "belltown", "Pressing UP at Hornet Bellhome door (60.8,39.5) did not enter belltown_room_spare",
                       f"endRoom={m['room']} x={m['x']:.1f} y={m['y']:.1f}")

    # Test 8b: Diving Bell descent room_diving_bell -> abyss_01
    rc, m, _ = run_host("pt_diving_bell", "room_diving_bell 26.0 4.0",
                        script="10:NONE;6:UP;20:NONE", shot_frames=[28])
    if m:
        print(f"  [Diving Bell -> abyss_01] endRoom={m['room']}")
        if m["room"] != "abyss_01":
            report_bug("P1", "Suite4-Play", "room_diving_bell", "Pressing UP at Diving Bell (26.0,4.0) did not descend to abyss_01",
                       f"endRoom={m['room']} x={m['x']:.1f} y={m['y']:.1f}")

    # Test 9: Check enemies stuck inside solid walls across 12 major Act 1 rooms!
    stuck_rooms = []
    for rm in ["tut_01", "tut_01b", "tut_02", "tut_03", "bonetown", "bone_01", "bone_02", "bone_03", "bone_04", "bone_05", "mosstown_01", "dock_01"]:
        rc, m, _ = run_host(f"pt_stuck_{rm}", rm, script="60:NONE")
        if m and m["enemiesStuckSolid"] > 0:
            stuck_rooms.append(f"{rm}({m['enemiesStuckSolid']}/{m['enemiesAlive']})")
    if stuck_rooms:
        report_bug("P1", "Suite4-Play", "ACT1",
                   f"Enemies stuck inside solid tiles in {len(stuck_rooms)} Act 1 rooms",
                   ", ".join(stuck_rooms))


# ==================== SUITE 5: Visual Blank/Black Frame Audit ====================
def run_suite5_visual():
    print("\n=== [Suite 5] Automated Visual Frame Inspection ===")
    try:
        from PIL import Image
    except ImportError:
        print("  [SKIP] Pillow unavailable")
        return
    for png in sorted(glob.glob(os.path.join(OUT_DIR, "pt_*.png"))):
        im = Image.open(png).convert("RGB")
        px = list(im.getdata())
        nonblack = sum(1 for r, g, b in px if (r + g + b) > 18)
        pct = 100.0 * nonblack / len(px)
        bn = os.path.basename(png)
        if pct < 4.0:
            report_bug("P1", "Suite5-Visual", bn, f"Near-black gameplay frame ({pct:.1f}% lit pixels)", png)
        else:
            print(f"  [OK] {bn}: {pct:.1f}% lit pixels")


def main():
    print("==========================================================================")
    print("  Silksong 3DS — Automated Real-Player & PC-vs-3DS Bug Discovery Engine")
    print("==========================================================================")
    run_suite1_placements()
    run_suite2_pc_diff()
    run_suite3_sprites()
    run_suite4_playtests()
    run_suite5_visual()

    print("\n==========================================================================")
    print(f"  TOTAL BUGS DISCOVERED: {len(BUGS)} "
          f"(P0={sum(1 for b in BUGS if b['severity']=='P0')}, "
          f"P1={sum(1 for b in BUGS if b['severity']=='P1')}, "
          f"P2={sum(1 for b in BUGS if b['severity']=='P2')})")
    print("==========================================================================")

    # Write Markdown + JSON report
    jpath = os.path.join(OUT_DIR, "qa_report.json")
    mpath = os.path.join(OUT_DIR, "qa_report.md")
    with open(jpath, "w", encoding="utf-8") as f:
        json.dump(BUGS, f, indent=2, ensure_ascii=False)
    with open(mpath, "w", encoding="utf-8") as f:
        f.write("# Silksong 3DS — PC vs 3DS Differential Playtest Bug Report\n\n")
        f.write(f"Total discovered: **{len(BUGS)}**\n\n")
        for b in BUGS:
            f.write(f"- **[{b['severity']}]** `{b['suite']}` `{b['room']}` — **{b['title']}**: {b['detail']}\n")
    print(f"Reports saved to:\n  {mpath}\n  {jpath}")

if __name__ == "__main__":
    main()
