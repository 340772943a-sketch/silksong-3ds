#include "ss_audio.h"
#include <3ds.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define STB_VORBIS_NO_STDIO
#define STB_VORBIS_NO_PUSHDATA_API
#include "ext/stb_vorbis.c"

#define BGM_CH       0
#define ATMOS_CH     1
#define BGM_BUFS     3
#define BGM_SAMPLES  4096
#define ATMOS_BUFS   2
#define ATMOS_SAMPLES 2048
#define SFX_CH0      2
#define SFX_CHN      8
#define MAX_SFX      128

typedef struct {
    char name[16];
    s16 *pcm;
    u32 samples;
} SfxClip;

static bool g_ok = false;
static stb_vorbis *g_v = NULL;
static u8 *g_bgmFile = NULL;
static s16 *g_bgmPcm = NULL;
static ndspWaveBuf g_bgmWb[BGM_BUFS];
static int g_bgmCh = 1, g_bgmRate = 22050;
static bool g_bgmLoop = true;
static char g_curBgm[64];

static stb_vorbis *g_av = NULL;
static u8 *g_atmosFile = NULL;
static s16 *g_atmosPcm = NULL;
static ndspWaveBuf g_atmosWb[ATMOS_BUFS];
static int g_atmosCh = 1, g_atmosRate = 22050;
static char g_curAtmos[64];

static SfxClip g_sfx[MAX_SFX];
static int g_nSfx = 0;
static ndspWaveBuf g_sfxWb[SFX_CHN];
static int g_sfxNext = 0;

static void load_sfx(const char *name, const char *path) {
    if (g_nSfx >= MAX_SFX) return;
    FILE *f = fopen(path, "rb");
    if (!f) return;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz <= 0 || sz > 512 * 1024) { fclose(f); return; }
    s16 *buf = linearAlloc((size_t)sz);
    if (!buf) { fclose(f); return; }
    fread(buf, 1, (size_t)sz, f);
    fclose(f);
    DSP_FlushDataCache(buf, (u32)sz);
    SfxClip *c = &g_sfx[g_nSfx++];
    strncpy(c->name, name, sizeof(c->name) - 1);
    c->name[sizeof(c->name) - 1] = 0;
    c->pcm = buf;
    c->samples = (u32)(sz / 2);
}

static void bgm_fill(ndspWaveBuf *wb) {
    if (!g_v) return;
    s16 *out = (s16 *)wb->data_pcm16;
    int got = 0;
    while (got < BGM_SAMPLES) {
        int n = stb_vorbis_get_samples_short_interleaved(
            g_v, g_bgmCh, out + got * g_bgmCh, (BGM_SAMPLES - got) * g_bgmCh);
        if (n <= 0) {
            if (g_bgmLoop) { stb_vorbis_seek_start(g_v); continue; }
            break;
        }
        got += n;
    }
    if (got <= 0) return;
    wb->nsamples = (u32)got;
    DSP_FlushDataCache(out, (u32)(got * g_bgmCh * 2));
    ndspChnWaveBufAdd(BGM_CH, wb);
}

static void atmos_fill(ndspWaveBuf *wb) {
    if (!g_av) return;
    s16 *out = (s16 *)wb->data_pcm16;
    int got = 0;
    while (got < ATMOS_SAMPLES) {
        int n = stb_vorbis_get_samples_short_interleaved(
            g_av, g_atmosCh, out + got * g_atmosCh, (ATMOS_SAMPLES - got) * g_atmosCh);
        if (n <= 0) { stb_vorbis_seek_start(g_av); continue; }
        got += n;
    }
    if (got <= 0) return;
    wb->nsamples = (u32)got;
    DSP_FlushDataCache(out, (u32)(got * g_atmosCh * 2));
    ndspChnWaveBufAdd(ATMOS_CH, wb);
}

void ss_audio_init(void) {
    if (R_FAILED(ndspInit())) return;
    g_ok = true;
    ndspSetOutputMode(NDSP_OUTPUT_STEREO);
    g_bgmPcm = linearAlloc(BGM_BUFS * BGM_SAMPLES * 2 * sizeof(s16));
    if (g_bgmPcm) {
        for (int i = 0; i < BGM_BUFS; i++) {
            memset(&g_bgmWb[i], 0, sizeof(ndspWaveBuf));
            g_bgmWb[i].data_vaddr = g_bgmPcm + i * BGM_SAMPLES * 2;
            g_bgmWb[i].status = NDSP_WBUF_DONE;
        }
    }
    g_atmosPcm = linearAlloc(ATMOS_BUFS * ATMOS_SAMPLES * 2 * sizeof(s16));
    if (g_atmosPcm) {
        for (int i = 0; i < ATMOS_BUFS; i++) {
            memset(&g_atmosWb[i], 0, sizeof(ndspWaveBuf));
            g_atmosWb[i].data_vaddr = g_atmosPcm + i * ATMOS_SAMPLES * 2;
            g_atmosWb[i].status = NDSP_WBUF_DONE;
        }
    }
    load_sfx("slash",     "romfs:/audio/slash.pcm");
    load_sfx("jump",      "romfs:/audio/jump.pcm");
    load_sfx("land",      "romfs:/audio/land.pcm");
    load_sfx("dash",      "romfs:/audio/dash.pcm");
    load_sfx("hurt",      "romfs:/audio/hurt.pcm");
    load_sfx("hit",       "romfs:/audio/hit.pcm");
    load_sfx("enemy_die", "romfs:/audio/enemy_die.pcm");
    load_sfx("boss_die",  "romfs:/audio/boss_die.pcm");
    load_sfx("bind",      "romfs:/audio/bind.pcm");
    load_sfx("hero_die",   "romfs:/audio/hero_die.pcm");
    load_sfx("roar",       "romfs:/audio/roar.pcm");
    load_sfx("act_card1",  "romfs:/audio/ui_titlecard_pt_1.pcm");
    load_sfx("act_card2",  "romfs:/audio/ui_titlecard_pt_2.pcm");
    load_sfx("needolin",   "romfs:/audio/needolin.pcm");
    load_sfx("pickup",     "romfs:/audio/pickup.pcm");
    /* 10 Species-specific Bug / Enemy Cries */
    load_sfx("bug_cry1",   "romfs:/audio/bug_cry1.pcm");
    load_sfx("bug_cry2",   "romfs:/audio/bug_cry2.pcm");
    load_sfx("bug_cry3",   "romfs:/audio/bug_cry3.pcm");
    load_sfx("bug_cry4",   "romfs:/audio/bug_cry4.pcm");
    load_sfx("bug_cry5",   "romfs:/audio/bug_cry5.pcm");
    load_sfx("bug_cry6",   "romfs:/audio/bug_cry6.pcm");
    load_sfx("bug_cry7",   "romfs:/audio/bug_cry7.pcm");
    load_sfx("bug_cry8",   "romfs:/audio/bug_cry8.pcm");
    load_sfx("bug_cry9",   "romfs:/audio/bug_cry9.pcm");
    load_sfx("bug_cry10",  "romfs:/audio/bug_cry10.pcm");
    /* Hornet Iconic Battle Cries, Taunt ("GARAMA!"), Bell Call, & Hurt Grunts */
    load_sfx("h_atk_0",    "romfs:/audio/h_atk_0.pcm");
    load_sfx("h_atk_1",    "romfs:/audio/h_atk_1.pcm");
    load_sfx("h_atk_2",    "romfs:/audio/h_atk_2.pcm");
    load_sfx("h_atk_3",    "romfs:/audio/h_atk_3.pcm");
    load_sfx("h_atk_4",    "romfs:/audio/h_atk_4.pcm");
    load_sfx("h_atk_5",    "romfs:/audio/h_atk_5.pcm");
    load_sfx("h_atk_6",    "romfs:/audio/h_atk_6.pcm");
    load_sfx("h_atk_7",    "romfs:/audio/h_atk_7.pcm");
    load_sfx("h_taunt",    "romfs:/audio/h_taunt.pcm");
    load_sfx("h_bell",     "romfs:/audio/h_bell.pcm");
    load_sfx("h_yell",     "romfs:/audio/h_yell.pcm");
    load_sfx("h_hurt_0",   "romfs:/audio/h_hurt_0.pcm");
    load_sfx("h_hurt_1",   "romfs:/audio/h_hurt_1.pcm");
    load_sfx("h_hurt_2",   "romfs:/audio/h_hurt_2.pcm");
    /* Core Combat, Movement, Currency, & Enemy Action SFX (preloaded for zero latency) */
    load_sfx("sfx_rosary",    "romfs:/audio/sfx_rosary.pcm");
    load_sfx("sfx_shard",     "romfs:/audio/sfx_shard.pcm");
    load_sfx("sfx_step_moss", "romfs:/audio/sfx_step_moss.pcm");
    load_sfx("sfx_step_bone", "romfs:/audio/sfx_step_bone.pcm");
    load_sfx("sfx_step_bell", "romfs:/audio/sfx_step_bell.pcm");
    load_sfx("sfx_step_met",  "romfs:/audio/sfx_step_met.pcm");
    load_sfx("sfx_wjump",     "romfs:/audio/sfx_wjump.pcm");
    load_sfx("sfx_cloak",     "romfs:/audio/sfx_cloak.pcm");
    load_sfx("sfx_parry",     "romfs:/audio/sfx_parry.pcm");
    load_sfx("sfx_chg_rdy",   "romfs:/audio/sfx_chg_rdy.pcm");
    load_sfx("sfx_chg_atk",   "romfs:/audio/sfx_chg_atk.pcm");
    load_sfx("sfx_swim",      "romfs:/audio/sfx_swim.pcm");
    load_sfx("sfx_lava",      "romfs:/audio/sfx_lava.pcm");
    load_sfx("sfx_e_spit",    "romfs:/audio/sfx_e_spit.pcm");
    load_sfx("sfx_e_dive",    "romfs:/audio/sfx_e_dive.pcm");
    load_sfx("sfx_e_charge",  "romfs:/audio/sfx_e_charge.pcm");
    load_sfx("sfx_e_spike",   "romfs:/audio/sfx_e_spike.pcm");
    load_sfx("sfx_e_boom",    "romfs:/audio/sfx_e_boom.pcm");
    load_sfx("sfx_clang",     "romfs:/audio/sfx_clang.pcm");
    /* UI/NPC voices (v_*, sfx_wish_*, sfx_bench, sfx_chest, sfx_lever, sfx_toll, sfx_shop, sfx_map_*) load lazily on demand! */
}

void ss_audio_stop_bgm(void) {
    if (!g_ok) return;
    g_curBgm[0] = 0;
    ndspChnWaveBufClear(BGM_CH);
    if (g_v) { stb_vorbis_close(g_v); g_v = NULL; }
    if (g_bgmFile) { free(g_bgmFile); g_bgmFile = NULL; }
}

void ss_audio_bgm(const char *path, bool loop, float vol) {
    if (!g_ok || !g_bgmPcm) return;
    if (!strcmp(g_curBgm, path)) return;
    strncpy(g_curBgm, path, sizeof(g_curBgm) - 1);
    g_curBgm[sizeof(g_curBgm) - 1] = 0;

    ndspChnWaveBufClear(BGM_CH);
    if (g_v) { stb_vorbis_close(g_v); g_v = NULL; }
    if (g_bgmFile) { free(g_bgmFile); g_bgmFile = NULL; }

    FILE *f = fopen(path, "rb");
    if (!f) return;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz <= 0) { fclose(f); return; }
    g_bgmFile = malloc((size_t)sz);
    if (!g_bgmFile) { fclose(f); return; }
    fread(g_bgmFile, 1, (size_t)sz, f);
    fclose(f);

    int err = 0;
    g_v = stb_vorbis_open_memory(g_bgmFile, (int)sz, &err, NULL);
    if (!g_v) { free(g_bgmFile); g_bgmFile = NULL; return; }
    stb_vorbis_info info = stb_vorbis_get_info(g_v);
    g_bgmCh = (info.channels > 2) ? 2 : (info.channels < 1 ? 1 : info.channels);
    g_bgmRate = info.sample_rate;
    g_bgmLoop = loop;

    ndspChnReset(BGM_CH);
    ndspChnSetInterp(BGM_CH, NDSP_INTERP_LINEAR);
    ndspChnSetRate(BGM_CH, (float)g_bgmRate);
    ndspChnSetFormat(BGM_CH, g_bgmCh == 2 ? NDSP_FORMAT_STEREO_PCM16 : NDSP_FORMAT_MONO_PCM16);
    float mix[12] = {0};
    mix[0] = mix[1] = vol;
    ndspChnSetMix(BGM_CH, mix);

    for (int i = 0; i < BGM_BUFS; i++) {
        g_bgmWb[i].status = NDSP_WBUF_DONE;
        bgm_fill(&g_bgmWb[i]);
    }
}

void ss_audio_stop_atmos(void) {
    if (!g_ok) return;
    g_curAtmos[0] = 0;
    ndspChnWaveBufClear(ATMOS_CH);
    if (g_av) { stb_vorbis_close(g_av); g_av = NULL; }
    if (g_atmosFile) { free(g_atmosFile); g_atmosFile = NULL; }
}

void ss_audio_atmos(const char *path, float vol) {
    if (!g_ok || !g_atmosPcm) return;
    if (!path || !*path) { ss_audio_stop_atmos(); return; }
    if (!strcmp(g_curAtmos, path)) return;
    strncpy(g_curAtmos, path, sizeof(g_curAtmos) - 1);
    g_curAtmos[sizeof(g_curAtmos) - 1] = 0;

    ndspChnWaveBufClear(ATMOS_CH);
    if (g_av) { stb_vorbis_close(g_av); g_av = NULL; }
    if (g_atmosFile) { free(g_atmosFile); g_atmosFile = NULL; }

    FILE *f = fopen(path, "rb");
    if (!f) { g_curAtmos[0] = 0; return; }
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz <= 0 || sz > 512 * 1024) { fclose(f); g_curAtmos[0] = 0; return; }
    g_atmosFile = malloc((size_t)sz);
    if (!g_atmosFile) { fclose(f); g_curAtmos[0] = 0; return; }
    fread(g_atmosFile, 1, (size_t)sz, f);
    fclose(f);

    int err = 0;
    g_av = stb_vorbis_open_memory(g_atmosFile, (int)sz, &err, NULL);
    if (!g_av) { free(g_atmosFile); g_atmosFile = NULL; g_curAtmos[0] = 0; return; }
    stb_vorbis_info info = stb_vorbis_get_info(g_av);
    g_atmosCh = (info.channels > 2) ? 2 : (info.channels < 1 ? 1 : info.channels);
    g_atmosRate = info.sample_rate;

    ndspChnReset(ATMOS_CH);
    ndspChnSetInterp(ATMOS_CH, NDSP_INTERP_LINEAR);
    ndspChnSetRate(ATMOS_CH, (float)g_atmosRate);
    ndspChnSetFormat(ATMOS_CH, g_atmosCh == 2 ? NDSP_FORMAT_STEREO_PCM16 : NDSP_FORMAT_MONO_PCM16);
    float mix[12] = {0};
    mix[0] = mix[1] = vol;
    ndspChnSetMix(ATMOS_CH, mix);

    for (int i = 0; i < ATMOS_BUFS; i++) {
        g_atmosWb[i].status = NDSP_WBUF_DONE;
        atmos_fill(&g_atmosWb[i]);
    }
}

void ss_audio_update(void) {
    if (!g_ok) return;
    if (g_v) {
        for (int i = 0; i < BGM_BUFS; i++) {
            if (g_bgmWb[i].status == NDSP_WBUF_DONE) {
                bgm_fill(&g_bgmWb[i]);
            }
        }
    }
    if (g_av) {
        for (int i = 0; i < ATMOS_BUFS; i++) {
            if (g_atmosWb[i].status == NDSP_WBUF_DONE) {
                atmos_fill(&g_atmosWb[i]);
            }
        }
    }
}

void ss_audio_sfx(const char *name) {
    if (!g_ok || !name || !*name) return;
    SfxClip *clip = NULL;
    for (int i = 0; i < g_nSfx; i++) {
        if (!strcmp(g_sfx[i].name, name)) { clip = &g_sfx[i]; break; }
    }
    /* Lazy on-demand loader for NPC / Hornet dialogue voices (recycles oldest v_* slot if cache full) */
    if (!clip) {
        if (g_nSfx >= MAX_SFX) {
            for (int i = 0; i < g_nSfx; i++) {
                if ((g_sfx[i].name[0] == 'v' && g_sfx[i].name[1] == '_') ||
                    !strncmp(g_sfx[i].name, "sfx_wish_", 9)) {
                    if (g_sfx[i].pcm) linearFree(g_sfx[i].pcm);
                    memmove(&g_sfx[i], &g_sfx[i + 1], (size_t)(g_nSfx - i - 1) * sizeof(SfxClip));
                    g_nSfx--;
                    break;
                }
            }
        }
        char path[64];
        snprintf(path, sizeof path, "romfs:/audio/%s.pcm", name);
        load_sfx(name, path);
        for (int i = 0; i < g_nSfx; i++) {
            if (!strcmp(g_sfx[i].name, name)) { clip = &g_sfx[i]; break; }
        }
    }
    if (!clip) return;
    int ch = SFX_CH0 + g_sfxNext;
    int idx = g_sfxNext;
    g_sfxNext = (g_sfxNext + 1) % SFX_CHN;
    ndspChnReset(ch);
    ndspChnSetInterp(ch, NDSP_INTERP_LINEAR);
    ndspChnSetRate(ch, 22050.0f);
    ndspChnSetFormat(ch, NDSP_FORMAT_MONO_PCM16);
    float mix[12] = {0};
    mix[0] = mix[1] = 0.85f;
    ndspChnSetMix(ch, mix);
    memset(&g_sfxWb[idx], 0, sizeof(ndspWaveBuf));
    g_sfxWb[idx].data_vaddr = clip->pcm;
    g_sfxWb[idx].nsamples = clip->samples;
    ndspChnWaveBufAdd(ch, &g_sfxWb[idx]);
}

void ss_audio_exit(void) {
    if (!g_ok) return;
    ndspChnWaveBufClear(BGM_CH);
    ndspChnWaveBufClear(ATMOS_CH);
    if (g_v) { stb_vorbis_close(g_v); g_v = NULL; }
    if (g_av) { stb_vorbis_close(g_av); g_av = NULL; }
    if (g_atmosFile) { free(g_atmosFile); g_atmosFile = NULL; }
    if (g_atmosPcm) { linearFree(g_atmosPcm); g_atmosPcm = NULL; }
    if (g_bgmFile) { free(g_bgmFile); g_bgmFile = NULL; }
    if (g_bgmPcm) { linearFree(g_bgmPcm); g_bgmPcm = NULL; }
    for (int i = 0; i < g_nSfx; i++) {
        if (g_sfx[i].pcm) linearFree(g_sfx[i].pcm);
    }
    g_nSfx = 0;
    ndspExit();
    g_ok = false;
}
