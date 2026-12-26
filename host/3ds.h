#pragma once
// Native Linux PC host shim for libctru (modeled after hk3ds-src/host/3ds.h)
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

typedef uint8_t  u8;  typedef uint16_t u16; typedef uint32_t u32; typedef uint64_t u64;
typedef int8_t   s8;  typedef int16_t  s16; typedef int32_t  s32; typedef int64_t  s64;
typedef s32 Result;
typedef u32 Handle;

#define R_SUCCEEDED(r) ((r) >= 0)
#define R_FAILED(r)    ((r) < 0)

enum {
    KEY_A      = 1 << 0,  KEY_B      = 1 << 1,  KEY_SELECT = 1 << 2,  KEY_START  = 1 << 3,
    KEY_DRIGHT = 1 << 4,  KEY_DLEFT  = 1 << 5,  KEY_DUP    = 1 << 6,  KEY_DDOWN  = 1 << 7,
    KEY_R      = 1 << 8,  KEY_L      = 1 << 9,  KEY_X      = 1 << 10, KEY_Y      = 1 << 11,
    KEY_ZL     = 1 << 14, KEY_ZR     = 1 << 15, KEY_TOUCH  = 1 << 20,
};

typedef struct { s16 dx, dy; } circlePosition;
typedef enum { GFX_TOP = 0, GFX_BOTTOM = 1 } gfxScreen_t;
typedef enum { GFX_LEFT = 0, GFX_RIGHT = 1 } gfx3dSide_t;
typedef enum { ARCHIVE_SDMC = 9 } FS_ArchiveID;
typedef enum { PATH_EMPTY = 1, PATH_ASCII = 3 } FS_PathType;
typedef struct { FS_PathType type; u32 size; const void *data; } FS_Path;
#define FS_OPEN_READ 1

static inline FS_Path fsMakePath(FS_PathType t, const void *p) {
    FS_Path r = { t, p ? (u32)strlen((const char *)p) : 0, p }; return r;
}

Result FSUSER_OpenFileDirectly(Handle *out, FS_ArchiveID id, FS_Path ap, FS_Path fp, u32 flags, u32 attr);
Result FSFILE_Close(Handle h);
Result romfsMountFromFile(Handle h, u32 off, const char *name);
Result romfsMountSelf(const char *name);
Result romfsUnmount(const char *name);
Result romfsInit(void);
Result romfsExit(void);

void hidScanInput(void);
u32  hidKeysDown(void);
u32  hidKeysHeld(void);
void hidCircleRead(circlePosition *pos);
bool aptMainLoop(void);

void gfxInitDefault(void);
void gfxSetWide(bool w);
void gfxSet3D(bool e);
void gfxExit(void);
void gspWaitForVBlank(void);
void *consoleInit(gfxScreen_t s, void *p);
void osSetSpeedupEnable(bool e);
float osGet3DSliderState(void);
u64  osGetTime(void);

void *linearAlloc(size_t sz);
void  linearFree(void *p);
Result GSPGPU_FlushDataCache(const void *p, u32 sz);
Result DSP_FlushDataCache(const void *p, u32 sz);

// NDSP no-op stubs for headless PC host
typedef enum { NDSP_OUTPUT_STEREO = 1 } ndspOutputMode;
typedef enum { NDSP_INTERP_LINEAR = 1 } ndspInterpType;
typedef enum { NDSP_FORMAT_MONO_PCM16 = 1, NDSP_FORMAT_STEREO_PCM16 = 2 } ndspFormat;
enum { NDSP_WBUF_DONE = 3 };
typedef struct {
    union { void *data_vaddr; s16 *data_pcm16; };
    u32 nsamples;
    int status;
} ndspWaveBuf;

static inline Result ndspInit(void) { return -1; }
static inline void ndspExit(void) {}
static inline void ndspSetOutputMode(int m) { (void)m; }
static inline void ndspChnReset(int c) { (void)c; }
static inline void ndspChnSetInterp(int c, int i) { (void)c; (void)i; }
static inline void ndspChnSetRate(int c, float r) { (void)c; (void)r; }
static inline void ndspChnSetFormat(int c, int f) { (void)c; (void)f; }
static inline void ndspChnSetMix(int c, float *m) { (void)c; (void)m; }
static inline void ndspChnWaveBufAdd(int c, ndspWaveBuf *b) { (void)c; b->status = NDSP_WBUF_DONE; }
static inline void ndspChnWaveBufClear(int c) { (void)c; }

FILE *host_fopen(const char *path, const char *mode);
int   host_stat(const char *path, struct stat *st);
int   host_mkdir(const char *path, mode_t mode);
long  host_frame(void);

#define fopen(p, m) host_fopen(p, m)
#define stat(p, s)  host_stat(p, s)
#define mkdir(p, m) host_mkdir(p, m)
