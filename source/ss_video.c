// HKV1 cutscene player referencing hk3ds-src/source/video.c (stb_image baseline JPEG -> PICA200 RGB565 Morton texture)
#include "ss_video.h"
#include "ss_audio.h"
#include <citro2d.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_JPEG
#define STBI_NO_STDIO
#include "ext/stb_image.h"

#define TEX_W 512
#define TEX_H 256

static struct {
    bool on;
    FILE *f;
    int w, h, n, shown;
    float fps, t;
    u32 *off;
    u8 *jpg;
    size_t jpgCap;
    C3D_Tex tex;
    bool texOk;
    Tex3DS_SubTexture sub;
} V;

static int mort[64];
static bool mortInit = false;

static void init_mort(void) {
    if (mortInit) return;
    mortInit = true;
    for (int y = 0; y < 8; y++)
        for (int x = 0; x < 8; x++)
            mort[y * 8 + x] =
                ((x & 1) | ((y & 1) << 1) |
                 ((x & 2) << 1) | ((y & 2) << 2) |
                 ((x & 4) << 2) | ((y & 4) << 3));
}

static bool load_frame(int idx) {
    if (!V.f || idx < 0 || idx >= V.n) return false;
    u32 o0 = V.off[idx], o1 = V.off[idx + 1];
    u32 sz = (o1 > o0) ? (o1 - o0) : 0;
    if (sz == 0 || sz > 512 * 1024) return false;
    if (sz > V.jpgCap) {
        u8 *nb = realloc(V.jpg, sz);
        if (!nb) return false;
        V.jpg = nb; V.jpgCap = sz;
    }
    fseek(V.f, (long)o0, SEEK_SET);
    if (fread(V.jpg, 1, sz, V.f) != sz) return false;

    int iw = 0, ih = 0, ic = 0;
    u8 *rgb = stbi_load_from_memory(V.jpg, (int)sz, &iw, &ih, &ic, 3);
    if (!rgb) return false;

    u16 *dst = (u16 *)V.tex.data;
    int cw = (iw < TEX_W) ? iw : TEX_W;
    int ch = (ih < TEX_H) ? ih : TEX_H;
    // Exact hk3ds-src/source/video.c Morton swizzle (top row first, matching V.sub.top=1.0 -> bottom=1-h/TEX_H)
    for (int y = 0; y < ch; y++) {
        const u8 *s = rgb + (size_t)y * iw * 3;
        int ty = (y >> 3) * (TEX_W >> 3), my = (y & 7);
        for (int x = 0; x < cw; x++, s += 3) {
            dst[(ty + (x >> 3)) * 64 + mort[(my << 3) | (x & 7)]] =
                (u16)(((s[0] >> 3) << 11) | ((s[1] >> 2) << 5) | (s[2] >> 3));
        }
    }
    stbi_image_free(rgb);
    GSPGPU_FlushDataCache(V.tex.data, V.tex.size);
    V.shown = idx;
    return true;
}

bool ss_video_start(const char *name) {
    ss_video_stop();
    init_mort();
    char vp[128], ap[128];
    snprintf(vp, sizeof vp, "romfs:/video/%s.hkv", name);
    snprintf(ap, sizeof ap, "romfs:/audio/video_%s.ogg", name);
    FILE *f = fopen(vp, "rb");
    if (!f) return false;
    char magic[4];
    u16 w, h; float fps; u32 n;
    if (fread(magic, 1, 4, f) != 4 || memcmp(magic, "HKV1", 4) != 0 ||
        fread(&w, 2, 1, f) != 1 || fread(&h, 2, 1, f) != 1 ||
        fread(&fps, 4, 1, f) != 1 || fread(&n, 4, 1, f) != 1 || n == 0 || n > 100000) {
        fclose(f); return false;
    }
    u32 *off = malloc((size_t)(n + 1) * sizeof(u32));
    if (!off || fread(off, 4, n + 1, f) != n + 1) { free(off); fclose(f); return false; }

    if (!V.texOk) {
        if (!C3D_TexInit(&V.tex, TEX_W, TEX_H, GPU_RGB565)) { free(off); fclose(f); return false; }
        C3D_TexSetFilter(&V.tex, GPU_LINEAR, GPU_LINEAR);
        C3D_TexSetWrap(&V.tex, GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
        V.texOk = true;
    }
    V.f = f; V.w = w; V.h = h; V.fps = fps > 1.0f ? fps : 20.0f; V.n = (int)n;
    V.off = off; V.t = 0; V.shown = -1; V.on = true;
    V.sub = (Tex3DS_SubTexture){
        (u16)w, (u16)h,
        0.0f, 1.0f,
        (float)w / TEX_W, 1.0f - (float)h / TEX_H
    };
    load_frame(0);
    ss_audio_bgm(ap, false, 0.80f);
    return true;
}

bool ss_video_update(float dt, u32 down) {
    if (!V.on) return true;
    V.t += dt;
    if (V.t > 1.0f && (down & (KEY_A | KEY_B | KEY_START))) {
        ss_video_stop();
        return true;
    }
    int want = (int)(V.t * V.fps);
    if (want >= V.n) {
        ss_video_stop();
        return true;
    }
    if (want != V.shown) load_frame(want);
    return false;
}

void ss_video_draw_top(void) {
    if (!V.on || !V.texOk) return;
    C2D_Image im = { &V.tex, &V.sub };
    C2D_DrawImageAt(im, (400.0f - V.w) * 0.5f, (240.0f - V.h) * 0.5f, 0.90f, NULL, 1.0f, 1.0f);
}

void ss_video_stop(void) {
    if (V.f) { fclose(V.f); V.f = NULL; }
    free(V.off); V.off = NULL;
    free(V.jpg); V.jpg = NULL; V.jpgCap = 0;
    V.on = false;
}

bool ss_video_active(void) { return V.on; }
