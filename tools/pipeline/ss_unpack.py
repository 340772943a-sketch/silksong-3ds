#!/usr/bin/env python3
"""Stage 1 unpacker for Hollow Knight: Silksong using UnityPy (no slow full AssetRipper dump needed).

Builds:
  - <work>/cab_index.json        CAB-* -> relative bundle path inside StandaloneWindows64/
  - <work>/scenes_index.json     all 662 scenes grouped by area (highlighting bay_* DLC)
  - <work>/text/en/*.txt         decrypted EN localization sheets
  - <work>/text/zh/*.txt         decrypted ZH Simplified Chinese localization sheets
  - <work>/tut_01_deps.json      resolved dependency bundles for tut_01.bundle
"""
import base64
import html
import json
import os
import re
import sys
import time
import warnings
from collections import defaultdict

import UnityPy
from cryptography.hazmat.primitives.ciphers import Cipher, algorithms, modes

warnings.filterwarnings('ignore')

SS_DATA = os.path.join(os.environ.get("SS_GAME_DIR", ""), "Hollow Knight Silksong_Data")
AA_DIR = os.path.join(SS_DATA, 'StreamingAssets/aa/StandaloneWindows64')
SCENES_DIR = os.path.join(AA_DIR, 'scenes_scenes_scenes')
WORK = os.environ.get("SS_WORK_DIR", os.path.join(os.getcwd(), "ss3ds_work"))
KEY = b'UKu52ePUBwetZ9wNX88o54dnfKRu0T1l'


def detect_unity_version():
    gg = open(os.path.join(SS_DATA, 'globalgamemanagers'), 'rb').read(128)
    m = re.search(rb'([0-9]{4}\.[0-9]+\.[0-9]+[a-z0-9]+|6000\.[0-9]+\.[0-9]+[a-z0-9]+)', gg)
    ver = m.group(1).decode() if m else '6000.0.61f1'
    UnityPy.config.FALLBACK_UNITY_VERSION = ver
    return ver


def decrypt_sheet(raw: bytes) -> str:
    try:
        dec = Cipher(algorithms.AES(KEY), modes.ECB()).decryptor()
        d = dec.update(base64.b64decode(raw)) + dec.finalize()
        return d[:-d[-1]].decode('utf-8')
    except Exception:
        return raw.decode('utf-8', 'replace')


def clean_utf8(t: str) -> str:
    t = html.unescape(t)
    t = t.replace('<page>', '\f').replace('<br>', '\n').replace('<hpage>', '\f')
    t = re.sub(r'</?(?:i|b|size[^>]*|color[^>]*|font[^>]*|line-height[^>]*|voffset[^>]*|cspace[^>]*|align[^>]*)>', '', t)
    t = t.replace('\r', '').replace('\t', ' ').replace('\u00a0', ' ').replace('\u202f', ' ').replace('\u200b', '')
    return t.strip()


def extract_localization():
    print('[1/3] Extracting EN, ZH & ES localization from resources.assets ...')
    en_dir = os.path.join(WORK, 'text', 'en')
    zh_dir = os.path.join(WORK, 'text', 'zh')
    es_dir = os.path.join(WORK, 'text', 'es')
    os.makedirs(en_dir, exist_ok=True)
    os.makedirs(zh_dir, exist_ok=True)
    os.makedirs(es_dir, exist_ok=True)

    env = UnityPy.load(os.path.join(SS_DATA, 'resources.assets'))
    counts = {'EN': 0, 'ZH': 0, 'ES': 0, 'EN_entries': 0, 'ZH_entries': 0, 'ES_entries': 0}
    for o in env.objects:
        if o.type.name != 'TextAsset':
            continue
        ta = o.read()
        name = ta.m_Name
        if name.startswith('EN_'):
            lang, sheet, out_dir = 'EN', name[3:], en_dir
        elif name.startswith('ZH_') and not name.startswith('ZH_TW_'):
            lang, sheet, out_dir = 'ZH', name[3:], zh_dir
        elif name.startswith('ES_'):
            lang, sheet, out_dir = 'ES', name[3:], es_dir
        else:
            continue
        raw = bytes(ta.m_Script) if isinstance(ta.m_Script, (bytes, bytearray)) else ta.m_Script.encode('utf-8', 'surrogateescape')
        xml = decrypt_sheet(raw)
        lines = []
        for k, v in re.findall(r'<entry name="([^"]+)">(.*?)</entry>', xml, re.S):
            cv = clean_utf8(v).replace('\\', '/').replace('\n', '\\n').replace('\f', '\\f')
            lines.append(f'{k}\t{cv}')
        out_path = os.path.join(out_dir, f'{sheet}.txt')
        with open(out_path, 'w', encoding='utf-8', newline='\n') as f:
            f.write('\n'.join(lines) + '\n')
        counts[lang] += 1
        counts[f'{lang}_entries'] += len(lines)
    print(f"  EN: {counts['EN']} sheets ({counts['EN_entries']} entries)")
    print(f"  ZH: {counts['ZH']} sheets ({counts['ZH_entries']} entries)")
    print(f"  ES: {counts['ES']} sheets ({counts['ES_entries']} entries)")


def index_scenes():
    print('[2/3] Indexing scenes ...')
    groups = defaultdict(list)
    for fn in sorted(os.listdir(SCENES_DIR)):
        if not fn.endswith('.bundle'):
            continue
        sid = fn[:-7]
        prefix = sid.split('_')[0]
        groups[prefix].append(sid)
    out = {
        'total': sum(len(v) for v in groups.values()),
        'dlc_bay_count': len(groups.get('bay', [])),
        'groups': {k: v for k, v in sorted(groups.items())},
    }
    with open(os.path.join(WORK, 'scenes_index.json'), 'w', encoding='utf-8') as f:
        json.dump(out, f, indent=2, ensure_ascii=False)
    print(f"  Total scenes: {out['total']} across {len(groups)} prefixes (bay_* DLC: {out['dlc_bay_count']})")


def build_cab_index():
    cab_path = os.path.join(WORK, 'cab_index.json')
    if os.path.exists(cab_path):
        print('[3/3] Using cached cab_index.json')
        with open(cab_path, 'r', encoding='utf-8') as f:
            return json.load(f)

    print('[3/3] Scanning bundle headers for CAB -> bundle index ...')
    t0 = time.time()
    cab_map = {}
    scanned = 0
    for root, _, files in os.walk(AA_DIR):
        for fn in files:
            if not fn.endswith('.bundle'):
                continue
            # Skip individual scenes when scanning shared asset CABs? Keep only non-scene bundles
            full = os.path.join(root, fn)
            rel = os.path.relpath(full, AA_DIR)
            if rel.startswith('scenes_scenes_scenes' + os.sep):
                continue
            scanned += 1
            try:
                env = UnityPy.load(full)
                for f in env.files.values():
                    if hasattr(f, 'files'):
                        for sn in f.files.keys():
                            if sn.startswith('CAB-'):
                                cab_map[sn] = rel
            except Exception as e:
                print(f'  warn: {rel}: {e}')
    with open(cab_path, 'w', encoding='utf-8') as f:
        json.dump(cab_map, f, indent=1, sort_keys=True)
    print(f'  Scanned {scanned} asset bundles, mapped {len(cab_map)} CABs in {time.time() - t0:.1f}s')
    return cab_map


def resolve_scene_deps(scene_name, cab_map):
    path = os.path.join(SCENES_DIR, f'{scene_name}.bundle')
    env = UnityPy.load(path)
    cabs = set()
    for f in env.files.values():
        if hasattr(f, 'files'):
            for sf in f.files.values():
                if hasattr(sf, 'externals'):
                    for ext in sf.externals:
                        m = re.search(r'(CAB-[0-9a-f]{32})', ext.path)
                        if m:
                            cabs.add(m.group(1))
    resolved = sorted({cab_map[c] for c in cabs if c in cab_map})
    missing = sorted(c for c in cabs if c not in cab_map)
    out = {'scene': scene_name, 'cabs': len(cabs), 'resolved': resolved, 'missing': missing}
    out_path = os.path.join(WORK, f'{scene_name}_deps.json')
    with open(out_path, 'w', encoding='utf-8') as f:
        json.dump(out, f, indent=2)
    print(f'  {scene_name}: {len(resolved)} resolved bundles, {len(missing)} missing CABs')
    for b in resolved[:25]:
        print('    -', b)
    if len(resolved) > 25:
        print(f'    ... (+{len(resolved) - 25} more)')


def main():
    os.makedirs(WORK, exist_ok=True)
    ver = detect_unity_version()
    print(f'Silksong Unity version: {ver}')
    extract_localization()
    index_scenes()
    cab_map = build_cab_index()
    resolve_scene_deps('tut_01', cab_map)


if __name__ == '__main__':
    main()
