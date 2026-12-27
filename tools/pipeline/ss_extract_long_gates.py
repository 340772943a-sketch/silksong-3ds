#!/usr/bin/env python3
"""Extract exact full targetScene / entryPoint mappings for room gates whose
names exceed the 15-byte SSM3 .meta field limit or whose 15-char prefix is
ambiguous against existing playable rooms.

Outputs <work>/romfs/rooms/long_gates.txt and <work>/romfs_hd/rooms/long_gates.txt:
    <src_room> <gate_name> <full_target_room_lower> <full_entry_gate>
"""
import os
import struct
import warnings

import UnityPy

warnings.filterwarnings("ignore")
UnityPy.config.FALLBACK_UNITY_VERSION = "6000.0.61f1"

GAME_DIR = os.environ.get("SS_GAME_DIR", "")
WORK = os.environ.get("SS_WORK_DIR", os.path.join(os.getcwd(), "ss3ds_work"))
SCENES_DIR = os.path.join(
    GAME_DIR, "Hollow Knight Silksong_Data", "StreamingAssets", "aa", "StandaloneWindows64", "scenes_scenes_scenes"
)
SD_ROOMS = os.path.join(WORK, "romfs", "rooms")
HD_ROOMS = os.path.join(WORK, "romfs_hd", "rooms")


def main():
    rooms_ref = HD_ROOMS if os.path.isdir(HD_ROOMS) else SD_ROOMS
    all_rooms = sorted(f[:-5] for f in os.listdir(rooms_ref) if f.endswith(".room"))
    room_set = set(all_rooms)

    lines = []
    seen = set()

    for sid in all_rooms:
        mp = os.path.join(rooms_ref, f"{sid}.meta")
        sp = os.path.join(SCENES_DIR, f"{sid}.bundle")
        if not os.path.isfile(mp) or not os.path.isfile(sp):
            continue
        md = open(mp, "rb").read()
        if md[:4] != b"SSM3":
            continue
        nlk, ng = struct.unpack_from("<HH", md, 4)
        off = 8 + nlk * 16
        meta_gates = []
        for _ in range(ng):
            nm = md[off : off + 16].split(b"\x00", 1)[0].decode("ascii", "ignore")
            tgt = md[off + 16 : off + 32].split(b"\x00", 1)[0].decode("ascii", "ignore")
            ent = md[off + 32 : off + 48].split(b"\x00", 1)[0].decode("ascii", "ignore")
            off += 72
            meta_gates.append((nm, tgt, ent))

        # Only open bundle if any gate looks truncated (len >= 15) or mismatches/self-loops
        needs_scan = False
        for nm, tgt, ent in meta_gates:
            if not tgt or tgt == "[dynamic]":
                continue
            if len(tgt) >= 15 or len(ent) >= 15 or tgt == sid or tgt not in room_set:
                needs_scan = True
                break
        if not needs_scan:
            continue

        env = UnityPy.load(sp)
        go_name = {}
        for o in env.objects:
            if o.type.name == "GameObject":
                try:
                    go_name[o.path_id] = o.read_typetree().get("m_Name", "")
                except Exception:
                    pass

        real_tp = {}
        for o in env.objects:
            if o.type.name == "MonoBehaviour":
                try:
                    d = o.read_typetree()
                    if "targetScene" in d and "entryPoint" in d:
                        gn = go_name.get(d.get("m_GameObject", {}).get("m_PathID", 0), "").strip()
                        ts = str(d.get("targetScene", "")).strip().lower()
                        ep = str(d.get("entryPoint", "")).strip()
                        if gn and ts:
                            real_tp[gn] = (ts, ep)
                except Exception:
                    pass

        for nm, tgt, ent in meta_gates:
            if not tgt or tgt == "[dynamic]":
                continue
            hit = real_tp.get(nm)
            if not hit:
                # Try prefix match on gate name if truncated
                for gn, val in real_tp.items():
                    if len(nm) >= 15 and gn.startswith(nm):
                        hit = val
                        break
            if not hit:
                continue
            full_tgt, full_ent = hit
            if full_tgt not in room_set:
                continue
            if len(full_tgt) > 15 or len(full_ent) > 15 or full_tgt != tgt or full_ent != ent:
                key = (sid, nm)
                if key not in seen:
                    seen.add(key)
                    lines.append(f"{sid} {nm} {full_tgt} {full_ent or '-'}")

    lines.sort()
    content = "\n".join(lines) + ("\n" if lines else "")
    for out_dir in (SD_ROOMS, HD_ROOMS):
        if os.path.isdir(out_dir):
            out_p = os.path.join(out_dir, "long_gates.txt")
            with open(out_p, "w", encoding="utf-8", newline="\n") as fp:
                fp.write(content)
            print(f"Wrote {out_p}: {len(lines)} entries")


if __name__ == "__main__":
    main()
