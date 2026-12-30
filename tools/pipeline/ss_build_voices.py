#!/usr/bin/env python3
"""Extract multi-variation authentic Hollow Knight: Silksong NPC voice clips,
Hornet voice clips, bug cries, and pickup chime as 22050 Hz mono s16le PCM into:
  - <work>/romfs/audio/*.pcm
  - <work>/romfs_hd/audio/*.pcm
Uses SS_GAME_DIR and SS_WORK_DIR environment variables.
"""
import os
import shutil
import subprocess
import tempfile
import warnings

import UnityPy

warnings.filterwarnings("ignore")
UnityPy.config.FALLBACK_UNITY_VERSION = "6000.0.61f1"

GAME_DIR = os.environ.get("SS_GAME_DIR", "")
WORK = os.environ.get("SS_WORK_DIR", os.path.join(os.getcwd(), "ss3ds_work"))
AA_DIR = os.path.join(GAME_DIR, "Hollow Knight Silksong_Data", "StreamingAssets", "aa", "StandaloneWindows64")

CLIPS = [
    # Core NPCs (3 variations each, <=0.95s)
    ("v_pebb_0.pcm",   "sfxstatic_assets_areamoss.bundle",             "Fixer_talk_01",            0.95),
    ("v_pebb_1.pcm",   "sfxstatic_assets_areamoss.bundle",             "Fixer_talk_02",            0.95),
    ("v_pebb_2.pcm",   "sfxstatic_assets_areamoss.bundle",             "Fixer_talk_03",            0.95),
    ("v_cm_0.pcm",     "sfxstatic_assets_areamossareatutorial.bundle", "CM_talk_01",               0.95),
    ("v_cm_1.pcm",     "sfxstatic_assets_areamossareatutorial.bundle", "CM_talk_02",               0.95),
    ("v_cm_2.pcm",     "sfxstatic_assets_areamossareatutorial.bundle", "CM_talk_03",               0.95),
    ("v_shakra_0.pcm", "sfxstatic_assets_mapper.bundle",               "Shakra_talk_01",           0.95),
    ("v_shakra_1.pcm", "sfxstatic_assets_mapper.bundle",               "Shakra_talk_02",           0.95),
    ("v_shakra_2.pcm", "sfxstatic_assets_mapper.bundle",               "Shakra_talk_03",           0.95),
    ("v_pilg_0.pcm",   "sfxstatic_assets_pilgrimslower.bundle",        "P_NPC_female_old_talk_01", 0.95),
    ("v_pilg_1.pcm",   "sfxstatic_assets_pilgrimslower.bundle",        "P_NPC_female_old_talk_02", 0.95),
    ("v_pilg_2.pcm",   "sfxstatic_assets_pilgrimslower.bundle",        "P_NPC_female_old_talk_03", 0.95),
    ("v_druid_0.pcm",  "sfxstatic_assets_areamoss.bundle",             "MD_talk_01",               0.95),
    ("v_druid_1.pcm",  "sfxstatic_assets_areamoss.bundle",             "MD_talk_02",               0.95),
    ("v_druid_2.pcm",  "sfxstatic_assets_areamoss.bundle",             "MD_talk_03",               0.95),
    ("v_bell_0.pcm",   "sfxstatic_assets_areabell.bundle",             "Courier_talk_01",          0.95),
    ("v_bell_1.pcm",   "sfxstatic_assets_areabell.bundle",             "Courier_talk_02",          0.95),
    ("v_bell_2.pcm",   "sfxstatic_assets_areabell.bundle",             "Courier_talk_03",          0.95),
    ("v_herm_0.pcm",   "sfxstatic_assets_areabell.bundle",             "BH_talk_01",               0.95),
    ("v_herm_1.pcm",   "sfxstatic_assets_areabell.bundle",             "BH_talk_02",               0.95),
    ("v_herm_2.pcm",   "sfxstatic_assets_areabell.bundle",             "BH_talk_03",               0.95),
    ("v_forge_0.pcm",  "sfxstatic_assets_areadocks.bundle",            "Forge_D_talk_01",          0.95),
    ("v_forge_1.pcm",  "sfxstatic_assets_areadocks.bundle",            "Forge_D_talk_02",          0.95),
    ("v_forge_2.pcm",  "sfxstatic_assets_areadocks.bundle",            "Forge_D_talk_03",          0.95),
    # 13 Extended Unique NPC Voice Families
    ("v_sherma_0.pcm", "sfxstatic_assets_sherma.bundle",               "Sherma-Sing-New",          0.95),
    ("v_sherma_1.pcm", "sfxstatic_assets_sherma.bundle",               "Sherma-Speak-Sad-001",     0.95),
    ("v_sherma_2.pcm", "sfxstatic_assets_sherma.bundle",               "Sherma-Swim-Giggle",       0.95),
    ("v_plin_0.pcm",   "sfxstatic_assets_areamoss.bundle",             "Plinney_talk1",            0.95),
    ("v_plin_1.pcm",   "sfxstatic_assets_areamoss.bundle",             "Plinney_talk2",            0.95),
    ("v_plin_2.pcm",   "sfxstatic_assets_areamoss.bundle",             "Plinney_laugh",            0.95),
    ("v_pavo_0.pcm",   "sfxstatic_assets_pavo.bundle",                 "Pavo_idle_hum_loop_03",    0.95),
    ("v_pavo_1.pcm",   "sfxstatic_assets_pavo.bundle",                 "Pavo_idle_hum_loop_04",    0.95),
    ("v_vault_0.pcm",  "sfxstatic_assets_arealibrary.bundle",          "vaultcentipede_talk_01",   0.95),
    ("v_vault_1.pcm",  "sfxstatic_assets_arealibrary.bundle",          "vaultcentipede_talk_02",   0.95),
    ("v_vault_2.pcm",  "sfxstatic_assets_arealibrary.bundle",          "vaultcentipede_talk_03",   0.95),
    ("v_bay_0.pcm",    "sfxstaticpatch_assets_areabay.bundle",         "bay_greeter_hail1",        0.95),
    ("v_bay_1.pcm",    "sfxstaticpatch_assets_areabay.bundle",         "bay_greeter_hail2",        0.95),
    ("v_bay_2.pcm",    "sfxstaticpatch_assets_areabay.bundle",         "bay_greeter_hail3",        0.95),
    ("v_yarn_0.pcm",   "sfxstatic_assets_areawisp.bundle",             "Yarnaby_door_talk_01",     0.95),
    ("v_yarn_1.pcm",   "sfxstatic_assets_areawisp.bundle",             "Yarnaby_door_talk_02",     0.95),
    ("v_yarn_2.pcm",   "sfxstatic_assets_areawisp.bundle",             "Yarnaby_door_talk_03",     0.95),
    ("v_seam_0.pcm",   "sfxstatic_assets_areawilds.bundle",            "Seamstress_talk_01",       0.95),
    ("v_seam_1.pcm",   "sfxstatic_assets_areawilds.bundle",            "Seamstress_talk_02",       0.95),
    ("v_seam_2.pcm",   "sfxstatic_assets_areawilds.bundle",            "Seamstress_talk_03",       0.95),
    ("v_arch_0.pcm",   "sfxstatic_assets_areaunderstore.bundle",       "Architect_talk_01",        0.95),
    ("v_arch_1.pcm",   "sfxstatic_assets_areaunderstore.bundle",       "Architect_talk_02",        0.95),
    ("v_arch_2.pcm",   "sfxstatic_assets_areaunderstore.bundle",       "Architect_talk_03",        0.95),
    ("v_hunt_0.pcm",   "sfxstatic_assets_areadocks.bundle",            "Huntress_talk_01",         0.95),
    ("v_hunt_1.pcm",   "sfxstatic_assets_areadocks.bundle",            "Huntress_talk_02",         0.95),
    ("v_hunt_2.pcm",   "sfxstatic_assets_areadocks.bundle",            "Huntress_talk_03",         0.95),
    ("v_pins_0.pcm",   "sfxstatic_assets_areadocksareapeak.bundle",    "Pinstress-Sing",           0.95),
    ("v_pins_1.pcm",   "sfxstatic_assets_areadocksareapeak.bundle",    "Pinstress-Startle-Happy-005", 0.95),
    ("v_flea_0.pcm",   "sfxstatic_assets_fleacaravan.bundle",          "Flea_bark_01",             0.80),
    ("v_flea_1.pcm",   "sfxstatic_assets_fleacaravan.bundle",          "Flea_bark_02",             0.80),
    ("v_flea_2.pcm",   "sfxstatic_assets_fleacaravan.bundle",          "Flea_bark_03",             0.80),
    ("v_ballow_0.pcm", "sfxstatic_assets_areaabyssareadocks.bundle",   "Ballow_talk_diving_bell_01", 0.95),
    ("v_ballow_1.pcm", "sfxstatic_assets_areaabyssareadocks.bundle",   "Ballow_talk_diving_bell_02", 0.95),
    ("v_ballow_2.pcm", "sfxstatic_assets_areaabyssareadocks.bundle",   "Ballow_talk_diving_bell_03", 0.95),
    ("v_nuu_0.pcm",    "sfxstatic_assets_areagreymoor.bundle",         "Nuu_talk_01",              0.95),
    ("v_nuu_1.pcm",    "sfxstatic_assets_areagreymoor.bundle",         "Nuu_talk_02",              0.95),
    # Hornet's Iconic Voice Lines ("SHAW / GARAMA / HEGALE / ADINO", taunt, bell call, grunts, dialogue!)
    ("v_hornet_0.pcm", "sfxstaticpatch_assets_areabay.bundle",         "Hornet_Talk_Loud1",        0.95),
    ("v_hornet_1.pcm", "sfxstaticpatch_assets_areabay.bundle",         "Hornet_Talk_Stern1",       0.95),
    ("v_hornet_2.pcm", "sfxstatic_assets_areamemory.bundle",           "Hornet_talk_memory_01",    0.95),
    ("v_hornet_3.pcm", "sfxstatic_assets_areamemory.bundle",           "Hornet_talk_memory_02",    0.95),
    ("v_hornet_4.pcm", "sfxstatic_assets_areamemory.bundle",           "Hornet_talk_memory_03",    0.95),
    ("h_atk_0.pcm",    "herosfxstatic_assets_all.bundle",              "Hornet_attack_large_01",   0.85),
    ("h_atk_1.pcm",    "herosfxstatic_assets_all.bundle",              "Hornet_attack_large_02",   0.85),
    ("h_atk_2.pcm",    "herosfxstatic_assets_all.bundle",              "Hornet_attack_large_03",   0.85),
    ("h_atk_3.pcm",    "herosfxstatic_assets_all.bundle",              "Hornet_attack_large_04",   0.85),
    ("h_atk_4.pcm",    "herosfxstatic_assets_all.bundle",              "Hornet_attack_large_05",   0.85),
    ("h_atk_5.pcm",    "herosfxstatic_assets_all.bundle",              "Hornet_attack_large_06",   0.85),
    ("h_atk_6.pcm",    "herosfxstatic_assets_all.bundle",              "Hornet_attack_large_07",   0.85),
    ("h_atk_7.pcm",    "herosfxstatic_assets_all.bundle",              "Hornet_attack_large_08",   0.85),
    ("h_taunt.pcm",    "herosfxstatic_assets_all.bundle",              "hornet_taunt",             1.05),
    ("h_bell.pcm",     "herosfxstatic_assets_all.bundle",              "Hornet_Bell_Beast_Call_long_01", 1.15),
    ("h_yell.pcm",     "sfxstatic_assets_areaabyss.bundle",            "Hornet_Final_Boss_yell_02", 1.00),
    ("h_hurt_0.pcm",   "sfxstatic_assets_shared.bundle",               "Hornet_roar_lock_grunt_01", 0.70),
    ("h_hurt_1.pcm",   "sfxstatic_assets_shared.bundle",               "Hornet_roar_lock_grunt_02", 0.70),
    ("h_hurt_2.pcm",   "sfxstatic_assets_shared.bundle",               "Hornet_roar_lock_grunt_03", 0.70),
    # 10 Distinct Species-Specific Bug / Enemy Cries!
    ("bug_cry1.pcm",   "sfxstatic_assets_pilgrimslower.bundle",        "Pilgrim_Groveller_Attack_01", 0.90),
    ("bug_cry3.pcm",   "herosfxstatic_assets_all.bundle",              "Cogfly_chirp_01",          0.80),
    ("bug_cry4.pcm",   "sfxstatic_assets_areaant.bundle",              "bone_hunter_buzzer_alerted", 0.85),
    ("bug_cry5.pcm",   "sfxstatic_assets_areaant.bundle",              "bone_hunter_throw_cry_01", 0.85),
    ("bug_cry6.pcm",   "herosfxstaticpatch_assets_all.bundle",         "squit_voice",              0.85),
    ("bug_cry7.pcm",   "herosfxstaticpatch_assets_all.bundle",         "flutter_voice",            0.85),
    ("bug_cry8.pcm",   "herosfxstaticpatch_assets_all.bundle",         "squarb_voice",             0.85),
    ("bug_cry9.pcm",   "herosfxstaticpatch_assets_all.bundle",         "wispcroak_voice",          0.85),
    ("bug_cry10.pcm",  "sfxstatic_assets_arealibrary.bundle",          "vaultcentipede_cry_01",    0.90),
    # 26 Authentic Gameplay, Environment, UI & Enemy Action Sound Effects!
    ("sfx_wish_new.pcm",  "sfxstatic_assets_shared.bundle",            "H179_new_wish_promised redo", 1.50),
    ("sfx_wish_done.pcm", "sfxstatic_assets_shared.bundle",            "H179_new_wish_granted redo",  1.60),
    ("sfx_wish_brd.pcm",  "sfxstatic_assets_areabellareamossareasong.bundle", "ui_wish_take_from_board", 0.70),
    ("sfx_map_open.pcm",  "herosfxstatic_assets_all.bundle",           "hornet_map_open_2d",       0.65),
    ("sfx_map_upd.pcm",   "sfxstatic_assets_shared.bundle",            "ui_map_update",            1.10),
    ("sfx_bench.pcm",     "sfxstatic_assets_shared.bundle",            "bench_rest",               1.20),
    ("sfx_chest.pcm",     "sfxstatic_assets_shared.bundle",            "chest_open",               0.95),
    ("sfx_lever.pcm",     "sfxstatic_assets_areabone.bundle",          "bone_lever_activate",      0.85),
    ("sfx_toll.pcm",      "sfxstatic_assets_areabellway.bundle",       "bellway_toll_machine_melody_new_2", 1.30),
    ("sfx_rosary.pcm",    "herosfxstatic_assets_all.bundle",           "hornet_snitch_pick_currency_clatter", 0.55),
    ("sfx_shard.pcm",     "sfxstatic_assets_areabell.bundle",          "shell_shard_pickup_1",     0.45),
    ("sfx_shop.pcm",      "sfxstatic_assets_areabellwayareaboneareagreymoorareamossareapeak.bundle", "rosary_dish_hit_1", 0.65),
    ("sfx_step_moss.pcm", "herosfxstatic_assets_all.bundle",           "hornet_footstep_moss_01",  0.25),
    ("sfx_step_bone.pcm", "herosfxstatic_assets_all.bundle",           "hornet_footstep_bone_04",  0.25),
    ("sfx_step_bell.pcm", "herosfxstatic_assets_all.bundle",           "hornet_footstep_bell_05",  0.25),
    ("sfx_step_met.pcm",  "herosfxstatic_assets_all.bundle",           "hornet_footstep_metal_01", 0.25),
    ("sfx_wjump.pcm",     "sfxstatic_assets_shared.bundle",            "hero_wall_jump",           0.45),
    ("sfx_cloak.pcm",     "herosfxstatic_assets_all.bundle",           "hornet_umbrella_open",     0.55),
    ("sfx_parry.pcm",     "herosfxstatic_assets_all.bundle",           "hero_parry",               0.55),
    ("sfx_chg_rdy.pcm",   "herosfxstatic_assets_all.bundle",           "hero_nail_art_charge_complete", 0.70),
    ("sfx_chg_atk.pcm",   "herosfxstatic_assets_all.bundle",           "hero_nail_art_charged_burst",   0.85),
    ("sfx_swim.pcm",      "herosfxstatic_assets_all.bundle",           "hornet_swimming",          0.60),
    ("sfx_lava.pcm",      "sfxstatic_assets_areabone.bundle",          "lavafall_hit_lava_01",     0.75),
    ("sfx_e_spit.pcm",    "sfxstatic_assets_areabone.bundle",          "small_fireball_projectile_player_deflect", 0.55),
    ("sfx_e_dive.pcm",    "sfxstatic_assets_areabell.bundle",          "bell_beast_dive_under",    0.75),
    ("sfx_e_charge.pcm",  "sfxstatic_assets_areabell.bundle",          "bell_goomba_dig_underground", 0.75),
    ("sfx_e_spike.pcm",   "sfxstatic_assets_areabone.bundle",          "bone_crawler_spikes",      0.55),
    ("sfx_e_boom.pcm",    "herosfxstatic_assets_all.bundle",           "hatchling_explode",        0.70),
    ("sfx_clang.pcm",     "sfxstatic_assets_shared.bundle",            "harpoon_ring_hit_needle_1", 0.45),
]


def to_pcm(in_bytes: bytes, ext: str, out_path: str, max_sec: float) -> bool:
    with tempfile.NamedTemporaryFile(suffix=ext, delete=False) as tf:
        tf.write(in_bytes)
        tmp_in = tf.name
    try:
        cmd = [
            "ffmpeg", "-y", "-hide_banner", "-loglevel", "error",
            "-i", tmp_in, "-t", f"{max_sec:.2f}",
            "-ac", "1", "-ar", "22050", "-f", "s16le", out_path,
        ]
        r = subprocess.run(cmd, check=False)
        return r.returncode == 0 and os.path.isfile(out_path) and os.path.getsize(out_path) > 0
    finally:
        if os.path.exists(tmp_in):
            os.remove(tmp_in)


def file_to_pcm(in_path: str, out_path: str, max_sec: float) -> bool:
    cmd = [
        "ffmpeg", "-y", "-hide_banner", "-loglevel", "error",
        "-i", in_path, "-t", f"{max_sec:.2f}",
        "-ac", "1", "-ar", "22050", "-f", "s16le", out_path,
    ]
    r = subprocess.run(cmd, check=False)
    return r.returncode == 0 and os.path.isfile(out_path) and os.path.getsize(out_path) > 0


def main():
    sd_dir = os.path.join(WORK, "romfs", "audio")
    hd_dir = os.path.join(WORK, "romfs_hd", "audio")
    os.makedirs(sd_dir, exist_ok=True)
    os.makedirs(hd_dir, exist_ok=True)

    bundle_cache = {}
    ok = 0
    for out_name, bname, clip_name, max_sec in CLIPS:
        bp = os.path.join(AA_DIR, bname)
        if not os.path.isfile(bp):
            print(f"  WARN missing bundle: {bname}")
            continue
        if bname not in bundle_cache:
            env = UnityPy.load(bp)
            clips = {}
            for o in env.objects:
                if o.type.name == "AudioClip":
                    try:
                        ac = o.read()
                        clips[ac.m_Name] = ac
                    except Exception:
                        pass
            bundle_cache[bname] = clips

        ac = bundle_cache[bname].get(clip_name)
        if ac is None:
            print(f"  MISS clip {clip_name} in {bname}")
            continue
        samples = ac.samples
        if not samples:
            continue
        sname, sbytes = next(iter(samples.items()))
        ext = os.path.splitext(sname)[1] or ".wav"
        dst_hd = os.path.join(hd_dir, out_name)
        if to_pcm(sbytes, ext, dst_hd, max_sec):
            shutil.copy2(dst_hd, os.path.join(sd_dir, out_name))
            ok += 1

    cry2_src = os.path.join(hd_dir, "sfx", "bone_hunter_child_cry_01.ogg")
    if os.path.isfile(cry2_src):
        dst_hd = os.path.join(hd_dir, "bug_cry2.pcm")
        if file_to_pcm(cry2_src, dst_hd, 1.1):
            shutil.copy2(dst_hd, os.path.join(sd_dir, "bug_cry2.pcm"))
            ok += 1

    bind_src = os.path.join(hd_dir, "bind.pcm")
    if os.path.isfile(bind_src):
        trimmed = open(bind_src, "rb").read()[:19844]
        dst_hd = os.path.join(hd_dir, "pickup.pcm")
        with open(dst_hd, "wb") as fp:
            fp.write(trimmed)
        shutil.copy2(dst_hd, os.path.join(sd_dir, "pickup.pcm"))
        ok += 1

    print(f"Extracted {ok} voice/cry/pickup PCM clips.")


if __name__ == "__main__":
    main()
