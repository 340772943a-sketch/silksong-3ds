#pragma once
// Native Linux PC host shim for citro2d / citro3d (modeled after hk3ds-src/host/citro2d.h)
#include "3ds.h"

#define C3D_DEFAULT_CMDBUF_SIZE 0x40000
#define C3D_FRAME_SYNCDRAW 0

typedef enum { GPU_RGBA8 = 0, GPU_RGB565 = 1, GPU_RGBA4 = 2 } GPU_TEXCOLOR;
typedef enum { GPU_LINEAR = 1 } GPU_TEXTURE_FILTER_PARAM;
typedef enum { GPU_CLAMP_TO_EDGE = 0 } GPU_TEXTURE_WRAP_PARAM;
typedef enum { GPU_ALWAYS = 1, GPU_WRITE_COLOR = 1 } GPU_TESTFUNC;
typedef enum { GPU_BLEND_ADD = 0, GPU_SRC_ALPHA = 1, GPU_ONE = 2, GPU_ONE_MINUS_SRC_ALPHA = 3 } GPU_BLEND;

typedef struct {
    u16 width, height;
    u32 size;
    void *data;
    GPU_TEXCOLOR fmt;
} C3D_Tex;

typedef struct {
    u16 width, height;
    float left, top, right, bottom;
} Tex3DS_SubTexture;

typedef struct {
    C3D_Tex *tex;
    const Tex3DS_SubTexture *subtex;
} C2D_Image;

typedef struct { u32 color; float blend; } C2D_Tint;
typedef struct { C2D_Tint corners[4]; } C2D_ImageTint;
typedef struct { int screen; } C3D_RenderTarget;
typedef void *C2D_Font;
typedef void *C2D_TextBuf;
typedef struct { float w, h; } C2D_Text;
#define C2D_WithColor 1

static inline u32 C2D_Color32(u8 r, u8 g, u8 b, u8 a) {
    return (u32)r | ((u32)g << 8) | ((u32)b << 16) | ((u32)a << 24);
}
static inline void C2D_PlainImageTint(C2D_ImageTint *t, u32 c, float b) {
    for (int i = 0; i < 4; i++) { t->corners[i].color = c; t->corners[i].blend = b; }
}

static inline bool C3D_Init(size_t s) { (void)s; return true; }
static inline void C3D_Fini(void) {}
static inline void C3D_DepthTest(bool e, int f, int m) { (void)e; (void)f; (void)m; }
void C3D_AlphaBlend(int a, int b, int c, int d, int e, int f);
void C3D_FrameBegin(u8 f);
void C3D_FrameEnd(u8 f);
static inline void C3D_FrameSync(void) {}
static inline void C3D_RenderTargetDelete(C3D_RenderTarget *t) { free(t); }

bool C3D_TexInit(C3D_Tex *t, u16 w, u16 h, GPU_TEXCOLOR fmt);
void C3D_TexDelete(C3D_Tex *t);
static inline void C3D_TexSetFilter(C3D_Tex *t, int a, int b) { (void)t;(void)a;(void)b; }
static inline void C3D_TexSetWrap(C3D_Tex *t, int a, int b) { (void)t;(void)a;(void)b; }

static inline bool C2D_Init(size_t m) { (void)m; return true; }
static inline void C2D_Prepare(void) {}
static inline void C2D_Fini(void) {}
static inline void C2D_Flush(void) {}
static inline C3D_RenderTarget *C2D_CreateScreenTarget(gfxScreen_t s, gfx3dSide_t side) {
    (void)side; C3D_RenderTarget *t = calloc(1, sizeof *t); t->screen = s; return t;
}
void C2D_TargetClear(C3D_RenderTarget *t, u32 c);
void C2D_SceneBegin(C3D_RenderTarget *t);

bool C2D_DrawImageAt(C2D_Image im, float x, float y, float z, const C2D_ImageTint *t, float sx, float sy);
bool C2D_DrawRectSolid(float x, float y, float z, float w, float h, u32 c);
bool C2D_DrawRectangle(float x, float y, float z, float w, float h, u32 c0, u32 c1, u32 c2, u32 c3);
static inline bool C2D_DrawCircleSolid(float x, float y, float z, float r, u32 c) {
    (void)x;(void)y;(void)z;(void)r;(void)c; return true;
}

static inline C2D_Font C2D_FontLoad(const char *p) { (void)p; return (C2D_Font)1; }
static inline C2D_TextBuf C2D_TextBufNew(size_t n) { (void)n; return (C2D_TextBuf)1; }
static inline void C2D_TextBufClear(C2D_TextBuf b) { (void)b; }
static inline void C2D_TextFontParse(C2D_Text *t, C2D_Font f, C2D_TextBuf b, const char *s) {
    (void)f;(void)b; t->w = s ? (float)strlen(s) * 8.0f : 0.0f; t->h = 16.0f;
}
static inline void C2D_TextOptimize(C2D_Text *t) { (void)t; }
static inline void C2D_TextGetDimensions(const C2D_Text *t, float sx, float sy, float *w, float *h) {
    if (w) *w = t->w * sx;
    if (h) *h = t->h * sy;
}
static inline void C2D_DrawText(const C2D_Text *t, u32 fl, float x, float y, float z, float sx, float sy, u32 c) {
    (void)t;(void)fl;(void)x;(void)y;(void)z;(void)sx;(void)sy;(void)c;
}
