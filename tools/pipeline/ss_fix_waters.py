#!/usr/bin/env python3
import os, sys
from concurrent.futures import ProcessPoolExecutor
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import ss_unpack_world_all as U

ROOMS = os.path.join(os.environ.get("SS_WORK_DIR", os.path.join(os.getcwd(), "ss3ds_work")), "romfs", "rooms")

def do_one(sc):
    bp = os.path.join(U.SCENES_DIR, f"{sc}.bundle")
    if not os.path.exists(bp): return (sc, [])
    res = U.process_scene(bp)
    return (sc, res["waters"] if res else [])

def main():
    water_rooms = sorted(set(l.split()[0] for l in open(f"{ROOMS}/water.txt") if l.strip()))
    with ProcessPoolExecutor(max_workers=10) as ex:
        out = list(ex.map(do_one, water_rooms))
    lines = []
    for sc, ws in sorted(out):
        for x0, y0, x1, y1 in ws:
            lines.append(f"{sc} {x0:.2f} {y0:.2f} {x1:.2f} {y1:.2f}\n")
            if sc == "tut_02":
                print(f"  tut_02 fixed water: x=[{x0:.2f}..{x1:.2f}] y=[{y0:.2f}..{y1:.2f}]")
    with open(f"{ROOMS}/water.txt", "w") as f:
        f.writelines(lines)
    print(f"Updated water.txt: {len(lines)} scaled water regions across {len(water_rooms)} rooms")

if __name__ == "__main__":
    main()
