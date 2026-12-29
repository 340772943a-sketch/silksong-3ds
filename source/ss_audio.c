#include "ss_audio.h"
#include <3ds.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define STB_VORBIS_NO_STDIO
#define STB_VORBIS_NO_PUSHDATA_API
#include "ext/stb_vorbis.c"

#define BGM_CH       0
#define BGM_BUFS     3
#define BGM_SAMPLES  4096
#define SFX_CH0      2
#define SFX_CHN      8
#define MAX_SFX      32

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
    load_sfx("voice_pebb", "romfs:/audio/voice_pebb.pcm");
    load_sfx("voice_care", "romfs:/audio/voice_caretaker.pcm");
    load_sfx("voice_pilg", "romfs:/audio/voice_pilgrim.pcm");
    load_sfx("voice_druid","romfs:/audio/voice_druid.pcm");
    load_sfx("voice_bell", "romfs:/audio/voice_bellshop.pcm");
    load_sfx("voice_herm", "romfs:/audio/voice_hermit.pcm");
    load_sfx("bug_cry1",   "romfs:/audio/bug_cry1.pcm");
    load_sfx("bug_cry2",   "romfs:/audio/bug_cry2.pcm");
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

void ss_audio_update(void) {
    if (!g_ok || !g_v) return;
    for (int i = 0; i < BGM_BUFS; i++) {
        if (g_bgmWb[i].status == NDSP_WBUF_DONE) {
            bgm_fill(&g_bgmWb[i]);
        }
    }
}

void ss_audio_sfx(const char *name) {
    if (!g_ok) return;
    SfxClip *clip = NULL;
    for (int i = 0; i < g_nSfx; i++) {
        if (!strcmp(g_sfx[i].name, name)) { clip = &g_sfx[i]; break; }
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
    if (g_v) { stb_vorbis_close(g_v); g_v = NULL; }
    if (g_bgmFile) { free(g_bgmFile); g_bgmFile = NULL; }
    if (g_bgmPcm) { linearFree(g_bgmPcm); g_bgmPcm = NULL; }
    for (int i = 0; i < g_nSfx; i++) {
        if (g_sfx[i].pcm) linearFree(g_sfx[i].pcm);
    }
    g_nSfx = 0;
    ndspExit();
    g_ok = false;
}
