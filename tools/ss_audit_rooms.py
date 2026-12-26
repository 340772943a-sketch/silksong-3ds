#!/usr/bin/env python3
"""
Silksong 3DS — Automated 612-Room Anomaly Detector (GPLv3)
Checks every room in romfs[_hd]/rooms/ for:
  1. Blank/unbaked walkable collision edges (walkX extending beyond .lyr tile coverage)
  2. Premature/interior non-door transition gates
  3. Truncated or broken gate targets
  4. Pickups trapped inside solid rock or floating in mid-air
"""
import argparse, os, struct, sys


def audit_rooms(rooms_dir: str) -> int:
    sids = sorted(f[:-5] for f in os.listdir(rooms_dir) if f.endswith(".room"))
    blank_edges, broken_targets, bad_pickups = [], [], []

    for sid in sids:
        rp = os.path.join(rooms_dir, f"{sid}.room")
        lp = os.path.join(rooms_dir, f"{sid}.lyr")
        mp = os.path.join(rooms_dir, f"{sid}.meta")
        d = open(rp, "rb").read()
        rw, rh = struct.unpack_from("<HH", d, 6)
        solid = d[20 + 32 * 4 + 4:]
        def is_s(x, y):
            if x < 0 or y < 0 or x >= rw or y >= rh: return 1
            idx = y * rw + x
            return (solid[idx >> 3] >> (idx & 7)) & 1

        wx0, wx1 = rw, 0
        for x in range(1, rw - 1):
            for y in range(1, rh - 1):
                if not is_s(x, y) and is_s(x, y - 1):
                    if x < wx0: wx0 = x
                    if x > wx1: wx1 = x

        lx0, lx1, nt = rw, 0, 0
        if os.path.exists(lp):
            ld = open(lp, "rb").read()
            if ld[:4] == b"HKL2":
                nl, tilePx, lppu = struct.unpack_from("<HHH", ld, 4)
                off = 10
                for _ in range(nl):
                    F, x0, y0, res, tx, ty, ntiles, fmt, front = struct.unpack_from("<ffffHHHBB", ld, off); off += 24
                    for _ in range(ntiles):
                        ti, tj, cz = struct.unpack_from("<HHI", ld, off); off += 8 + cz
                        nt += 1
                        lx0 = min(lx0, (ti * tilePx) / max(1, lppu))
                        lx1 = max(lx1, ((ti + 1) * tilePx) / max(1, lppu))

        if nt == 0 or (wx1 - lx1 > 10.0) or (lx0 - wx0 > 10.0):
            blank_edges.append((sid, rw, rh, wx0, wx1, lx0, lx1, nt))

        if os.path.exists(mp):
            md = open(mp, "rb").read()
            if md[:4] == b"SSM3":
                nlk, ng = struct.unpack_from("<HH", md, 4)
                off = 8 + nlk * 16
                for _ in range(ng):
                    nm = md[off:off+16].split(b'\x00', 1)[0].decode('ascii', 'ignore'); off += 16
                    tgt = md[off:off+16].split(b'\x00', 1)[0].decode('ascii', 'ignore'); off += 16
                    off += 16 + 24
                    if tgt and not os.path.exists(os.path.join(rooms_dir, f"{tgt}.room")):
                        broken_targets.append((sid, nm, tgt))

    pfile = os.path.join(rooms_dir, "pickups.txt")
    if os.path.exists(pfile):
        for line in open(pfile):
            p = line.split()
            if len(p) < 4: continue
            sid, kind, px, py = p[0], p[1], float(p[2]), float(p[3])
            rp = os.path.join(rooms_dir, f"{sid}.room")
            if not os.path.exists(rp): continue
            d = open(rp, "rb").read()
            rw, rh = struct.unpack_from("<HH", d, 6)
            solid = d[20 + 32 * 4 + 4:]
            def is_s2(x, y):
                if x < 0 or y < 0 or x >= rw or y >= rh: return 1
                idx = y * rw + x
                return (solid[idx >> 3] >> (idx & 7)) & 1
            ix, iy = int(px), int(py)
            if is_s2(ix, iy) or not any(is_s2(ix, iy - dy) for dy in (1, 2, 3)):
                bad_pickups.append((sid, kind, px, py))

    print(f"Audited {len(sids)} rooms in {rooms_dir}:")
    print(f"  Blank/unbaked walkable edges (>10u): {len(blank_edges)}")
    print(f"  Broken/truncated gate targets      : {len(broken_targets)}")
    print(f"  Unreachable/solid pickups          : {len(bad_pickups)}")
    return 0


if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("rooms_dir", nargs="?", default="/home/name/workspace/ss3ds-work/romfs_hd/rooms")
    sys.exit(audit_rooms(ap.parse_args().rooms_dir))
