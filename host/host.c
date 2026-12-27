// Native Linux headless host harness + PICA200 software PNG renderer for Silksong 3DS (ss3ds_host)
// Modeled directly after hk3ds-src/host/host.c
#include "3ds.h"
#include "citro2d.h"
#include <math.h>
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"
#undef fopen
#undef stat
#undef mkdir

static long g_frame = 0;
static long g_totalFrames = 120;
static u32  g_keysNow = 0, g_keysPrev = 0;
static int  g_segFrames[2048];
static u32  g_segKeys[2048];
static int  g_nseg = 0;
static bool g_parsed = false;

static float g_fbTop[240][400][3];
static float g_fbBot[240][320][3];
static int   g_curScreen = 0;
static bool  g_additive = false;
static bool  g_skipDraw = true;
static long  g_shots[256];
static int   g_nshots = 0;
static const char *g_outDir = "/tmp/ss3ds_shots";

static const char *romfs_root(void) {
    const char *e = getenv("SS_ROMFS");
    return (e && *e) ? e : "/home/name/workspace/ss3ds-work/romfs";
}

static const char *sdmc_root(void) {
    const char *e = getenv("SS_SDMC");
    return (e && *e) ? e : "/tmp/ss3ds_host_sdmc";
}

static void map_path(const char *p, char *out, size_t n) {
    if (!strncmp(p, "romfs:/", 7)) {
        snprintf(out, n, "%s/%s", romfs_root(), p + 7);
    } else if (!strncmp(p, "sdmc:/", 6)) {
        snprintf(out, n, "%s/%s", sdmc_root(), p + 6);
    } else {
        snprintf(out, n, "%s", p);
    }
}

FILE *host_fopen(const char *path, const char *mode) {
    char buf[512];
    map_path(path, buf, sizeof buf);
    return fopen(buf, mode);
}

int host_stat(const char *path, struct stat *st) {
    char buf[512];
    map_path(path, buf, sizeof buf);
    return stat(buf, st);
}

int host_mkdir(const char *path, mode_t mode) {
    char buf[512];
    mkdir(sdmc_root(), 0777);
    map_path(path, buf, sizeof buf);
    return mkdir(buf, mode);
}

long host_frame(void) { return g_frame; }

static u32 parse_keys(const char *s) {
    u32 k = 0;
    char tmp[128];
    snprintf(tmp, sizeof tmp, "%s", s);
    char *sv = NULL;
    for (char *t = strtok_r(tmp, "+", &sv); t; t = strtok_r(NULL, "+", &sv)) {
        if (!strcmp(t, "A")) k |= KEY_A;
        else if (!strcmp(t, "B")) k |= KEY_B;
        else if (!strcmp(t, "X")) k |= KEY_X;
        else if (!strcmp(t, "Y")) k |= KEY_Y;
        else if (!strcmp(t, "L")) k |= KEY_L;
        else if (!strcmp(t, "R")) k |= KEY_R;
        else if (!strcmp(t, "ZL")) k |= KEY_ZL;
        else if (!strcmp(t, "ZR")) k |= KEY_ZR;
        else if (!strcmp(t, "UP")) k |= KEY_DUP;
        else if (!strcmp(t, "DOWN")) k |= KEY_DDOWN;
        else if (!strcmp(t, "LEFT")) k |= KEY_DLEFT;
        else if (!strcmp(t, "RIGHT")) k |= KEY_DRIGHT;
        else if (!strcmp(t, "SELECT")) k |= KEY_SELECT;
        else if (!strcmp(t, "START")) k |= KEY_START;
    }
    return k;
}

static void parse_script(void) {
    if (g_parsed) return;
    g_parsed = true;
    const char *sh = getenv("SS_SHOTS");
    if (sh && *sh) {
        char *dup = strdup(sh);
        char *sv = NULL;
        for (char *x = strtok_r(dup, ",", &sv); x && g_nshots < 256; x = strtok_r(NULL, ",", &sv))
            g_shots[g_nshots++] = atol(x);
        free(dup);
    }
    const char *od = getenv("SS_OUT");
    if (od && *od) g_outDir = od;
    if (g_nshots > 0) mkdir(g_outDir, 0777);

    const char *sc = getenv("SS_SCRIPT");
    if (!sc || !*sc) return;
    char *dup = strdup(sc);
    g_totalFrames = 0;
    char *sv = NULL;
    for (char *seg = strtok_r(dup, ";", &sv); seg && g_nseg < 2048; seg = strtok_r(NULL, ";", &sv)) {
        char *col = strchr(seg, ':');
        if (!col) continue;
        *col = 0;
        int nf = atoi(seg);
        if (nf <= 0) continue;
        g_segFrames[g_nseg] = nf;
        g_segKeys[g_nseg] = parse_keys(col + 1);
        g_totalFrames += nf;
        g_nseg++;
    }
    free(dup);
}

bool aptMainLoop(void) {
    parse_script();
    return g_frame < g_totalFrames;
}

void hidScanInput(void) {
    g_keysPrev = g_keysNow;
    g_keysNow = 0;
    long acc = 0;
    for (int i = 0; i < g_nseg; i++) {
        if (g_frame < acc + g_segFrames[i]) {
            g_keysNow = g_segKeys[i];
            break;
        }
        acc += g_segFrames[i];
    }
    g_frame++;
}

u32  hidKeysDown(void) { return g_keysNow & ~g_keysPrev; }
u32  hidKeysHeld(void) { return g_keysNow; }
void hidCircleRead(circlePosition *pos) { if (pos) { pos->dx = 0; pos->dy = 0; } }

u64 osGetTime(void) { return (u64)((g_frame * 1000) / 60); }
float osGet3DSliderState(void) { return 0.0f; }
void osSetSpeedupEnable(bool e) { (void)e; }
void gfxInitDefault(void) {}
void gfxSetWide(bool w) { (void)w; }
void gfxSet3D(bool e) { (void)e; }
void gfxExit(void) {}
void gspWaitForVBlank(void) {}
void *consoleInit(gfxScreen_t s, void *p) { (void)s; (void)p; return NULL; }

Result FSUSER_OpenFileDirectly(Handle *out, FS_ArchiveID id, FS_Path ap, FS_Path fp, u32 fl, u32 at) {
    (void)id;(void)ap;(void)fp;(void)fl;(void)at; *out = 1; return 0;
}
Result FSFILE_Close(Handle h) { (void)h; return 0; }
Result romfsMountFromFile(Handle h, u32 o, const char *n) { (void)h;(void)o;(void)n; return 0; }
Result romfsMountSelf(const char *n) { (void)n; return 0; }
Result romfsUnmount(const char *n) { (void)n; return 0; }
Result romfsInit(void) { return 0; }
Result romfsExit(void) { return 0; }

void *linearAlloc(size_t sz) { return calloc(1, sz); }
void  linearFree(void *p) { free(p); }
Result GSPGPU_FlushDataCache(const void *p, u32 sz) { (void)p;(void)sz; return 0; }
Result DSP_FlushDataCache(const void *p, u32 sz) { (void)p;(void)sz; return 0; }

bool C3D_TexInit(C3D_Tex *t, u16 w, u16 h, GPU_TEXCOLOR fmt) {
    t->width = w; t->height = h; t->fmt = fmt;
    t->size = (u32)w * (u32)h * (fmt == GPU_RGBA8 ? 4u : 2u);
    t->data = calloc(1, t->size);
    return t->data != NULL;
}
void C3D_TexDelete(C3D_Tex *t) { free(t->data); t->data = NULL; t->size = 0; }

/* ==================== PICA200 Software Framebuffer & PNG Dump ==================== */
static bool is_shot_frame(long f) {
    for (int i = 0; i < g_nshots; i++) if (g_shots[i] == f) return true;
    return false;
}

void C3D_AlphaBlend(int a, int b, int srcRGB, int dstRGB, int e, int f) {
    (void)a;(void)b;(void)srcRGB;(void)e;(void)f;
    g_additive = (dstRGB == GPU_ONE);
}

void C3D_FrameBegin(u8 f) {
    (void)f;
    g_skipDraw = !is_shot_frame(g_frame);
}

void C2D_SceneBegin(C3D_RenderTarget *t) { g_curScreen = t ? t->screen : 0; }

void C2D_TargetClear(C3D_RenderTarget *t, u32 c) {
    if (g_skipDraw || !t) return;
    float r = (c & 255) / 255.f, g = ((c >> 8) & 255) / 255.f, b = ((c >> 16) & 255) / 255.f;
    int W = t->screen ? 320 : 400;
    for (int y = 0; y < 240; y++) {
        for (int x = 0; x < W; x++) {
            float *p = t->screen ? g_fbBot[y][x] : g_fbTop[y][x];
            p[0] = r; p[1] = g; p[2] = b;
        }
    }
}

static inline int morton(int x, int y) {
    return (x & 1) | ((y & 1) << 1) | ((x & 2) << 1) | ((y & 2) << 2) | ((x & 4) << 2) | ((y & 4) << 3);
}

static void texel(const C3D_Tex *t, int x, int y, float out[4]) {
    if (!t || !t->data) { out[0]=out[1]=out[2]=out[3]=0; return; }
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    if (x >= t->width) x = t->width - 1;
    if (y >= t->height) y = t->height - 1;
    int tile = (y >> 3) * (t->width >> 3) + (x >> 3);
    int idx = tile * 64 + morton(x & 7, y & 7);
    const u8 *d = (const u8 *)t->data;
    if (t->fmt == GPU_RGBA8) {
        const u8 *p = d + idx * 4;
        out[0] = p[3] / 255.f; out[1] = p[2] / 255.f; out[2] = p[1] / 255.f; out[3] = p[0] / 255.f;
    } else if (t->fmt == GPU_RGBA4) {
        u16 v = ((const u16 *)d)[idx];
        out[0] = ((v >> 12) & 15) / 15.f; out[1] = ((v >> 8) & 15) / 15.f;
        out[2] = ((v >> 4) & 15) / 15.f; out[3] = (v & 15) / 15.f;
    } else {
        u16 v = ((const u16 *)d)[idx];
        out[0] = (v >> 11) / 31.f; out[1] = ((v >> 5) & 63) / 63.f; out[2] = (v & 31) / 31.f; out[3] = 1.0f;
    }
}

static inline void blend_px(int x, int y, const float c[4]) {
    int W = g_curScreen ? 320 : 400;
    if (x < 0 || y < 0 || x >= W || y >= 240) return;
    float *p = g_curScreen ? g_fbBot[y][x] : g_fbTop[y][x];
    if (g_additive) {
        for (int i = 0; i < 3; i++) { p[i] += c[i] * c[3]; if (p[i] > 1.f) p[i] = 1.f; }
    } else {
        for (int i = 0; i < 3; i++) p[i] = c[i] * c[3] + p[i] * (1.f - c[3]);
    }
}

bool C2D_DrawImageAt(C2D_Image img, float x, float y, float z, const C2D_ImageTint *tint, float sx, float sy) {
    (void)z;
    if (g_skipDraw || !img.tex || !img.subtex) return true;
    const Tex3DS_SubTexture *s = img.subtex;
    float w = s->width * sx, h = s->height * sy;
    if (fabsf(w) < 0.5f || fabsf(h) < 0.5f) return true;
    float tc[4] = { 1, 1, 1, 1 }, bl = 0.f;
    if (tint) {
        u32 c = tint->corners[0].color;
        tc[0] = (c & 255) / 255.f; tc[1] = ((c >> 8) & 255) / 255.f;
        tc[2] = ((c >> 16) & 255) / 255.f; tc[3] = ((c >> 24) & 255) / 255.f;
        bl = tint->corners[0].blend;
    }
    int SW = g_curScreen ? 320 : 400;
    int xa = (int)floorf(x), xb = (int)ceilf(x + fabsf(w));
    int ya = (int)floorf(y), yb = (int)ceilf(y + fabsf(h));
    if (xa < 0) xa = 0;
    if (xb > SW) xb = SW;
    if (ya < 0) ya = 0;
    if (yb > 240) yb = 240;
    for (int py = ya; py < yb; py++) {
        float fy = (py + 0.5f - y) / fabsf(h);
        if (h < 0) fy = 1.f - fy;
        if (fy < 0.f || fy > 1.f) continue;
        for (int px = xa; px < xb; px++) {
            float fx = (px + 0.5f - x) / fabsf(w);
            if (w < 0) fx = 1.f - fx;
            if (fx < 0.f || fx > 1.f) continue;
            float u = s->left + (s->right - s->left) * fx;
            float v = s->top + (s->bottom - s->top) * fy;
            float c[4];
            texel(img.tex, (int)(u * img.tex->width), (int)((1.0f - v) * img.tex->height), c);
            for (int i = 0; i < 3; i++) c[i] = c[i] * (1.f - bl) + tc[i] * bl;
            c[3] *= tc[3];
            if (c[3] > 0.004f) blend_px(px, py, c);
        }
    }
    return true;
}

bool C2D_DrawRectSolid(float x, float y, float z, float w, float h, u32 clr) {
    (void)z;
    if (g_skipDraw) return true;
    float c[4] = { (clr & 255) / 255.f, ((clr >> 8) & 255) / 255.f, ((clr >> 16) & 255) / 255.f, ((clr >> 24) & 255) / 255.f };
    if (c[3] < 0.004f) return true;
    int SW = g_curScreen ? 320 : 400;
    int xa = (int)floorf(x), xb = (int)ceilf(x + w), ya = (int)floorf(y), yb = (int)ceilf(y + h);
    if (xa < 0) xa = 0;
    if (xb > SW) xb = SW;
    if (ya < 0) ya = 0;
    if (yb > 240) yb = 240;
    for (int py = ya; py < yb; py++)
        for (int px = xa; px < xb; px++) blend_px(px, py, c);
    return true;
}

bool C2D_DrawRectangle(float x, float y, float z, float w, float h, u32 c0, u32 c1, u32 c2, u32 c3) {
    (void)z;
    if (g_skipDraw || w <= 0 || h <= 0) return true;
    int SW = g_curScreen ? 320 : 400;
    int xa = (int)floorf(x), xb = (int)ceilf(x + w), ya = (int)floorf(y), yb = (int)ceilf(y + h);
    if (xa < 0) xa = 0;
    if (xb > SW) xb = SW;
    if (ya < 0) ya = 0;
    if (yb > 240) yb = 240;
    u32 cc[4] = { c0, c1, c2, c3 };
    for (int py = ya; py < yb; py++) {
        float ty = (py + 0.5f - y) / h; if (ty < 0) ty = 0; if (ty > 1) ty = 1;
        for (int px = xa; px < xb; px++) {
            float tx = (px + 0.5f - x) / w; if (tx < 0) tx = 0; if (tx > 1) tx = 1;
            float wt[4] = { (1 - tx) * (1 - ty), tx * (1 - ty), (1 - tx) * ty, tx * ty };
            float c[4] = { 0, 0, 0, 0 };
            for (int k = 0; k < 4; k++) {
                c[0] += wt[k] * (cc[k] & 255) / 255.f;
                c[1] += wt[k] * ((cc[k] >> 8) & 255) / 255.f;
                c[2] += wt[k] * ((cc[k] >> 16) & 255) / 255.f;
                c[3] += wt[k] * ((cc[k] >> 24) & 255) / 255.f;
            }
            if (c[3] > 0.004f) blend_px(px, py, c);
        }
    }
    return true;
}

void C3D_FrameEnd(u8 f) {
    (void)f;
    if (g_skipDraw) return;
    const char *prefix = getenv("SS_SHOT_PREFIX");
    if (!prefix || !*prefix) prefix = "shot";
    bool topOnly = getenv("SS_SHOT_TOP_ONLY") != NULL;
    char path[384];
    if (topOnly) {
        static u8 out[240 * 400 * 3];
        for (int y = 0; y < 240; y++)
            for (int x = 0; x < 400; x++)
                for (int c = 0; c < 3; c++) {
                    float v = g_fbTop[y][x][c];
                    out[(y * 400 + x) * 3 + c] = (u8)(v < 0 ? 0 : (v > 1 ? 255 : v * 255.f));
                }
        snprintf(path, sizeof path, "%s/%s_f%04ld.png", g_outDir, prefix, g_frame);
        stbi_write_png(path, 400, 240, 3, out, 400 * 3);
    } else {
        static u8 out[240 * 720 * 3];
        for (int y = 0; y < 240; y++)
            for (int x = 0; x < 720; x++) {
                float *p = (x < 400) ? g_fbTop[y][x] : g_fbBot[y][x - 400];
                for (int c = 0; c < 3; c++) {
                    float v = p[c];
                    out[(y * 720 + x) * 3 + c] = (u8)(v < 0 ? 0 : (v > 1 ? 255 : v * 255.f));
                }
            }
        snprintf(path, sizeof path, "%s/%s_f%04ld.png", g_outDir, prefix, g_frame);
        stbi_write_png(path, 720, 240, 3, out, 720 * 3);
    }
}
