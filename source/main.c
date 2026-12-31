// Silksong 3DS HD (ss3ds) - Demo v0.5
// Features:
//   - Official 50 Hz HeroController physics + CameraLockArea + room gates
//   - 4 Real Rooms: tut_01 -> tut_02 -> tut_03 (Mossbone Mother Boss) -> bonetown
//   - Real Enemy & Boss Sprites (enemies.spr): MossBone Fly, MossBone Crawler, Mossbone Mother
//   - Real Bottom-Screen Maps for all 4 rooms (ss_maps.spr) - ZERO hand-drawn UI
//   - Real Silksong OGG/Vorbis BGM & PCM SFX via NDSP (ss_audio.c)
//   - True Stereoscopic 3D with live slider switching + floating HUD
#include <3ds.h>
#include <citro2d.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <sys/stat.h>
#include "ss_audio.h"
#include "ss_lang.h"
#include "ss_video.h"
#include "pd_defaults.h"
#include "long_rooms.h"

static bool resolve_gate_target(const char *raw, char *out, size_t outSz) {
    if (!raw || !raw[0] || raw[0] == '[') return false;
    char p[96];
    struct stat st;
    snprintf(p, sizeof p, "romfs:/rooms/%s.room", raw);
    if (stat(p, &st) == 0) {
        snprintf(out, outSz, "%s", raw);
        return true;
    }
    size_t rl = strlen(raw);
    if (rl >= 15) {
        for (int i = 0; i < NUM_LONG_ROOMS; i++) {
            if (!strncmp(LONG_ROOMS[i], raw, rl)) {
                snprintf(p, sizeof p, "romfs:/rooms/%s.room", LONG_ROOMS[i]);
                if (stat(p, &st) == 0) {
                    snprintf(out, outSz, "%s", LONG_ROOMS[i]);
                    return true;
                }
            }
        }
    }
    return false;
}

static bool resolve_gate_full(const char *srcRoom, const char *gateName,
                              const char *rawTarget, const char *rawEntry,
                              char *outTarget, size_t outTargetSz,
                              char *outEntry, size_t outEntrySz) {
    FILE *lg = fopen("romfs:/rooms/long_gates.txt", "rb");
    if (lg) {
        char line[192], s[48], gn[32], t[48], e[40];
        while (fgets(line, sizeof line, lg)) {
            if (sscanf(line, "%47s %31s %47s %39s", s, gn, t, e) == 4) {
                if (!strcmp(s, srcRoom) && !strcmp(gn, gateName)) {
                    fclose(lg);
                    char p[96];
                    struct stat st;
                    snprintf(p, sizeof p, "romfs:/rooms/%s.room", t);
                    if (stat(p, &st) == 0) {
                        snprintf(outTarget, outTargetSz, "%s", t);
                        snprintf(outEntry, outEntrySz, "%s", (e[0] == '-' && e[1] == '\0') ? "" : e);
                        return true;
                    }
                    break;
                }
            }
        }
        fclose(lg);
    }
    if (resolve_gate_target(rawTarget, outTarget, outTargetSz)) {
        snprintf(outEntry, outEntrySz, "%s", rawEntry ? rawEntry : "");
        return true;
    }
    /* Safe exit fallback for interior rooms whose exterior PC room was cut/unbaked */
    if (!strcmp(srcRoom, "bay_island_tavern_interior") && (!strcmp(gateName, "left1") || !strcmp(gateName, "left2"))) {
        snprintf(outTarget, outTargetSz, "%s", "bay_island");
        snprintf(outEntry, outEntrySz, "%s", "");
        return true;
    }
    return false;
}

#ifdef SS_HD
#define SS3DS_DATAFILE "ss3ds_hd.romfs"
#else
#define SS3DS_DATAFILE "ss3ds.romfs"
#endif

int hk_zlib_uncompress(void *out, unsigned int *outLen, const void *src, unsigned int srcLen);

#define TOP_W 400
#define TOP_H 240
#define BOT_W 320
#define BOT_H 240
#define PPU   16.0f
#define MAX_LAYERS 8
#define FIXED_DT   0.02f

/* Official HeroController constants (heroloading_assets_all.bundle) */
#define SS_RUN_SPEED           8.25f
#define SS_QUICKENING_RUN_SPEED 11.50f
#define SS_JUMP_SPEED          18.6f
#define SS_MIN_JUMP_SPEED      3.0f
#define SS_JUMP_STEPS          8
#define SS_JUMP_STEPS_MIN      2
#define SS_AIR_HANG_GRAVITY    0.10f
#define SS_GRAVITY             45.0f
#define SS_DASH_SPEED          28.0f
#define SS_DASH_TIME           0.10f
#define SS_AIR_DASH_TIME       0.02f
#define SS_DASH_COOLDOWN       0.425f
#define SS_DASH_QUEUE_STEPS    10
#define SS_MAX_FALL            30.0f
#define SS_FLOAT_SPEED         -3.0f
#define SS_WJ_KICKOFF          25.0f
#define SS_WALLSLIDE_STICK     0.15f
#define SS_WALLCLING_CD        0.30f
#define SS_WALLSLIDE_MAX       -5.5f
#define SS_BIG_FALL_TIME       0.95f
#define SS_HARD_LAND_TIME      0.55f
#define SS_RECOIL_HOR_VEL      3.75f
#define SS_DOWNSPIKE_REBOUND   20.0f

static float g_stereo = 0.0f;
static float g_slider = 0.0f;
static float g_uiClock = 0.0f;
static float g_physAcc = 0.0f;
static bool  g_bufJump = false, g_bufDash = false, g_bufSlash = false, g_bufSkill = false, g_bufAbility = false;
static float g_fadeT = 0.0f;
static float g_hitstopT = 0.0f;
static float g_currencyT = 0.0f;
static float g_gateCd = 0.0f;
static bool  g_menuOpen = false;
static int   g_menuTab = 1;       /* 0 = Inventory, 1 = Crests & Tools, 2 = World Map, 3 = Journal */
static int   g_toolSel = 0;
static int   g_invSel = 0;        /* 0..8 on Inventory tab */
static int   g_jrnSel = 0;        /* 0..15 on Journal tab */
static int   g_totalKills = 0;
static float g_mapPanX = 0.0f, g_mapPanY = 0.0f;
static char  g_visitedRooms[64][24];
static int   g_roomsVisited = 0;

static inline float stereo_dx(float F) {
    if (g_stereo == 0.0f) return 0.0f;
    float d = 1.0f - F; // Authentic 3DS depth: F<1 background recedes INTO screen (+), F=1 gameplay at screen (0), F>1 foreground pops OUT (-)
    if (d < -0.65f) d = -0.65f;
    if (d > 1.0f) d = 1.0f;
    return g_stereo * d;
}

static u16 rd16(const u8 **p) { u16 v; memcpy(&v, *p, 2); *p += 2; return v; }
static s16 rds16(const u8 **p) { s16 v; memcpy(&v, *p, 2); *p += 2; return v; }
static u32 rd32(const u8 **p) { u32 v; memcpy(&v, *p, 4); *p += 4; return v; }
static float rdf32(const u8 **p) { float v; memcpy(&v, *p, 4); *p += 4; return v; }

static u8 *read_all(const char *path, size_t *out_sz) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz <= 0) { fclose(f); return NULL; }
    u8 *b = malloc((size_t)sz);
    if (!b) { fclose(f); return NULL; }
    size_t n = fread(b, 1, (size_t)sz, f);
    fclose(f);
    if (out_sz) *out_sz = n;
    return b;
}

/* ==================== Chinese BCFNT Font & User Settings ==================== */
static C2D_Font g_zhFont;
static C2D_TextBuf g_txtDraw, g_txtMeasure;

static const float FONT_SCALES[5] = { 0.85f, 1.00f, 1.15f, 1.30f, 1.45f };
static int   g_fontSizeIdx = 1; /* default 100% */
static float g_fontScale   = 1.00f;

typedef enum {
    ACT_JUMP = 0, ACT_ATTACK, ACT_BIND, ACT_DASH, ACT_SKILL, ACT_ABILITY, ACT_TOOL, ACT_COUNT
} BindAction;
static const u32 DEFAULT_BINDS[ACT_COUNT] = {
    KEY_B, KEY_Y, KEY_A, KEY_R, KEY_X, KEY_L, KEY_ZR
};
static const u32 REMAPPABLE_KEYS[8] = {
    KEY_A, KEY_B, KEY_X, KEY_Y, KEY_L, KEY_R, KEY_ZL, KEY_ZR
};
static u32 g_binds[ACT_COUNT] = {
    KEY_B, KEY_Y, KEY_A, KEY_R, KEY_X, KEY_L, KEY_ZR
};

static bool g_pauseOpen  = false;
static int  g_pausePage  = 0;   /* 0 = Original Pause Menu, 1 = Options, 2 = Key Bindings */
static int  g_pauseSel   = 0;   /* 0..2 on page 0 */
static int  g_optSel     = 0;   /* 0..4 on page 1 */
static int  g_bindSel    = 0;   /* 0..7 on page 2 */
static bool g_rebindWait = false;

static const char *key_btn_name(u32 mask) {
    if (mask == KEY_A)  return "A";
    if (mask == KEY_B)  return "B";
    if (mask == KEY_X)  return "X";
    if (mask == KEY_Y)  return "Y";
    if (mask == KEY_L)  return "L";
    if (mask == KEY_R)  return "R";
    if (mask == KEY_ZL) return "ZL";
    if (mask == KEY_ZR) return "ZR";
    return "?";
}

static bool key_is_valid_bind(u32 mask) {
    for (int i = 0; i < 8; i++) if (REMAPPABLE_KEYS[i] == mask) return true;
    return false;
}

static bool key_is_bound(u32 mask) {
    for (int i = 0; i < ACT_COUNT; i++) if (g_binds[i] == mask) return true;
    return false;
}

static void bind_set_swap(int act, u32 newKey) {
    if (act < 0 || act >= ACT_COUNT || !key_is_valid_bind(newKey)) return;
    if (g_binds[act] == newKey) return;
    for (int j = 0; j < ACT_COUNT; j++) {
        if (j != act && g_binds[j] == newKey) {
            g_binds[j] = g_binds[act];
            break;
        }
    }
    g_binds[act] = newKey;
}

static void binds_reset_defaults(void) {
    for (int i = 0; i < ACT_COUNT; i++) g_binds[i] = DEFAULT_BINDS[i];
}

static const char *settings_path(void) {
#ifdef __HOST__
    const char *env = getenv("SS_SETTINGS_FILE");
    return (env && *env) ? env : "/tmp/ss3ds_host_settings.txt";
#else
    return "sdmc:/3ds/ss3ds/settings.txt";
#endif
}

static void settings_save(void) {
#ifndef __HOST__
    mkdir("sdmc:/3ds", 0777);
    mkdir("sdmc:/3ds/ss3ds", 0777);
#endif
    FILE *f = fopen(settings_path(), "wb");
    if (!f) return;
    fprintf(f, "lang %d\n", (int)g_lang);
    fprintf(f, "font %d\n", g_fontSizeIdx);
    for (int i = 0; i < ACT_COUNT; i++) fprintf(f, "bind %d %u\n", i, (unsigned)g_binds[i]);
    fclose(f);
}

static void settings_load(void) {
    FILE *f = fopen(settings_path(), "rb");
    if (!f) return;
    char line[96];
    u32 pending[ACT_COUNT];
    bool hasPending[ACT_COUNT] = { false };
    while (fgets(line, sizeof line, f)) {
        int lv = 0, fv = 0, act = 0;
        unsigned key = 0;
        if (sscanf(line, "lang %d", &lv) == 1 && lv >= 0 && lv < LANG_COUNT) {
            ss_lang_set((SsLang)lv);
        } else if (sscanf(line, "font %d", &fv) == 1) {
            if (fv < 0) fv = 0;
            if (fv > 4) fv = 4;
            g_fontSizeIdx = fv;
            g_fontScale = FONT_SCALES[g_fontSizeIdx];
        } else if (sscanf(line, "bind %d %u", &act, &key) == 2 && act >= 0 && act < ACT_COUNT && key_is_valid_bind((u32)key)) {
            pending[act] = (u32)key;
            hasPending[act] = true;
        }
    }
    fclose(f);
    for (int i = 0; i < ACT_COUNT; i++) {
        if (hasPending[i]) bind_set_swap(i, pending[i]);
    }
}

static void zh_font_init(const char *path) {
    g_zhFont = C2D_FontLoad(path);
#ifdef __3DS__
    if (!g_zhFont) {
        u8 reg = CFG_REGION_USA;
        if (R_SUCCEEDED(CFGU_SecureInfoGetRegion(&reg))) {
            g_zhFont = C2D_FontLoadSystem((CFG_Region)reg);
        }
    }
    if (!g_zhFont) g_zhFont = C2D_FontLoadSystem(CFG_REGION_USA);
    if (!g_zhFont) g_zhFont = C2D_FontLoadSystem(CFG_REGION_EUR);
    if (!g_zhFont) g_zhFont = C2D_FontLoadSystem(CFG_REGION_JPN);
    if (!g_zhFont) g_zhFont = C2D_FontLoadSystem(CFG_REGION_KOR);
#endif
    g_txtDraw = C2D_TextBufNew(8192);
    g_txtMeasure = C2D_TextBufNew(512);
}

static inline void zh_parse(C2D_Text *t, C2D_TextBuf buf, const char *str) {
    if (g_zhFont) C2D_TextFontParse(t, g_zhFont, buf, str);
    else          C2D_TextParse(t, buf, str);
}

static void zh_draw(const char *str, float x, float y, float scale, u32 color) {
    if (!g_txtDraw || !str || !*str) return;
    float sc = scale * g_fontScale;
    C2D_Text t;
    zh_parse(&t, g_txtDraw, str);
    C2D_TextOptimize(&t);
    C2D_DrawText(&t, C2D_WithColor, floorf(x), floorf(y), 0.90f, sc, sc, color);
}

static void zh_draw_centered(const char *str, float cx, float y, float scale, u32 color) {
    if (!g_txtDraw || !str || !*str) return;
    float sc = scale * g_fontScale;
    C2D_Text t;
    zh_parse(&t, g_txtDraw, str);
    C2D_TextOptimize(&t);
    float w = 0, h = 0;
    C2D_TextGetDimensions(&t, sc, sc, &w, &h);
    if (w > TOP_W - 20.0f && w > 1.0f) {
        sc *= (TOP_W - 20.0f) / w;
        C2D_TextGetDimensions(&t, sc, sc, &w, &h);
    }
    C2D_DrawText(&t, C2D_WithColor, floorf(cx - w * 0.5f), floorf(y), 0.92f, sc, sc, color);
}

// UTF-8 word/CJK line wrapper using dedicated g_txtMeasure buffer (ZERO overflow!)
static void zh_draw_wrapped(const char *str, float x, float y, float maxW, float scale, float lineH, u32 color) {
    if (!g_txtDraw || !g_txtMeasure || !str || !*str) return;
    float sc = scale * g_fontScale;
    float lh = lineH * (g_fontScale > 1.0f ? g_fontScale : 1.0f);
    char line[256];
    int li = 0;
    const char *p = str;
    float cy = y;
    while (*p) {
        if (*p == '\n') {
            line[li] = 0;
            if (li > 0) zh_draw(line, x, cy, scale, color);
            li = 0; cy += lh; p++;
            continue;
        }
        int clen = 1;
        u8 c0 = (u8)*p;
        if ((c0 & 0xE0) == 0xC0) clen = 2;
        else if ((c0 & 0xF0) == 0xE0) clen = 3;
        else if ((c0 & 0xF8) == 0xF0) clen = 4;
        if (li + clen >= (int)sizeof(line) - 1) {
            line[li] = 0; zh_draw(line, x, cy, scale, color); li = 0; cy += lh;
        }
        memcpy(line + li, p, clen);
        li += clen; line[li] = 0;
        C2D_TextBufClear(g_txtMeasure);
        C2D_Text t; float w = 0, h = 0;
        zh_parse(&t, g_txtMeasure, line);
        C2D_TextGetDimensions(&t, sc, sc, &w, &h);
        if (w > maxW && li > clen) {
            int cut = li - clen;
            if (c0 < 0x80) {
                for (int k = cut; k > 0; k--) {
                    if (line[k] == ' ') { cut = k; break; }
                }
            }
            char tmp = line[cut]; line[cut] = 0;
            zh_draw(line, x, cy, scale, color);
            line[cut] = tmp;
            int rem = li - cut;
            while (rem > 0 && line[cut] == ' ') { cut++; rem--; }
            memmove(line, line + cut, rem);
            li = rem; line[li] = 0;
            cy += lh;
        }
        p += clen;
    }
    if (li > 0) { line[li] = 0; zh_draw(line, x, cy, scale, color); }
}

/* ==================== 8 Official Crests & Tools ==================== */
typedef struct {
    const char *id, *name, *bonus;
    float speedMul, jumpMul, dashCdMul, slashDur, dmgMul, skillMul, waterSpeedMul;
    int extraJumps, silkBonus, skillCostDelta;
} Crest;
static const Crest CRESTS[] = {
    { "Hunter",     "猎手纹章",   "均衡 · 经典劈砍",       1.00f, 1.00f, 1.00f, 0.18f, 1.00f, 1.00f, 1.00f, 0, 0,  0 },
    { "Reaper",     "收割者纹章", "厚重 · 伤害+20% 丝+1",  0.92f, 0.98f, 1.08f, 0.20f, 1.20f, 1.00f, 1.00f, 0, 1,  0 },
    { "Wanderer",   "漫游者纹章", "迅捷 · 移速+16% 速斩",  1.16f, 1.04f, 0.85f, 0.12f, 1.00f, 1.00f, 1.00f, 0, 0,  0 },
    { "Warrior",    "野兽纹章",   "狂暴 · 伤害+25% 冲刺↓", 1.12f, 1.06f, 0.72f, 0.18f, 1.25f, 1.00f, 1.00f, 0, 0,  0 },
    { "Witch",      "巫女纹章",   "空灵 · 额外一段跳",     1.02f, 1.06f, 0.96f, 0.18f, 1.00f, 1.10f, 1.00f, 1, 0,  0 },
    { "Toolmaster", "建筑师纹章", "巧匠 · 技+25% 耗丝-1",  0.98f, 1.00f, 0.90f, 0.18f, 1.00f, 1.25f, 1.00f, 0, 0, -1 },
    { "Spell",      "萨满纹章",   "织法 · 灵丝技+40% 丝+1",1.00f, 1.02f, 0.95f, 0.18f, 0.90f, 1.40f, 1.00f, 0, 1,  0 },
    { "Seafarer",   "航海者纹章", "潮汐 · 水面+35% 伤+10%",1.10f, 1.05f, 0.88f, 0.17f, 1.10f, 1.05f, 1.35f, 0, 0,  0 },
};
#define NUM_CRESTS ((int)(sizeof(CRESTS)/sizeof(CRESTS[0])))
static int g_crest = 0;

typedef struct { const char *name, *desc; float speedAdd, jumpAdd, dashCdMul; int extraJumps; bool floatCloak, equipped; } Tool;
// Authentic Silksong New Game: 0 tools equipped at start (PlayerData.SetupNewPlayerData)
static Tool TOOLS[] = {
    { "疾行之靴", "移速 +18%", 0.18f, 0.0f, 1.0f, 0, false, false },
    { "漂浮披风", "滞空滑翔",   0.0f, 0.0f, 1.0f, 0, true,  false },
    { "织者脚链", "冲刺冷却↓",  0.0f, 0.0f, 0.65f, 0, false, false },
    { "碎壳面具", "生命上限+2", 0.0f, 0.0f, 1.0f, 0, false, false },
    { "飞翼酿剂", "跳跃 +12%",  0.0f, 0.12f, 1.0f, 0, false, false },
    { "罗盘针",   "地图定位",   0.0f, 0.0f, 1.0f, 0, false, false },
};
#define NUM_TOOLS ((int)(sizeof(TOOLS)/sizeof(TOOLS[0])))

/* ==================== HKSP Sprite Sheets ==================== */
typedef struct {
    u16 page, x, y, w, h;
    s16 ox, oy;
    Tex3DS_SubTexture sub;
    C2D_Image img;
} Frame;

typedef struct { char name[32]; float fps; u8 wrap, loopStart; u16 first, count; } Anim;

typedef struct {
    int npages, nframes, nanims, nnames;
    C3D_Tex *pages;
    Frame *frames;
    Anim *anims;
    u16 *animFrames;
    char (*names)[32];
    u16 *nameFrame;
} SpriteSet;

static SpriteSet S_HORNET, S_UI, S_MAPS, S_ENEMY, S_ENEMY_WORLD, S_FX, S_VFX, S_JOURNAL, S_PROPS, S_TITLE, S_HUDSILK, S_BARRIER, S_COCOON, S_EXTRA, S_COLLECT, S_NPCS;
static float g_splashT = 2.2f;       // Official Team Cherry opening logo splash (ZH/EN)
static float g_saveIconT = 0.0f;     // Official auto-save checkpoint indicator timer
static float g_upgPopT = 0.0f;       // Official Spool / Mask / Ability upgrade popup timer
static int   g_upgPopKind = 0;       // 1=spool, 2=mask, 3=skill, 4=crest/ability
static char  g_upgPopTitle[160] = "";
static float g_colMsgT = 0.0f;       // Official CollectableUIMsg bottom-left card timer
static char  g_colMsgIcon[32] = "";
static char  g_colMsgTitle[80] = "";
static char  g_colMsgSub[80] = "";
static int   g_pickupIdx = -1;       // Hornet 3-phase Collect Normal/Stand animation state
static int   g_pickupPhase = 0;
static float g_pickupT = 0.0f;
static int   g_pickupAnim = 0;       // 0=Collect Normal 1/2/3, 1=Collect Stand 1/2/3
typedef struct { bool active; float x, y, t, dur, maxSc; } WaveFX;
typedef struct { bool active; float x, y, vx, vy, t; } FlyingFlea;
#define MAX_WAVES 8
#define MAX_FLEAS_FLY 4
static WaveFX g_waves[MAX_WAVES];
static FlyingFlea g_flyFleas[MAX_FLEAS_FLY];

static void show_col_msg(const char *icon, const char *title, const char *sub) {
    snprintf(g_colMsgIcon, sizeof g_colMsgIcon, "%s", icon ? icon : "relic");
    snprintf(g_colMsgTitle, sizeof g_colMsgTitle, "%s", title ? title : "");
    snprintf(g_colMsgSub, sizeof g_colMsgSub, "%s", sub ? sub : "");
    g_colMsgT = 3.2f;
}

static void spawn_wave_fx(float x, float y, float maxSc) {
    for (int i = 0; i < MAX_WAVES; i++) {
        if (!g_waves[i].active) {
            g_waves[i] = (WaveFX){ true, x, y, 0.0f, 0.42f, maxSc };
            return;
        }
    }
}

static void spawn_flea_fly(float x, float y) {
    for (int i = 0; i < MAX_FLEAS_FLY; i++) {
        if (!g_flyFleas[i].active) {
            g_flyFleas[i] = (FlyingFlea){ true, x, y, 6.5f, 10.5f, 0.0f };
            return;
        }
    }
}
static float g_actCardT = 0.0f;      // Official Act I / II / III chapter title card timer
static char  g_actCardNum[32] = "";
static char  g_actCardSub[64] = "";

// Official Silksong per-chunk HUD Silk winding/consuming animation state (0=idle, +1=winding up, -1=consuming)
static int   g_silkPrevHud = -1;
static int   g_silkChunkAnim[18];
static float g_silkChunkT[18];
static float g_bindOrbT = 0.0f;
static int g_tutStep = 0; /* 0=Move, 1=Jump, 2=Attack, 3=Bind, 4=Done */
static float g_tutStartX = 0.0f;
static float g_wakeT = 0.0f;      /* >0 during tut_01 Tutorial Intro Cutscene (0..3.2s) */
static bool  g_wakeNeedleSfx = false;
static bool  g_wakePending = false;

/* Playable Story Sequence Bitflags & State */
#define STORY_TUT01_WEAK     (1u << 0)
#define STORY_TUT03_WEAK     (1u << 1)
#define STORY_TUT04_CHAPEL   (1u << 2)
#define STORY_BONETOWN_WEAK  (1u << 3)
#define STORY_BELLTOWN_HAUNT (1u << 4)
#define STORY_CITADEL_ARRIVE (1u << 5)
#define STORY_LACE_INTRO     (1u << 6)
#define STORY_ACT3_INTRO     (1u << 7)
#define STORY_ENDING_A       (1u << 8)
#define STORY_MET_SHAKRA     (1u << 9)

static u32   g_storyFlags = 0;
static float g_weakT = 0.0f;      /* >0: Hornet staggered/weak but playable */
static float g_weakShakeCd = 0.0f;
static int   g_weakMode = 0;      /* 0=none, 1=short tremor, 2=bonetown weak walk */
static float g_faintT = 0.0f;     /* >0: bonetown collapse -> fade -> Chapel Maid wakeup */
static int   g_storyDlgStage = 0; /* 1..4 chains BB_CARETAKER_MEET_1..3 -> New Objective */
static u32   g_mapsOwnedMask = 0; /* bit i = owns map for region id i (0..15) */
static float g_bugCryCd = 0.0f;   /* cooldown between ambient bug aggro/attack cries */
static float g_hornetVoiceCd = 0.0f; /* cooldown between Hornet iconic battle cries */
static int   g_hornetVoiceIdx = 0;
static float g_stepCd = 0.0f;        /* terrain-aware running footstep cadence */
static bool  g_wasFloating = false;
static bool  g_chgRdyPlayed = false;

/* Authentic Silksong Quests / Wishes, Economy, & Bellhome State */
static u32   g_questsAccepted  = 0; /* bitmask of accepted quests (0..11) */
static u32   g_questsCompleted = 0; /* bitmask of completed quests (0..11) */
static int   g_courierHp       = 0; /* fragile parcel integrity (0..3) while Courier Wish active */
static u32   g_specialCharms   = 0; /* bit0=Druid's Eye, bit1=Magnetite Brooch, bit2=Magma Bell */
static int   g_relicsHeld      = 0;
static int   g_relicsSold      = 0;
static int   g_craftmetal      = 0;
static int   g_paleOil         = 0;
static int   g_simpleKeys      = 0;
static int   g_needleTier      = 0; /* 0..4 Plinney needle upgrades */
static u32   g_bellhomeMask    = 0; /* bit0=Unlocked, bit1=Desk, bit2=Gramophone, bit3=Spa, bit4=Lacquer */
static int   g_gramoTrack      = 0;
static float g_spaTickT        = 0.0f;

static bool  g_wishWallOpen     = false;
static int   g_wishWallBoard    = 0; /* 0=bonetown, 1=belltown, 2=song_enclave */
static int   g_wishWallSel      = 0;
static bool  g_bellhomeDeskOpen = false;
static int   g_questTabSel      = 0;

/* Animated "New Wish / Wish Granted" HUD Banner */
static float g_questBannerT     = 0.0f;
static int   g_questBannerKind  = 0; /* 0=New Objective, 1=New Wish, 2=Wish Granted, 3=Updated, 4=Achievement */
static char  g_questBannerTitle[96] = "";
static char  g_questBannerSub[96]   = "";
static void  quests_on_enter_room(const char *id);
static void  quests_check_auto(void);

/* Multi-Network Fast Travel (Ventrica Tubes + Bay Submersible), Sprintmaster Race, Dynamic Journal, Achievements & Steel Soul */
static u32   g_tubeMask = 0;
static bool  g_tubeOpen = false;
static int   g_tubeSel  = 0;
static u32   g_subMask  = 0;
static bool  g_subOpen  = false;
static int   g_subSel   = 0;
static bool  g_raceActive = false;
static float g_raceT    = 0.0f;
static float g_raceBest = 0.0f;
static u32   g_achMask  = 0;
static bool  g_steelSoul = false;
static u32   g_npcGiftMask = 0; /* bit0=MaskMaker, bit1=Caravan3, bit2=Caravan6, bit3=Nuu */

#define MAX_JRN_LOG 24
typedef struct { char name[36]; int kills; } JrnEntry;
static JrnEntry g_jrnLog[MAX_JRN_LOG];
static int   g_nJrnLog = 0;
static bool  g_jrnModeLog = false;
static int   g_jrnLogSel  = 0;
static void  ach_unlock(int id);
static void  jrn_record_kill(const char *rawName);

static bool spr_load(SpriteSet *s, const char *path) {
    memset(s, 0, sizeof *s);
    size_t sz = 0;
    u8 *buf = read_all(path, &sz);
    if (!buf || sz < 12 || memcmp(buf, "HKSP", 4) != 0) { free(buf); return false; }
    const u8 *p = buf + 4;
    s->npages = rd16(&p); s->nframes = rd16(&p); s->nanims = rd16(&p); s->nnames = rd16(&p);
    s->pages = calloc(s->npages, sizeof(C3D_Tex));
    for (int i = 0; i < s->npages; i++) {
        u16 w = rd16(&p), h = rd16(&p);
        u8 fmt = *p++; (void)*p++; (void)rd16(&p);
        u32 dsz = rd32(&p);
        bool packed = (fmt & 0x80) != 0;
        fmt &= 0x7F;
        GPU_TEXCOLOR gfmt = (fmt == 0) ? GPU_RGBA8 : (fmt == 2 ? GPU_RGBA4 : GPU_RGB565);
        int unit = (fmt == 0) ? 4 : 2;
        if (C3D_TexInit(&s->pages[i], w, h, gfmt)) {
            if (packed) {
                u8 *dst = s->pages[i].data, *end = dst + s->pages[i].size;
                const u8 *q = p, *qe = p + dsz;
                while (q + 2 <= qe && dst < end) {
                    u16 hd; memcpy(&hd, q, 2); q += 2;
                    int n = hd & 0x7FFF;
                    if (hd & 0x8000) {
                        for (int k = 0; k < n && dst + unit <= end; k++) { memcpy(dst, q, unit); dst += unit; }
                        q += unit;
                    } else {
                        int bytes = n * unit;
                        if (dst + bytes > end) bytes = end - dst;
                        memcpy(dst, q, bytes);
                        dst += bytes; q += n * unit;
                    }
                }
            } else {
                memcpy(s->pages[i].data, p, dsz < s->pages[i].size ? dsz : s->pages[i].size);
            }
            GSPGPU_FlushDataCache(s->pages[i].data, s->pages[i].size);
            C3D_TexSetFilter(&s->pages[i], GPU_LINEAR, GPU_LINEAR);
            C3D_TexSetWrap(&s->pages[i], GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
        }
        p += dsz;
    }
    s->frames = calloc(s->nframes, sizeof(Frame));
    for (int i = 0; i < s->nframes; i++) {
        Frame *f = &s->frames[i];
        f->page = rd16(&p); f->x = rd16(&p); f->y = rd16(&p); f->w = rd16(&p); f->h = rd16(&p);
        f->ox = rds16(&p); f->oy = rds16(&p); (void)rd16(&p);
        C3D_Tex *t = &s->pages[f->page];
        float pw = (float)t->width, ph = (float)t->height;
        f->sub = (Tex3DS_SubTexture){
            f->w, f->h,
            f->x / pw, 1.0f - f->y / ph,
            (f->x + f->w) / pw, 1.0f - (f->y + f->h) / ph
        };
        f->img.tex = t;
        f->img.subtex = &f->sub;
    }
    s->anims = calloc(s->nanims ? s->nanims : 1, sizeof(Anim));
    int totalF = 0;
    for (int i = 0; i < s->nanims; i++) {
        Anim *a = &s->anims[i];
        memcpy(a->name, p, 32); a->name[31] = 0; p += 32;
        a->fps = rdf32(&p);
        a->wrap = *p++; a->loopStart = *p++;
        a->first = rd16(&p); a->count = rd16(&p); (void)rd16(&p);
        if (a->first + a->count > totalF) totalF = a->first + a->count;
    }
    s->animFrames = calloc(totalF ? totalF : 1, sizeof(u16));
    for (int i = 0; i < totalF; i++) {
        s->animFrames[i] = rd16(&p);
        (void)rd16(&p);
    }
    if (s->nnames > 0) {
        s->names = calloc(s->nnames, sizeof(*s->names));
        s->nameFrame = calloc(s->nnames, sizeof(u16));
        for (int i = 0; i < s->nnames; i++) {
            memcpy(s->names[i], p, 32); s->names[i][31] = 0; p += 32;
            s->nameFrame[i] = rd16(&p);
            (void)rd16(&p);
        }
    }
    free(buf);
    return true;
}

static int spr_anim(const SpriteSet *s, const char *name) {
    for (int i = 0; i < s->nanims; i++) if (!strcmp(s->anims[i].name, name)) return i;
    return -1;
}

static int spr_named(const SpriteSet *s, const char *name) {
    for (int i = 0; i < s->nnames; i++) if (!strcmp(s->names[i], name)) return s->nameFrame[i];
    return -1;
}

static void spr_draw_tinted_flip(const SpriteSet *s, int fi, float x, float y, float z, bool flipX, bool flipY, const C2D_ImageTint *tint) {
    if (fi < 0 || fi >= s->nframes) return;
    const Frame *f = &s->frames[fi];
    if (!flipX && !flipY) {
        C2D_DrawImageAt(f->img, floorf(x + f->ox), floorf(y + f->oy), z, tint, 1.0f, 1.0f);
        return;
    }
    Tex3DS_SubTexture ms = f->sub;
    if (flipX) { float tl = ms.left; ms.left = ms.right; ms.right = tl; }
    if (flipY) { float tt = ms.top;  ms.top  = ms.bottom; ms.bottom = tt; }
    C2D_Image mi = { f->img.tex, &ms };
    float dx = flipX ? floorf(x - (f->ox + f->w)) : floorf(x + f->ox);
    float dy = flipY ? floorf(y - (f->oy + f->h)) : floorf(y + f->oy);
    C2D_DrawImageAt(mi, dx, dy, z, tint, 1.0f, 1.0f);
}

static void spr_draw_tinted_z(const SpriteSet *s, int fi, float x, float y, float z, bool flipX, const C2D_ImageTint *tint) {
    spr_draw_tinted_flip(s, fi, x, y, z, flipX, false, tint);
}

static void spr_draw_tinted(const SpriteSet *s, int fi, float x, float y, bool flipX, const C2D_ImageTint *tint) {
    spr_draw_tinted_z(s, fi, x, y, 0.5f, flipX, tint);
}

static void spr_draw_z(const SpriteSet *s, int fi, float x, float y, float z, bool flipX) {
    spr_draw_tinted_z(s, fi, x, y, z, flipX, NULL);
}

static void spr_draw(const SpriteSet *s, int fi, float x, float y, bool flipX) {
    spr_draw_tinted_z(s, fi, x, y, 0.5f, flipX, NULL);
}

/* ==================== HKRM v3 + HKL2 + SSM3 Room ==================== */
typedef struct { float x0, y0, x1, y1; } CamLock;
typedef struct {
    char name[16], target[16], entry[16];
    float x0, y0, x1, y1, ex, ey;
} Gate;

typedef struct {
    float F, x0, y0, res;
    u16 tx, ty, ntiles;
    u8 fmt, front;
    int *grid;
    u32 *offs, *csz;
    C3D_Tex *tex;
    bool *loaded;
    u32 *lastUsed;
} Layer;

#ifdef SS_HD
#define MAX_LOADED_TILES 240
#else
#define MAX_LOADED_TILES 96  // Old 3DS 64MB RAM-safe LRU tile budget
#endif
#define MAX_TILES_PER_FRAME 2
static int g_loadedTiles = 0;
static int g_tilesDecodedThisFrame = 0;
static u32 g_drawFrame = 1;
static u8  g_tileDecBuf[256 * 256 * 4];

typedef struct { float x0, y0, x1, y1; } WaterBox;
typedef struct { float x, y; } BenchPos;
typedef struct { float x, y; bool cut; } GrassProp;
typedef struct { float x, y; char kind[32]; int animType; bool collected; } Pickup;
typedef struct { float x0, x1, y; } OneWayPlat;
typedef struct { float x, y0, y1; } LadderBox;
typedef struct { float x, y; bool broken; } SilkSpool;
typedef struct { float x0, y0, x1, y1; int hp, maxHp, kind, lastSwing; float flashT; bool broken; } Barrier;
typedef struct { float x, y; int kind, hp, lastSwing; float flashT; bool broken; } RoomProp;
typedef struct { float x0, y0, x1, y1; int kind; } HazardBox;
typedef struct { float x0, y0, x1, y1; } UpdraftBox;
typedef struct { float x, y; int kind, hp; bool triggered; } MechObj;

#define MAX_WATERS   16
#define MAX_BENCHES  4
#define MAX_GRASS    32
#define MAX_PICKUPS  32
#define MAX_PLATS    128
#define MAX_LADDERS  16
#define MAX_SPOOLS   16
#define MAX_BARRIERS 16
#define MAX_PROPS    48
#define MAX_HAZARDS  48
#define MAX_UPDRAFTS 16
#define MAX_MECHS    24

typedef struct {
    char id[48];
    int w, h;
    float spawnx, spawny;
    u8 *solid;
    int nlayers;
    u16 tilePx;
    float layerPpu;
    Layer layers[MAX_LAYERS];
    u8 *lyrFile;
    int nlocks, ngates;
    CamLock *locks;
    Gate *gates;
    // Official Unity SceneManager color/filter parameters (from SSM2)
    float dc[4], hl[4], inten, sat;
    // Real water surfaces, RestBenches, cuttable grass props, pickups, one-way platforms, ladders, silk spools, barriers & small room props
    int nwaters, nbenches, ngrass, npickups, nplats, nladders, nspools, nbarriers, nprops, nhazards, nupdrafts, nmechs;
    WaterBox waters[MAX_WATERS];
    BenchPos benches[MAX_BENCHES];
    GrassProp grass[MAX_GRASS];
    Pickup pickups[MAX_PICKUPS];
    OneWayPlat plats[MAX_PLATS];
    LadderBox ladders[MAX_LADDERS];
    SilkSpool spools[MAX_SPOOLS];
    Barrier barriers[MAX_BARRIERS];
    RoomProp props[MAX_PROPS];
    HazardBox hazards[MAX_HAZARDS];
    UpdraftBox updrafts[MAX_UPDRAFTS];
    MechObj mechs[MAX_MECHS];
} Room;

static char  g_benchRoom[48] = "tut_01";
static float g_benchX = 47.94f, g_benchY = 6.57f;
static float g_benchMsgT = 0.0f;
static bool  g_hasSave = false;

// Authentic Silksong Death Silk Cocoon (persisted in save.dat!)
static bool  g_cocoonActive = false;
static char  g_cocoonRoom[48] = "";
static float g_cocoonX = 0.0f, g_cocoonY = 0.0f;
static int   g_cocoonRosaries = 0;

// Safe hazard-respawn anchor, quests, and Bellway Fast Travel
static float g_safeX = 47.94f, g_safeY = 6.57f;
static int   g_mossBerries = 0;
static int   g_fleasRescued = 0;
static unsigned int g_bellwayMask = 1u; /* bit 0: bellway_01 unlocked */
static bool  g_bellwayOpen = false;
static int   g_bellwaySel = 0;
static const struct { const char *room; const char *zh; const char *en; const char *es; } BELLWAYS[] = {
    { "bellway_01",       "骸底钟道",   "Bone Bottom Bellway", "Campanario Hueso" },
    { "bellway_03",       "髓骨洞窟",   "The Marrow Bellway",  "Campanario Médula" },
    { "bellway_04",       "深坞钟道",   "Deep Docks Bellway",  "Campanario Muelles" },
    { "bellway_city",     "圣堡钟道",   "Citadel Bellway",     "Campanario Ciudadela" },
    { "bellway_aqueduct", "水道钟道",   "Aqueduct Bellway",    "Campanario Acueducto" },
    { "bellway_shadow",   "阴影钟道",   "Bilewater Bellway",   "Campanario Sombrío" },
    { "bellway_peak",     "费伊山钟道", "Mount Fay Bellway",   "Campanario Fay" },
    { "bellway_centipede","蜈蚣钟道",   "Deepnest Bellway",    "Campanario Ciempiés" },
};
#define NUM_BELLWAYS ((int)(sizeof(BELLWAYS)/sizeof(BELLWAYS[0])))

static int g_saveSlot = 0;         /* 0..3 -> save1.dat..save4.dat */
static int g_delConfirmSlot = -1;  /* >=0 while awaiting X confirm delete */

static const char *save_path_for(int slot, bool forRead) {
    static char buf[96];
    if (slot < 0 || slot > 3) slot = 0;
#ifdef __HOST__
    if (slot == 0) {
        const char *env = getenv("SS_SAVE_FILE");
        if (env && *env) return env;
    }
    snprintf(buf, sizeof buf, "/tmp/ss3ds_host_save%d.dat", slot + 1);
    if (forRead && slot == 0) {
        FILE *t = fopen(buf, "rb");
        if (t) { fclose(t); return buf; }
        FILE *leg = fopen("/tmp/ss3ds_host_save.dat", "rb");
        if (leg) { fclose(leg); return "/tmp/ss3ds_host_save.dat"; }
    }
    return buf;
#else
    snprintf(buf, sizeof buf, "sdmc:/3ds/ss3ds/save%d.dat", slot + 1);
    if (forRead && slot == 0) {
        FILE *t = fopen(buf, "rb");
        if (t) { fclose(t); return buf; }
        FILE *leg = fopen("sdmc:/3ds/ss3ds/save.dat", "rb");
        if (leg) { fclose(leg); return "sdmc:/3ds/ss3ds/save.dat"; }
    }
    return buf;
#endif
}

static const char *save_path(void) { return save_path_for(g_saveSlot, false); }

static void save_delete_slot(int slot) {
    char p[96];
    snprintf(p, sizeof p, "%s", save_path_for(slot, false));
    remove(p);
#ifdef __HOST__
    if (slot == 0) remove("/tmp/ss3ds_host_save.dat");
#else
    if (slot == 0) remove("sdmc:/3ds/ss3ds/save.dat");
#endif
}

typedef struct {
    bool exists;
    char room[48];
    int hp, maxHp, rosaries, berries, fleas;
    bool cocoon;
} SaveSlotSummary;

static void save_probe_slot(int slot, SaveSlotSummary *out) {
    memset(out, 0, sizeof *out);
    FILE *f = fopen(save_path_for(slot, true), "rb");
    if (!f) return;
    char magic[16] = "", rm[48] = "tut_01";
    float bx = 0, by = 0;
    int hp=5, maxHp=5, bMaxHp=0, silk=0, silkMax=9, nailDmg=5, spUp=0, spFr=0, mSh=0;
    int ros=0, sh=0, cr=0, ask=0, bdef=0;
    unsigned int abMask=0, tMask=0;
    int shopB[6] = {0};
    if (fscanf(f, "%15s %47s %f %f %d %d %d %d %d %d %d %d %d %d %d %d %d %d %u %u %d %d %d %d %d %d",
               magic, rm, &bx, &by, &hp, &maxHp, &bMaxHp, &silk, &silkMax, &nailDmg,
               &spUp, &spFr, &mSh, &ros, &sh, &cr, &ask, &bdef, &abMask, &tMask,
               &shopB[0], &shopB[1], &shopB[2], &shopB[3], &shopB[4], &shopB[5]) == 26 &&
        (!strcmp(magic, "SSSV2") || !strcmp(magic, "SSSV3") || !strcmp(magic, "SSSV4"))) {
        out->exists = true;
        snprintf(out->room, sizeof out->room, "%s", rm);
        out->hp = hp > 0 ? hp : 5;
        out->maxHp = maxHp > 0 ? maxHp : 5;
        out->rosaries = ros;
        if (!strcmp(magic, "SSSV3") || !strcmp(magic, "SSSV4")) {
            int ca = 0, cr2 = 0; char crm[48] = ""; float cx2 = 0, cy2 = 0;
            if (fscanf(f, "%d %47s %f %f %d", &ca, crm, &cx2, &cy2, &cr2) == 5)
                out->cocoon = (ca != 0);
        }
        if (!strcmp(magic, "SSSV4")) {
            int mb = 0, fl = 0, ta = 0, at = 0, ncl = 0; unsigned int bwm = 0;
            if (fscanf(f, "%d %d %u %d %d %d", &mb, &fl, &bwm, &ta, &at, &ncl) == 6) {
                out->berries = mb >= 0 ? mb : 0;
                out->fleas = fl >= 0 ? fl : 0;
            }
        }
    }
    fclose(f);
}

// Persistent log for collected/broken non-renewable world items (pickups, barriers, fossils, rosary strings, spools, bosses)
#define MAX_COLLECTED_LOG 1024
typedef struct { char room[48]; char kind[32]; int rx, ry; } CollectedEntry;
static CollectedEntry g_collectedLog[MAX_COLLECTED_LOG];
static int g_nCollectedLog = 0;

static bool pickup_was_collected(const char *room, const char *kind, float x, float y) {
    int rx = (int)floorf(x + 0.5f), ry = (int)floorf(y + 0.5f);
    for (int i = 0; i < g_nCollectedLog; i++) {
        if (g_collectedLog[i].rx == rx && g_collectedLog[i].ry == ry &&
            !strcmp(g_collectedLog[i].room, room) && !strcmp(g_collectedLog[i].kind, kind))
            return true;
    }
    return false;
}

static void pickup_mark_collected(const char *room, const char *kind, float x, float y) {
    if (pickup_was_collected(room, kind, x, y) || g_nCollectedLog >= MAX_COLLECTED_LOG) return;
    CollectedEntry *e = &g_collectedLog[g_nCollectedLog++];
    snprintf(e->room, sizeof e->room, "%s", room);
    snprintf(e->kind, sizeof e->kind, "%s", kind);
    e->rx = (int)floorf(x + 0.5f);
    e->ry = (int)floorf(y + 0.5f);
}

static void unlock_pickup_kind(const char *kind);

static bool save_bench_load(void);
static void save_bench_store(const char *room, float bx, float by);

static bool room_solid(const Room *r, int x, int y) {
    if (!r->solid) return true;
    if (x < 0 || y < 0 || x >= r->w || y >= r->h) return true;
    int idx = y * r->w + x;
    return (r->solid[idx >> 3] >> (idx & 7)) & 1;
}

static void room_free(Room *r) {
    for (int i = 0; i < r->nlayers; i++) {
        Layer *L = &r->layers[i];
        if (L->tex) {
            for (int k = 0; k < L->ntiles; k++) if (L->loaded[k]) C3D_TexDelete(&L->tex[k]);
            free(L->tex);
        }
        free(L->grid); free(L->offs); free(L->csz); free(L->loaded); free(L->lastUsed);
    }
    g_loadedTiles = 0;
    free(r->solid); free(r->lyrFile); free(r->locks); free(r->gates);
    memset(r, 0, sizeof *r);
}

/* In-memory startup cache for all 14 rooms/*.txt metadata files (total ~524 KB -> ZERO SD I/O on room entry!) */
typedef struct { char *buf; size_t sz; } TxtCache;
static TxtCache g_tcSpawns, g_tcWater, g_tcBenches, g_tcGrass, g_tcPickups, g_tcPlats;
static TxtCache g_tcLadders, g_tcSpools, g_tcBarriers, g_tcProps, g_tcHazards, g_tcUpdrafts, g_tcMechs, g_tcEnemies;
static bool g_tcReady = false;

static void tc_load(TxtCache *tc, const char *path) {
    tc->buf = (char *)read_all(path, &tc->sz);
}

static void room_txt_cache_init(void) {
    if (g_tcReady) return;
    g_tcReady = true;
    tc_load(&g_tcSpawns,   "romfs:/rooms/spawns.txt");
    tc_load(&g_tcWater,    "romfs:/rooms/water.txt");
    tc_load(&g_tcBenches,  "romfs:/rooms/benches.txt");
    tc_load(&g_tcGrass,    "romfs:/rooms/grass.txt");
    tc_load(&g_tcPickups,  "romfs:/rooms/pickups.txt");
    tc_load(&g_tcPlats,    "romfs:/rooms/platforms.txt");
    tc_load(&g_tcLadders,  "romfs:/rooms/ladders.txt");
    tc_load(&g_tcSpools,   "romfs:/rooms/silk_spools.txt");
    tc_load(&g_tcBarriers, "romfs:/rooms/barriers.txt");
    tc_load(&g_tcProps,    "romfs:/rooms/props.txt");
    tc_load(&g_tcHazards,  "romfs:/rooms/hazards.txt");
    tc_load(&g_tcUpdrafts, "romfs:/rooms/updrafts.txt");
    tc_load(&g_tcMechs,    "romfs:/rooms/mechanisms.txt");
    tc_load(&g_tcEnemies,  "romfs:/rooms/enemies.txt");
}

static bool tc_next_match(const TxtCache *tc, size_t *pos, const char *id, size_t idLen, char *outLine, size_t outSz) {
    if (!tc->buf || !tc->sz) return false;
    size_t p = *pos;
    while (p < tc->sz) {
        const char *line = tc->buf + p;
        const char *nl = (const char *)memchr(line, '\n', tc->sz - p);
        size_t len = nl ? (size_t)(nl - line) : (tc->sz - p);
        p += len + (nl ? 1 : 0);
        if (len > idLen && (line[idLen] == ' ' || line[idLen] == '\t') && memcmp(line, id, idLen) == 0) {
            size_t cp = len < outSz - 1 ? len : outSz - 1;
            memcpy(outLine, line, cp);
            outLine[cp] = 0;
            *pos = p;
            return true;
        }
    }
    *pos = p;
    return false;
}

static bool room_load(Room *r, const char *id) {
    room_free(r);
    strncpy(r->id, id, 31);
    size_t idLen = strlen(id);
    char rp[96], lp[96], mp[96];
    snprintf(rp, sizeof rp, "romfs:/rooms/%s.room", id);
    snprintf(lp, sizeof lp, "romfs:/rooms/%s.lyr", id);
    snprintf(mp, sizeof mp, "romfs:/rooms/%s.meta", id);

    size_t sz = 0;
    u8 *buf = read_all(rp, &sz);
    if (!buf || sz < 20 || memcmp(buf, "HKRM", 4) != 0) { free(buf); return false; }
    const u8 *p = buf + 4;
    (void)rd16(&p);
    r->w = rd16(&p); r->h = rd16(&p);
    (void)rd16(&p);
    r->spawnx = rdf32(&p); r->spawny = rdf32(&p);
    p += 32 * 4;
    (void)rd16(&p); (void)rd16(&p);
    size_t sbytes = (size_t)((r->w * r->h + 7) / 8);
    r->solid = malloc(sbytes);
    memcpy(r->solid, p, sbytes);
    free(buf);

    // Load guaranteed-safe spawn from in-memory cache (zero SD I/O!)
    char tline[192];
    size_t tpos = 0;
    if (tc_next_match(&g_tcSpawns, &tpos, id, idLen, tline, sizeof tline)) {
        char rn[40]; float sx = 0, sy = 0;
        if (sscanf(tline, "%39s %f %f", rn, &sx, &sy) == 3) { r->spawnx = sx; r->spawny = sy; }
    }

    size_t lsz = 0;
    r->lyrFile = read_all(lp, &lsz);
    if (r->lyrFile && lsz > 10 && !memcmp(r->lyrFile, "HKL2", 4)) {
        const u8 *q = r->lyrFile + 4;
        r->nlayers = rd16(&q); if (r->nlayers > MAX_LAYERS) r->nlayers = MAX_LAYERS;
        r->tilePx = rd16(&q); r->layerPpu = (float)rd16(&q);
        for (int i = 0; i < r->nlayers; i++) {
            Layer *L = &r->layers[i];
            L->F = rdf32(&q); L->x0 = rdf32(&q); L->y0 = rdf32(&q); L->res = rdf32(&q);
            L->tx = rd16(&q); L->ty = rd16(&q); L->ntiles = rd16(&q);
            L->fmt = *q++; L->front = *q++;
            L->grid = malloc((size_t)L->tx * L->ty * sizeof(int));
            for (int k = 0; k < L->tx * L->ty; k++) L->grid[k] = -1;
            L->offs = calloc(L->ntiles, sizeof(u32));
            L->csz  = calloc(L->ntiles, sizeof(u32));
            L->tex  = calloc(L->ntiles, sizeof(C3D_Tex));
            L->loaded = calloc(L->ntiles, sizeof(bool));
            L->lastUsed = calloc(L->ntiles, sizeof(u32));
            for (int k = 0; k < L->ntiles; k++) {
                u16 ti = rd16(&q), tj = rd16(&q); u32 cz = rd32(&q);
                L->offs[k] = (u32)(q - r->lyrFile); L->csz[k] = cz;
                if (ti < L->tx && tj < L->ty) L->grid[tj * L->tx + ti] = k;
                q += cz;
            }
        }
    }

    // Default neutral SceneManager lighting in case .meta is older SSMT
    r->dc[0]=0.58f; r->dc[1]=0.63f; r->dc[2]=0.65f; r->dc[3]=0.78f;
    r->hl[0]=0.87f; r->hl[1]=0.87f; r->hl[2]=0.85f; r->hl[3]=0.60f;
    r->inten = 0.65f; r->sat = 0.85f;

    u8 *mb = read_all(mp, &sz);
    if (mb && sz >= 8 && (!memcmp(mb, "SSM3", 4) || !memcmp(mb, "SSM2", 4) || !memcmp(mb, "SSMT", 4))) {
        bool isV3 = !memcmp(mb, "SSM3", 4);
        bool isV2 = !memcmp(mb, "SSM2", 4);
        const u8 *q = mb + 4;
        r->nlocks = rd16(&q); r->ngates = rd16(&q);
        if (r->nlocks > 0) {
            r->locks = calloc(r->nlocks, sizeof(CamLock));
            for (int i = 0; i < r->nlocks; i++) {
                r->locks[i].x0 = rdf32(&q); r->locks[i].y0 = rdf32(&q);
                r->locks[i].x1 = rdf32(&q); r->locks[i].y1 = rdf32(&q);
            }
        }
        if (r->ngates > 0) {
            r->gates = calloc(r->ngates, sizeof(Gate));
            for (int i = 0; i < r->ngates; i++) {
                memcpy(r->gates[i].name, q, 16); r->gates[i].name[15] = 0; q += 16;
                if (isV3) {
                    memcpy(r->gates[i].target, q, 16); r->gates[i].target[15] = 0; q += 16;
                    memcpy(r->gates[i].entry,  q, 16); r->gates[i].entry[15]  = 0; q += 16;
                } else {
                    snprintf(r->gates[i].target, 16, "%s", r->gates[i].name);
                    r->gates[i].entry[0] = 0;
                }
                r->gates[i].x0 = rdf32(&q); r->gates[i].y0 = rdf32(&q);
                r->gates[i].x1 = rdf32(&q); r->gates[i].y1 = rdf32(&q);
                if (isV3) {
                    r->gates[i].ex = rdf32(&q); r->gates[i].ey = rdf32(&q);
                } else {
                    r->gates[i].ex = (r->gates[i].x0 + r->gates[i].x1) * 0.5f;
                    r->gates[i].ey = (r->gates[i].y0 + r->gates[i].y1) * 0.5f;
                }
            }
        }
        if ((isV2 || isV3) && (size_t)(q - mb) + 40 <= sz) {
            for (int i = 0; i < 4; i++) r->dc[i] = rdf32(&q);
            for (int i = 0; i < 4; i++) r->hl[i] = rdf32(&q);
            r->inten = rdf32(&q);
            r->sat   = rdf32(&q);
        }
    }
    free(mb);

    // Load ALL room metadata from in-memory startup cache (zero SD opens per transition!)
    {
        char rn[48];
        tpos = 0;
        while (r->nwaters < MAX_WATERS && tc_next_match(&g_tcWater, &tpos, id, idLen, tline, sizeof tline)) {
            float x0, y0, x1, y1;
            if (sscanf(tline, "%47s %f %f %f %f", rn, &x0, &y0, &x1, &y1) == 5)
                r->waters[r->nwaters++] = (WaterBox){ x0, y0, x1, y1 };
        }
        tpos = 0;
        while (r->nbenches < MAX_BENCHES && tc_next_match(&g_tcBenches, &tpos, id, idLen, tline, sizeof tline)) {
            float bx, by;
            if (sscanf(tline, "%47s %f %f", rn, &bx, &by) == 3)
                r->benches[r->nbenches++] = (BenchPos){ bx, by };
        }
        tpos = 0;
        while (r->ngrass < MAX_GRASS && tc_next_match(&g_tcGrass, &tpos, id, idLen, tline, sizeof tline)) {
            float gx, gy;
            if (sscanf(tline, "%47s %f %f", rn, &gx, &gy) == 3)
                r->grass[r->ngrass++] = (GrassProp){ gx, gy, false };
        }
        tpos = 0;
        while (r->npickups < MAX_PICKUPS && tc_next_match(&g_tcPickups, &tpos, id, idLen, tline, sizeof tline)) {
            char pk[32]; float px, py; int anim = 0;
            if (sscanf(tline, "%47s %31s %f %f %d", rn, pk, &px, &py, &anim) >= 4) {
                Pickup *u = &r->pickups[r->npickups++];
                u->x = px; u->y = py; u->animType = (anim == 1) ? 1 : 0;
                u->collected = pickup_was_collected(id, pk, px, py);
                snprintf(u->kind, sizeof u->kind, "%s", pk);
            }
        }
        tpos = 0;
        while (r->nplats < MAX_PLATS && tc_next_match(&g_tcPlats, &tpos, id, idLen, tline, sizeof tline)) {
            float x0, x1, yt;
            if (sscanf(tline, "%47s %f %f %f", rn, &x0, &x1, &yt) == 4)
                r->plats[r->nplats++] = (OneWayPlat){ x0, x1, yt };
        }
        tpos = 0;
        while (r->nladders < MAX_LADDERS && tc_next_match(&g_tcLadders, &tpos, id, idLen, tline, sizeof tline)) {
            float lx, y0, y1;
            if (sscanf(tline, "%47s %f %f %f", rn, &lx, &y0, &y1) == 4)
                r->ladders[r->nladders++] = (LadderBox){ lx, y0, y1 };
        }
        tpos = 0;
        while (r->nspools < MAX_SPOOLS && tc_next_match(&g_tcSpools, &tpos, id, idLen, tline, sizeof tline)) {
            float sx, sy;
            if (sscanf(tline, "%47s %f %f", rn, &sx, &sy) == 3) {
                bool done = pickup_was_collected(id, "silk_spool", sx, sy);
                r->spools[r->nspools++] = (SilkSpool){ sx, sy, done };
            }
        }
        tpos = 0;
        while (r->nbarriers < MAX_BARRIERS && tc_next_match(&g_tcBarriers, &tpos, id, idLen, tline, sizeof tline)) {
            float x0, y0, x1, y1; int hp, kind;
            if (sscanf(tline, "%47s %f %f %f %f %d %d", rn, &x0, &y0, &x1, &y1, &hp, &kind) == 7) {
                bool done = pickup_was_collected(id, "barrier", (x0 + x1) * 0.5f, (y0 + y1) * 0.5f);
                r->barriers[r->nbarriers++] = (Barrier){ x0, y0, x1, y1, done ? 0 : hp, hp, kind, -1, 0.0f, done };
            }
        }
        tpos = 0;
        while (r->nprops < MAX_PROPS && tc_next_match(&g_tcProps, &tpos, id, idLen, tline, sizeof tline)) {
            int kind; float px, py;
            if (sscanf(tline, "%47s %d %f %f", rn, &kind, &px, &py) == 4) {
                int hp = (kind == 1) ? 3 : ((kind == 0) ? 2 : 1);
                bool done = (kind == 0 || kind == 1) && pickup_was_collected(id, kind == 0 ? "prop_rosary" : "prop_fossil", px, py);
                r->props[r->nprops++] = (RoomProp){ px, py, kind, done ? 0 : hp, -1, 0.0f, done };
            }
        }
        tpos = 0;
        while (r->nhazards < MAX_HAZARDS && tc_next_match(&g_tcHazards, &tpos, id, idLen, tline, sizeof tline)) {
            float x0, y0, x1, y1; int kind;
            if (sscanf(tline, "%47s %f %f %f %f %d", rn, &x0, &y0, &x1, &y1, &kind) == 6)
                r->hazards[r->nhazards++] = (HazardBox){ x0, y0, x1, y1, kind };
        }
        // Carve safe landing margins for any hazard box overlapping a gate entry point (matches PC HazardRespawnMarker separation)
        for (int gi = 0; gi < r->ngates; gi++) {
            const Gate *g = &r->gates[gi];
            if (!g->name[0]) continue;
            for (int hi = 0; hi < r->nhazards; hi++) {
                HazardBox *hz = &r->hazards[hi];
                if (g->ex >= hz->x0 - 0.4f && g->ex <= hz->x1 + 0.4f &&
                    g->ey >= hz->y0 - 0.4f && g->ey <= hz->y1 + 0.6f) {
                    if (!strncmp(g->name, "right", 5) || fabsf(g->ex - hz->x1) < fabsf(g->ex - hz->x0)) {
                        hz->x1 = g->ex - 2.2f;
                    } else {
                        hz->x0 = g->ex + 2.2f;
                    }
                    if (hz->x0 >= hz->x1) {
                        hz->x0 = hz->x1 = hz->y0 = hz->y1 = -9999.0f;
                    }
                }
            }
        }
        tpos = 0;
        while (r->nupdrafts < MAX_UPDRAFTS && tc_next_match(&g_tcUpdrafts, &tpos, id, idLen, tline, sizeof tline)) {
            float x0, y0, x1, y1;
            if (sscanf(tline, "%47s %f %f %f %f", rn, &x0, &y0, &x1, &y1) == 5)
                r->updrafts[r->nupdrafts++] = (UpdraftBox){ x0, y0, x1, y1 };
        }
        tpos = 0;
        while (r->nmechs < MAX_MECHS && tc_next_match(&g_tcMechs, &tpos, id, idLen, tline, sizeof tline)) {
            int kind; float mx, my;
            if (sscanf(tline, "%47s %d %f %f", rn, &kind, &mx, &my) == 4) {
                char mk[32]; snprintf(mk, sizeof mk, "mech_%d", kind);
                bool done = (kind != 3) && pickup_was_collected(id, mk, mx, my);
                int hp = (kind == 0) ? 2 : 1;
                r->mechs[r->nmechs++] = (MechObj){ mx, my, kind, hp, done };
            }
        }
    }
    return true;
}

static bool room_evict_lru_tile(Room *r) {
    int bestL = -1, bestK = -1;
    u32 bestAge = 0xFFFFFFFFu;
    for (int li = 0; li < r->nlayers; li++) {
        Layer *L = &r->layers[li];
        if (!L->loaded || !L->lastUsed) continue;
        for (int k = 0; k < L->ntiles; k++) {
            if (!L->loaded[k]) continue;
            if (L->lastUsed[k] + 4 < g_drawFrame && L->lastUsed[k] < bestAge) {
                bestAge = L->lastUsed[k];
                bestL = li;
                bestK = k;
            }
        }
    }
    if (bestL < 0) return false;
    Layer *ev = &r->layers[bestL];
    C3D_TexDelete(&ev->tex[bestK]);
    ev->loaded[bestK] = false;
    ev->lastUsed[bestK] = 0;
    if (g_loadedTiles > 0) g_loadedTiles--;
    return true;
}

static bool layer_ensure_tile(Room *r, Layer *L, int idx) {
    if (L->loaded[idx]) {
        if (L->lastUsed) L->lastUsed[idx] = g_drawFrame;
        return true;
    }
    // Smoother per-frame CPU zlib decompression budget (pre-warmed on room entry!)
    int tileBudget = (g_fadeT > 0.05f) ? 8 : 6;
    if (g_tilesDecodedThisFrame >= tileBudget) return false;
    while (g_loadedTiles >= MAX_LOADED_TILES) {
        if (!room_evict_lru_tile(r)) break;
    }
    int tp = r->tilePx;
    GPU_TEXCOLOR gfmt = (L->fmt == 0) ? GPU_RGBA8 : (L->fmt == 2 ? GPU_RGBA4 : GPU_RGB565);
    u32 rawSz = (u32)(tp * tp * (L->fmt == 0 ? 4 : 2));
    if (rawSz > sizeof(g_tileDecBuf)) return false;
    while (!C3D_TexInit(&L->tex[idx], tp, tp, gfmt)) {
        if (!room_evict_lru_tile(r)) return false;
    }
    unsigned int outLen = rawSz;
    if (!L->tex[idx].data) { C3D_TexDelete(&L->tex[idx]); return false; }
    int rc = hk_zlib_uncompress((u8 *)L->tex[idx].data, &outLen, r->lyrFile + L->offs[idx], L->csz[idx]);
    if (rc != 0) { C3D_TexDelete(&L->tex[idx]); return false; }
    GSPGPU_FlushDataCache(L->tex[idx].data, rawSz);
    C3D_TexSetFilter(&L->tex[idx], GPU_LINEAR, GPU_LINEAR);
    C3D_TexSetWrap(&L->tex[idx], GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
    L->loaded[idx] = true;
    if (L->lastUsed) L->lastUsed[idx] = g_drawFrame;
    g_loadedTiles++;
    g_tilesDecodedThisFrame++;
    return true;
}

static void room_prewarm_viewport(Room *r, float cx, float cy, int maxTiles) {
    float drawScale = PPU / (r->layerPpu > 0 ? r->layerPpu : 16.0f);
    int tp = r->tilePx;
    float tileW = tp * drawScale;
    if (tileW <= 0.0f || r->nlayers <= 0) return;
    int decoded = 0;
    for (int pass = 0; pass < 2 && decoded < maxTiles; pass++) {
        for (int li = 0; li < r->nlayers && decoded < maxTiles; li++) {
            Layer *L = &r->layers[li];
            bool prio = (L->front == 0 && fabsf(L->F - 1.0f) < 0.25f);
            if ((pass == 0) != prio) continue;
            float ox = floorf(TOP_W / 2.0f - cx * PPU);
            float oy = floorf(TOP_H / 2.0f - ((float)r->h - cy) * PPU);
            int i0 = (int)floorf(-ox / tileW);
            int i1 = (int)ceilf((TOP_W - ox) / tileW);
            int j0 = (int)floorf(-oy / tileW);
            int j1 = (int)ceilf((TOP_H - oy) / tileW);
            if (i0 < 0) i0 = 0;
            if (j0 < 0) j0 = 0;
            if (i1 >= L->tx) i1 = L->tx - 1;
            if (j1 >= L->ty) j1 = L->ty - 1;
            for (int j = j0; j <= j1 && decoded < maxTiles; j++) {
                for (int i = i0; i <= i1 && decoded < maxTiles; i++) {
                    int idx = L->grid[j * L->tx + i];
                    if (idx < 0 || L->loaded[idx]) continue;
                    g_tilesDecodedThisFrame = 0;
                    if (layer_ensure_tile(r, L, idx)) decoded++;
                }
            }
        }
    }
    g_tilesDecodedThisFrame = 0;
}

static void room_draw_layers(Room *r, float camx, float camy, bool wantFront) {
    float drawScale = PPU / (r->layerPpu > 0 ? r->layerPpu : 16.0f);
    int tp = r->tilePx;
    float tileW = tp * drawScale;
    for (int li = 0; li < r->nlayers; li++) {
        Layer *L = &r->layers[li];
        if ((L->front != 0) != wantFront) continue;
        float ldx = stereo_dx(L->F);
        // Baked tiles cover [0..R.w] x [0..R.h] top-down: tj=0 is room top (y=R.h)
        float ox = floorf(TOP_W / 2.0f - camx * PPU + ldx);
        float oy = floorf(TOP_H / 2.0f - ((float)r->h - camy) * PPU);
        int i0 = (int)floorf(-ox / tileW) - 1;
        int i1 = (int)ceilf((TOP_W - ox) / tileW) + 1;
        int j0 = (int)floorf(-oy / tileW) - 1;
        int j1 = (int)ceilf((TOP_H - oy) / tileW) + 1;
        if (i0 < 0) i0 = 0;
        if (j0 < 0) j0 = 0;
        if (i1 >= L->tx) i1 = L->tx - 1;
        if (j1 >= L->ty) j1 = L->ty - 1;
        for (int j = j0; j <= j1; j++) {
            float py = floorf(oy + j * tileW);
            float sy = (floorf(oy + (j + 1) * tileW) - py) / (float)tp;
            for (int i = i0; i <= i1; i++) {
                int idx = L->grid[j * L->tx + i];
                if (idx < 0 || !layer_ensure_tile(r, L, idx)) continue;
                Tex3DS_SubTexture sub = { (u16)tp, (u16)tp, 0.0f, 1.0f, 1.0f, 0.0f };
                C2D_Image im = { &L->tex[idx], &sub };
                float px = floorf(ox + i * tileW);
                float sx = (floorf(ox + (i + 1) * tileW) - px) / (float)tp;
                C2D_DrawImageAt(im, px, py, wantFront ? 0.6f : 0.2f, NULL, sx, sy);
            }
        }
    }
}

/* ==================== Player, Enemies, Projectiles & 8 Bosses ==================== */
typedef struct {
    float x, y, vx, vy;
    int facing, hp, maxHp, bonusMaxHp, silk, silkMax, nailDamage, spoolUpgrades, spoolFragments, maskShards;
    bool onGround, onWall, onLadder, jumping, hardLanding, dying, inWater, sitting;
    float dropThruT;
    /* 11 Core Abilities */
    bool hasDash, hasBrolly, hasWalljump, hasDoubleJump;
    bool hasChargeSlash, hasSuperJump, hasHarpoonDash, hasNeedolin, hasQuill, hasBind, hasSprint;
    /* 6 Silk Skills: 0=Silkspear 1=ThreadStorm 2=CrossStitch 3=Sharpdart 4=RuneRage 5=PaleNails */
    bool hasSilkSkill[6];
    int  activeSilkSkill;
    int  toolAmmo, activeTool;
    float fleaBrewT;
    int wallDir, airJumps, jumpSteps, jumpQueue, dashQueue;
    float coyoteT, turnT, dashT, dashCd, slashT, landT, invulnT, recoilT, recoilVx, bindT, bindCd, deathT;
    float wallStickT, wallClingCd, fallTime;
    float chargeT, sprintT, harpoonT, silkDashT, needolinT;
    bool prevSlashHeld, nextSlashCharged;
    int curAnim, animFrame, animDir, swingId;
    float animT;
    const char *stateName;
    float effRun, effJump, effDashCd;
    int rosaries, shards;
} Player;

typedef enum { EK_FLY = 0, EK_CRAWLER = 1, EK_BOSS = 2 } EnemyKind;
typedef enum {
    AI_CRAWL_PATROL = 0,
    AI_CRAWL_HOPPER = 1,
    AI_CRAWL_WARRIOR = 2,
    AI_CRAWL_RANGED = 3,
    AI_CRAWL_STATIC = 4,
    AI_FLY_DRILL = 5,
    AI_FLY_SHOOT = 6,
    AI_FLY_SWOOP = 7,
    AI_CRAWL_ROLLER = 8
} EnemyAIStyle;

typedef enum { ES_GONE = 0, ES_ALIVE = 1, ES_DYING_AIR = 2, ES_DEAD_LAND = 3, ES_BOSS_DYING = 4 } EnemyLife;
typedef struct {
    EnemyLife life;
    EnemyKind kind;
    EnemyAIStyle aiStyle;
    int bossType, bossPhase, stunsTriggered;
    float x, y, vx, vy, homeX, homeY, baseY, minX, maxX;
    int hp, maxHp, contactDmg, geoDrop, shardDrop, facing, state, lastSwing, nextStunHp;
    float timer, flashT, animT, kbVx, kbVy, turnT;
    bool aggro;
    char name[48];
} Enemy;

#define MAX_ESHOTS 12
typedef struct {
    bool active;
    float x, y, vx, vy, grav, life;
} EnemyShot;
static EnemyShot g_eshots[MAX_ESHOTS];

static void spawn_eshot(float x, float y, float vx, float vy, float grav) {
    for (int i = 0; i < MAX_ESHOTS; i++) {
        if (!g_eshots[i].active) {
            g_eshots[i].active = true;
            g_eshots[i].x = x; g_eshots[i].y = y;
            g_eshots[i].vx = vx; g_eshots[i].vy = vy;
            g_eshots[i].grav = grav;
            g_eshots[i].life = 2.6f;
            return;
        }
    }
}

static int classify_enemy_contact_dmg(const char *nm, EnemyKind kind, int hp) {
    if (kind == EK_BOSS) return 2;
    if (hp >= 40) return 2;
    if (nm && (strstr(nm, "Bone_Thumper") || strstr(nm, "Bone_Goomba_Large") || strstr(nm, "Rock_Roller") ||
               strstr(nm, "Mite_Heavy") || strstr(nm, "Coral_Warrior") || strstr(nm, "Automaton_EX") ||
               strstr(nm, "Heavy") || strstr(nm, "Giant")))
        return 2;
    return 1;
}

static EnemyAIStyle classify_enemy_ai(const char *nm, EnemyKind kind) {
    if (!nm) return (kind == EK_FLY) ? AI_FLY_SWOOP : AI_CRAWL_PATROL;
    if (kind == EK_FLY) {
        if (strstr(nm, "MossBone_Fly") || strstr(nm, "Mossbone_Fly") || strstr(nm, "Drill"))
            return AI_FLY_DRILL;
        if (strstr(nm, "Spitter") || strstr(nm, "Aspid") || strstr(nm, "Bomber") ||
            strstr(nm, "Throw") || strstr(nm, "Hunter_Fly") || strstr(nm, "Dock_Flyer") ||
            strstr(nm, "Drifter") || strstr(nm, "Automaton_01") || strstr(nm, "Cannon") ||
            strstr(nm, "Bone_Flyer") || strstr(nm, "Shooter") || strstr(nm, "Conch"))
            return AI_FLY_SHOOT;
        return AI_FLY_SWOOP;
    }
    if (strstr(nm, "Barnacle") || strstr(nm, "Turret"))
        return AI_CRAWL_STATIC;
    if (strstr(nm, "Thumper") || strstr(nm, "Roller") || strstr(nm, "Goomba_Large") ||
        strstr(nm, "Charger") || strstr(nm, "Brute"))
        return AI_CRAWL_ROLLER;
    if (strstr(nm, "Spitter") || strstr(nm, "Cannon") || strstr(nm, "Hookshot") ||
        strstr(nm, "Throw") || strstr(nm, "Bomber") || strstr(nm, "Slinger") ||
        strstr(nm, "Tar_Slug"))
        return AI_CRAWL_RANGED;
    if (strstr(nm, "Hopper") || strstr(nm, "Mite") || strstr(nm, "Pilgrim_01") ||
        strstr(nm, "Blade_Spider") || strstr(nm, "Pouncer") || strstr(nm, "Flea") || strstr(nm, "Scuttler") ||
        strstr(nm, "Dustroach") || strstr(nm, "Skater") || strstr(nm, "Grasshopper") || strstr(nm, "Prawn") ||
        strstr(nm, "Crypt_Worm") || strstr(nm, "Fields_Goomba"))
        return AI_CRAWL_HOPPER;
    if (strstr(nm, "Bone_Hunter") || strstr(nm, "Song_Reed") || strstr(nm, "Dock_Worker") ||
        strstr(nm, "Pilgrim_02") || strstr(nm, "Pilgrim_03") || strstr(nm, "Song_Pilgrim") ||
        strstr(nm, "Pilgrim") || strstr(nm, "Swamp_Goomba") || strstr(nm, "Slammer") || strstr(nm, "Slasher") ||
        strstr(nm, "Pirate") || strstr(nm, "Scholar") || strstr(nm, "Sentry") || strstr(nm, "Shield") ||
        strstr(nm, "Coral_Warrior") || strstr(nm, "Crowman") || strstr(nm, "Puncher") ||
        strstr(nm, "Ant_") || strstr(nm, "Guard") || strstr(nm, "Automaton"))
        return AI_CRAWL_WARRIOR;
    return AI_CRAWL_PATROL;
}

static bool  g_arenaLocked = false;
static float g_arenaMinX = 0.0f, g_arenaMaxX = 0.0f, g_arenaFloorY = 0.0f;
static int   g_bossMoveCycle = 0;

#define MAX_BOSS_ROCKS 8
typedef struct {
    bool active;
    float x, y, vy, floorY, anticT;
} BossRock;
static BossRock g_bossRocks[MAX_BOSS_ROCKS];

typedef struct {
    bool active;
    int kind; /* 0 = Silkspear, 1 = Pale Nail (homing) */
    float x, y, vx, vy, life;
    int damage, swingId;
} Projectile;

typedef struct {
    bool active;
    int kind; // 0 = rosary bead, 1..3 = boss_chunk_0..2, 4 = shell shard, 5 = moss_berry
    int val;
    float x, y, vx, vy, life;
} Drop;

#define MAX_ENEMIES 128
#define MAX_DROPS   96
#define MAX_PARTS   96
#define MAX_PROJ    16
static Enemy g_enemies[MAX_ENEMIES];
static int g_nEnemies = 0;
static Projectile g_proj[MAX_PROJ];
static Drop g_drops[MAX_DROPS];
static bool g_bossDefeated = false;

#ifdef __HOST__
static bool g_hostGodMode = false;
static bool g_hostAutoChase = false;
static bool g_hostTargetBoss = false;
static char g_hostTargetName[48] = "";
static struct {
    float minX, maxX, minY, maxY, maxVx, maxVy, minVy, maxWaterVx;
    int jumps, dashes, slashes, hitsLanded, totalDmgDealt, enemiesKilled, deaths, binds, benchesRested, waterTouches, gateTransitions;
    int silkSkillsCast, silkSkillDamage, chargeSlashes, superJumps, harpoonDashes, needolinPlays, roomsMapped, pickupsCollected;
    int bossRoars, bossPhaseMax, bossStuns, bossDefeated;
    int platLandings, ladderClimbs, spoolsBroken, shopPurchases, dialoguesOpened;
    char lastTrans[192];
} HMET;
#endif

static Player P;
static Room R;
static float camx, camy;
static float g_shakeT = 0.0f;

typedef struct {
    bool active;
    float x, y, vx, vy, life, maxLife, sz, grav;
    u8 r, g, b, a;
    bool ambient;
} Particle;
static Particle g_parts[MAX_PARTS];
static float g_ambSpawnT = 0.0f;
static float g_runDustT = 0.0f;

static float frand01(void) { return (float)(rand() & 1023) / 1023.0f; }

static void spawn_part(float x, float y, float vx, float vy, float life, float sz, float grav, u8 r, u8 g, u8 b, u8 a, bool amb) {
    for (int i = 0; i < MAX_PARTS; i++) {
        if (!g_parts[i].active) {
            g_parts[i] = (Particle){ true, x, y, vx, vy, life, life, sz, grav, r, g, b, a, amb };
            return;
        }
    }
}

static void burst_parts(float x, float y, int n, float spd, float life, float sz, float grav, u8 r, u8 g, u8 b) {
    for (int i = 0; i < n; i++) {
        float ang = frand01() * 6.28318f;
        float s = spd * (0.35f + 0.65f * frand01());
        spawn_part(x, y, cosf(ang) * s, sinf(ang) * s + 1.5f, life * (0.6f + 0.5f * frand01()), sz, grav, r, g, b, 225, false);
    }
}

static void update_parts(float dt) {
    // Ambient biome spores / embers around camera
    g_ambSpawnT -= dt;
    if (g_ambSpawnT <= 0) {
        g_ambSpawnT = 0.14f;
        float ax = camx + (frand01() - 0.5f) * 26.0f;
        float ay = camy + (frand01() - 0.5f) * 16.0f;
        if (!strcmp(R.id, "bonetown")) {
            spawn_part(ax, ay, 0.35f + frand01() * 0.4f, 0.45f + frand01() * 0.5f, 3.6f, 2.2f, 0.0f, 255, 195, 130, 145, true);
        } else if (!strcmp(R.id, "tut_03") && !g_bossDefeated) {
            spawn_part(ax, ay, (frand01() - 0.5f) * 0.9f, -0.4f + frand01() * 0.9f, 3.0f, 2.4f, 0.0f, 225, 120, 110, 135, true);
        } else {
            spawn_part(ax, ay, (frand01() - 0.5f) * 0.6f, 0.25f + frand01() * 0.45f, 4.0f, 2.3f, 0.0f, 185, 245, 165, 145, true);
        }
    }
    // Dash silk trail
    if (P.dashT > 0) {
        spawn_part(P.x - P.facing * 0.4f, P.y + 0.9f + (frand01() - 0.5f) * 0.6f,
                   -P.facing * 2.0f, (frand01() - 0.5f) * 1.5f, 0.22f, 3.2f, 0.0f, 255, 225, 230, 210, false);
    }
    // Bind heal inward white silk swirl
    if (P.bindT > 0) {
        float ang = g_uiClock * 16.0f + frand01() * 3.14f;
        float rad = 2.0f;
        spawn_part(P.x + cosf(ang) * rad, P.y + 1.0f + sinf(ang) * rad,
                   -cosf(ang) * 5.0f, -sinf(ang) * 5.0f, 0.30f, 2.6f, 0.0f, 255, 252, 245, 230, false);
    }
    // Run footstep dust
    if (P.onGround && fabsf(P.vx) > 2.0f && P.dashT <= 0) {
        g_runDustT -= dt;
        if (g_runDustT <= 0) {
            g_runDustT = 0.12f;
            spawn_part(P.x - P.facing * 0.25f, P.y + 0.15f, -P.facing * 1.2f, 0.8f + frand01(), 0.28f, 2.5f, 3.0f, 185, 200, 175, 140, false);
        }
    }
    for (int i = 0; i < MAX_PARTS; i++) {
        Particle *pt = &g_parts[i];
        if (!pt->active) continue;
        pt->life -= dt;
        if (pt->life <= 0) { pt->active = false; continue; }
        pt->vy -= pt->grav * dt;
        pt->x += pt->vx * dt;
        pt->y += pt->vy * dt;
        if (pt->ambient) pt->x += sinf(g_uiClock * 1.8f + i) * 0.25f * dt;
    }
}

static void set_additive(bool on) {
    C2D_Flush();
    if (on) C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_SRC_ALPHA, GPU_ONE, GPU_SRC_ALPHA, GPU_ONE);
    else    C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_SRC_ALPHA, GPU_ONE_MINUS_SRC_ALPHA, GPU_SRC_ALPHA, GPU_ONE_MINUS_SRC_ALPHA);
}

static void draw_glow(float sx, float sy, float z, float sc, u8 r, u8 g, u8 b, u8 a) {
    if (S_FX.nframes <= 0 || a < 2) return;
    const Frame *f = &S_FX.frames[0];
    C2D_ImageTint t;
    C2D_PlainImageTint(&t, C2D_Color32(r, g, b, a), 1.0f);
    C2D_DrawImageAt(f->img, floorf(sx + f->ox * sc), floorf(sy + f->oy * sc), z, &t, sc, sc);
}

static void draw_parts(float cx, float cy) {
    // True PICA200 additive blending for glowing spores & hit sparks (exact hk3ds method!)
    set_additive(true);
    for (int i = 0; i < MAX_PARTS; i++) {
        Particle *pt = &g_parts[i];
        if (!pt->active) continue;
        float t = pt->life / pt->maxLife;
        float fade = pt->ambient ? sinf(t * 3.14159f) : t;
        u8 al = (u8)(pt->a * fade);
        if (al < 4) continue;
        float sx = (pt->x - cx) * PPU + TOP_W / 2.0f;
        float sy = (cy - pt->y) * PPU + TOP_H / 2.0f;
        if (sx < -16 || sx > TOP_W + 16 || sy < -16 || sy > TOP_H + 16) continue;
        if (pt->ambient) {
            draw_glow(sx, sy, 0.58f, pt->sz * 0.11f, pt->r, pt->g, pt->b, (u8)(al * 0.55f));
            draw_glow(sx, sy, 0.59f, 0.045f, 255, 255, 235, al);
        } else {
            draw_glow(sx, sy, 0.58f, pt->sz * 0.09f * (0.4f + 0.6f * t), pt->r, pt->g, pt->b, al);
        }
    }
    set_additive(false);
}

/* ==================== Animated Real PC Silksong VFX Pool (ss_vfx.spr) ==================== */
static void vfx_draw(const char *name, float cx, float cy, float sc, float z, bool flipX, u8 alpha) {
    int fi = spr_named(&S_VFX, name);
    if (fi < 0 || alpha < 2) return;
    const Frame *f = &S_VFX.frames[fi];
    C2D_ImageTint tint;
    const C2D_ImageTint *useT = NULL;
    if (alpha < 252) {
        C2D_PlainImageTint(&tint, C2D_Color32(255, 255, 255, alpha), 0.0f);
        /* Note: tint alpha multiplier on citro2d uses blend=1.0 when tinting alpha */
        tint.corners[0].color = tint.corners[1].color = tint.corners[2].color = tint.corners[3].color = C2D_Color32(255, 255, 255, alpha);
        tint.corners[0].blend = tint.corners[1].blend = tint.corners[2].blend = tint.corners[3].blend = 0.35f;
        useT = &tint;
    }
    if (!flipX) {
        C2D_DrawImageAt(f->img, floorf(cx + f->ox * sc), floorf(cy + f->oy * sc), z, useT, sc, sc);
    } else {
        Tex3DS_SubTexture ms = f->sub;
        float tl = ms.left; ms.left = ms.right; ms.right = tl;
        C2D_Image mi = { f->img.tex, &ms };
        C2D_DrawImageAt(mi, floorf(cx - (f->ox + f->w) * sc), floorf(cy + f->oy * sc), z, useT, sc, sc);
    }
}

#define MAX_VFX 24
typedef struct {
    bool active, flipX, additive;
    char prefix[20];
    int nframes;
    float x, y, t, dur, sc0, sc1;
} VfxInst;
static VfxInst g_vfx[MAX_VFX];

static void vfx_spawn(const char *prefix, int nframes, float x, float y, float dur, float sc0, float sc1, bool flipX, bool additive) {
    if (!prefix || nframes < 1 || dur <= 0.0f) return;
    int slot = -1;
    float oldest = -1.0f;
    for (int i = 0; i < MAX_VFX; i++) {
        if (!g_vfx[i].active) { slot = i; break; }
        float frac = g_vfx[i].t / g_vfx[i].dur;
        if (frac > oldest) { oldest = frac; slot = i; }
    }
    if (slot < 0) slot = 0;
    VfxInst *v = &g_vfx[slot];
    v->active = true; v->flipX = flipX; v->additive = additive;
    snprintf(v->prefix, sizeof v->prefix, "%s", prefix);
    v->nframes = nframes; v->x = x; v->y = y; v->t = 0.0f; v->dur = dur; v->sc0 = sc0; v->sc1 = sc1;
}

static void update_vfx(float dt) {
    for (int i = 0; i < MAX_VFX; i++) {
        if (!g_vfx[i].active) continue;
        g_vfx[i].t += dt;
        if (g_vfx[i].t >= g_vfx[i].dur) g_vfx[i].active = false;
    }
}

static void draw_vfx(float cx, float cy) {
    for (int i = 0; i < MAX_VFX; i++) {
        VfxInst *v = &g_vfx[i];
        if (!v->active) continue;
        float u = v->t / v->dur;
        if (u < 0.0f) u = 0.0f;
        if (u > 1.0f) u = 1.0f;
        int fi = (int)(u * v->nframes);
        if (fi >= v->nframes) fi = v->nframes - 1;
        char nm[28];
        if (v->nframes == 1) snprintf(nm, sizeof nm, "%s", v->prefix);
        else snprintf(nm, sizeof nm, "%s%d", v->prefix, fi);
        float sc = v->sc0 + (v->sc1 - v->sc0) * u;
        float sx = (v->x - cx) * PPU + TOP_W / 2.0f;
        float sy = (cy - v->y) * PPU + TOP_H / 2.0f;
        if (sx < -120 || sx > TOP_W + 120 || sy < -120 || sy > TOP_H + 120) continue;
        u8 al = (u8)((u < 0.72f ? 1.0f : (1.0f - (u - 0.72f) / 0.28f)) * 255.0f);
        if (v->additive) set_additive(true);
        vfx_draw(nm, sx, sy, sc, 0.62f, v->flipX, al);
        if (v->additive) set_additive(false);
    }
}

static void draw_room_backdrop(float cx) {
    // Deep subtle backdrop derived from official SceneManager defaultColor (no muddy wash!)
    u8 tr = (u8)(R.dc[0] * 42.0f), tg = (u8)(R.dc[1] * 64.0f), tb = (u8)(R.dc[2] * 56.0f);
    u8 br = (u8)(R.dc[0] * 14.0f), bg = (u8)(R.dc[1] * 22.0f), bb = (u8)(R.dc[2] * 20.0f);
    u32 topC = C2D_Color32(tr, tg, tb, 255);
    u32 botC = C2D_Color32(br, bg, bb, 255);
    C2D_DrawRectangle(0, 0, 0.05f, TOP_W, TOP_H, topC, topC, botC, botC);
}

static void draw_hero_light(float sx, float sy) {
    // Exact hk3ds HeroLight: TRUE PICA200 additive blending behind Hornet, tinted by SceneManager.heroLightColor!
    set_additive(true);
    u8 hr = (u8)(R.hl[0] * 255.0f);
    u8 hg = (u8)(R.hl[1] * 255.0f);
    u8 hb = (u8)(R.hl[2] * 255.0f);
    u8 ha = (u8)(R.hl[3] * 68.0f);
    draw_glow(sx, sy, 0.47f, 2.5f, hr, hg, hb, ha);
    set_additive(false);
}

static void draw_room_filter(void) {
    // Exact hk3ds approach: NO muddy screen-wide color wash (ColorCorrectionCurves are already baked 1:1 into pixels!).
    // Only a subtle pure-black outer edge vignette.
    u32 vigDark = C2D_Color32(0, 0, 0, 80);
    u32 vigClr  = C2D_Color32(0, 0, 0, 0);
    C2D_DrawRectangle(0, 0, 0.66f, TOP_W, 24, vigDark, vigDark, vigClr, vigClr);
    C2D_DrawRectangle(0, TOP_H - 26, 0.66f, TOP_W, 26, vigClr, vigClr, vigDark, vigDark);
    C2D_DrawRectangle(0, 0, 0.66f, 20, TOP_H, vigDark, vigClr, vigDark, vigClr);
    C2D_DrawRectangle(TOP_W - 20, 0, 0.66f, 20, TOP_H, vigClr, vigDark, vigClr, vigDark);
}

static void spawn_drop_val(int kind, float x, float y, float vx, float vy, int val) {
    for (int i = 0; i < MAX_DROPS; i++) {
        if (!g_drops[i].active) {
            g_drops[i] = (Drop){ true, kind, val > 0 ? val : 1, x, y, vx, vy, (kind == 0 || kind == 4 || kind == 5) ? 14.0f : 6.0f };
            return;
        }
    }
}

static void spawn_drop(int kind, float x, float y, float vx, float vy) {
    spawn_drop_val(kind, x, y, vx, vy, 1);
}

static int classify_boss_type(const char *room, const char *name) {
    if (!strcmp(room, "tut_03") || strstr(name, "Mossbone") || strstr(name, "Moss")) return 0;
    if (strstr(name, "Bell") || strstr(name, "Bone_Beast") || strstr(name, "Beast")) return 1;
    if (strstr(name, "Lace") || !strncmp(room, "dock_", 5)) return 2;
    if (strstr(name, "Skull") || strstr(name, "Chorus") || !strncmp(room, "bone_", 5)) return 3;
    if (strstr(name, "Moor") || strstr(name, "Vampire") || !strncmp(room, "greymoor_", 9)) return 4;
    if (strstr(name, "Splinter") || !strncmp(room, "shellwood_", 10)) return 5;
    if (strstr(name, "Widow") || strstr(name, "Phantom") || strstr(name, "Spinner") || !strncmp(room, "bell", 4)) return 6;
    return 7; /* Coral / Citadel / Abyss / Bay DLC bosses */
}

static bool boss_is_grounded(const Enemy *e) {
    if (!e || e->kind != EK_BOSS) return false;
    if (e->bossType == 0 || e->bossType == 4 || e->bossType == 5) return false;
    const char *n = e->name;
    if (strstr(n, "Fly") || strstr(n, "Gull") || strstr(n, "Flea") || strstr(n, "Silk_Boss") ||
        strstr(n, "Angel") || strstr(n, "Driller") || strstr(n, "Ball") || strstr(n, "Zap_Core") ||
        strstr(n, "Thread_Core") || strstr(n, "Abyss_Mass") || strstr(n, "Roof_Crab") ||
        strstr(n, "Mossbone") || strstr(n, "Moor") || strstr(n, "Splinter") || strstr(n, "Flower_Queen"))
        return false;
    return true;
}

static bool find_open_air(int *ix, int *iy) {
    if (!room_solid(&R, *ix, *iy)) return true;
    for (int r = 1; r <= 24; r++) {
        for (int dy = -r; dy <= r; dy++) {
            for (int dx = -r; dx <= r; dx++) {
                if (abs(dx) != r && abs(dy) != r) continue;
                int nx = *ix + dx, ny = *iy + dy;
                if (nx >= 2 && nx < R.w - 2 && ny >= 2 && ny < R.h - 2 && !room_solid(&R, nx, ny)) {
                    *ix = nx; *iy = ny;
                    return true;
                }
            }
        }
    }
    return false;
}

static void npcs_reset(void);

static void spawn_enemies_for_room(const char *id) {
    g_nEnemies = 0;
    memset(g_enemies, 0, sizeof g_enemies);
    memset(g_drops, 0, sizeof g_drops);
    memset(g_waves, 0, sizeof g_waves);
    memset(g_flyFleas, 0, sizeof g_flyFleas);
    g_pickupIdx = -1; g_pickupPhase = 0; g_pickupT = 0.0f;
    npcs_reset();
    memset(g_parts, 0, sizeof g_parts);
    memset(g_proj, 0, sizeof g_proj);

    // Load ALL authentic Unity HealthManager enemies from in-memory cache (zero SD I/O!)
    // Format: room kind hp geo shards x y name
    {
        char eline[192], rn[40], ek[24], enm[48]; int hp = 15, geo = 0, sh = 0; float ex = 0, ey = 0;
        size_t epos = 0, idLen = strlen(id);
        while (g_nEnemies < MAX_ENEMIES && tc_next_match(&g_tcEnemies, &epos, id, idLen, eline, sizeof eline)) {
            if (sscanf(eline, "%39s %23s %d %d %d %f %f %47s", rn, ek, &hp, &geo, &sh, &ex, &ey, enm) != 8) continue;
            bool isBoss = !strncmp(ek, "boss", 4);
            if (isBoss) {
                // Skip non-combat ambient fly-bys, multi-part boss body coils/spikes/butts, replaced dev objects, & invincible 9999+ HP helpers!
                if (strstr(enm, "Ambient") || strstr(enm, "ambient") || strstr(enm, "Receiver") ||
                    strstr(enm, "_Coil") || strstr(enm, "_Butt") || strstr(enm, "_Spike") ||
                    strstr(enm, "replaced") || strstr(enm, "Centipede_Trap") || hp >= 9999) continue;
                if ((!strcmp(id, "tut_03") && g_bossDefeated) || pickup_was_collected(id, "boss_defeated", 0, 0)) continue;
                Enemy *b = &g_enemies[g_nEnemies++];
                memset(b, 0, sizeof *b);
                b->life = ES_ALIVE; b->kind = EK_BOSS;
                b->bossType = classify_boss_type(id, enm);
                b->bossPhase = 1;
                b->stunsTriggered = 0;
                if (!strcmp(id, "tut_03") && (!strcmp(ek, "boss_mbm") || !strncmp(enm, "Mossbone_Mother", 15))) {
                    // Exact official tut_03.bundle coordinates: Centre X=57.37, Left X=46.43, Right X=67.92, MaxH=23.8, BotY=15.8
                    b->x = 57.37f; b->y = 22.8f; b->homeX = 57.37f; b->homeY = 22.2f; b->baseY = 15.8f;
                    b->minX = 46.43f; b->maxX = 67.92f;
                } else {
                    int bix = (int)floorf(ex), biy = (int)floorf(ey);
                    if (bix < 2) bix = 2;
                    if (bix > R.w - 3) bix = R.w - 3;
                    if (biy < 2) biy = 2;
                    if (biy > R.h - 3) biy = R.h - 3;
                    if (!find_open_air(&bix, &biy)) { g_nEnemies--; continue; }
                    float bx = (bix == (int)floorf(ex)) ? ex : ((float)bix + 0.5f);
                    float by = (biy == (int)floorf(ey)) ? ey : ((float)biy + 0.5f);
                    // Raycast straight down to find the TRUE arena floor below flying/perched bosses!
                    int fy = biy;
                    while (fy > 2 && !room_solid(&R, bix, fy - 1)) fy--;
                    float realFloorY = (float)fy;
                    b->x = bx; b->homeX = bx;
                    b->baseY = realFloorY;
                    if (boss_is_grounded(b)) {
                        b->y = realFloorY + 0.55f;
                        b->homeY = realFloorY + 0.55f;
                    } else {
                        b->y = by + 0.3f;
                        b->homeY = fminf(by + 1.5f, realFloorY + 5.2f);
                        if (b->homeY < realFloorY + 2.5f) b->homeY = realFloorY + 3.5f;
                    }
                    b->minX = fmaxf(2.0f, bx - 22.0f); b->maxX = fminf((float)R.w - 2.0f, bx + 22.0f);
                }
                b->hp = b->maxHp = hp; b->contactDmg = classify_enemy_contact_dmg(enm, EK_BOSS, hp); b->geoDrop = geo > 0 ? geo : 12; b->shardDrop = sh;
                b->facing = -1; b->state = 6; b->nextStunHp = (hp * 2) / 3; b->timer = 0.0f; b->aggro = false;
                snprintf(b->name, sizeof b->name, "%s", enm);
            } else if (!strcmp(ek, "fly")) {
                int fix = (int)floorf(ex), fiy = (int)floorf(ey);
                if (fix < 2) fix = 2;
                if (fix > R.w - 3) fix = R.w - 3;
                if (fiy < 2) fiy = 2;
                if (fiy > R.h - 3) fiy = R.h - 3;
                if (!find_open_air(&fix, &fiy)) continue;
                Enemy *e = &g_enemies[g_nEnemies++];
                memset(e, 0, sizeof *e);
                e->life = ES_ALIVE; e->kind = EK_FLY;
                float fx = (fix == (int)floorf(ex)) ? ex : ((float)fix + 0.5f);
                float fy = (fiy == (int)floorf(ey)) ? ey : ((float)fiy + 0.5f);
                e->x = e->homeX = fx; e->y = e->homeY = fy; e->vx = 2.5f;
                e->minX = fmaxf(2.0f, fx - 12.0f); e->maxX = fminf((float)R.w - 2.0f, fx + 12.0f);
                e->hp = e->maxHp = hp; e->contactDmg = classify_enemy_contact_dmg(enm, EK_FLY, hp); e->geoDrop = geo; e->shardDrop = sh; e->facing = -1;
                e->aiStyle = classify_enemy_ai(enm, EK_FLY);
                snprintf(e->name, sizeof e->name, "%s", enm);
            } else {
                int ix = (int)floorf(ex), iy = (int)floorf(ey);
                if (ix < 2) ix = 2;
                if (ix > R.w - 3) ix = R.w - 3;
                if (iy < 2) iy = 2;
                if (iy > R.h - 3) iy = R.h - 3;
                /* Push out of solid rock and snap cleanly onto solid floor */
                int tries = 0;
                while (room_solid(&R, ix, iy) && iy < R.h - 3 && tries++ < 24) iy++;
                if (room_solid(&R, ix, iy) && !find_open_air(&ix, &iy)) continue;
                while (!room_solid(&R, ix, iy - 1) && iy > 2) iy--;
                if (room_solid(&R, ix, iy)) continue;
                Enemy *e = &g_enemies[g_nEnemies++];
                memset(e, 0, sizeof *e);
                e->life = ES_ALIVE; e->kind = EK_CRAWLER;
                float cx = (ix == (int)floorf(ex)) ? ex : ((float)ix + 0.5f);
                e->x = e->homeX = cx; e->y = e->homeY = (float)iy + 0.55f; e->vx = 2.6f;
                e->minX = 2.0f; e->maxX = (float)R.w - 2.0f;
                e->hp = e->maxHp = hp; e->contactDmg = classify_enemy_contact_dmg(enm, EK_CRAWLER, hp); e->geoDrop = geo; e->shardDrop = sh; e->facing = 1;
                e->aiStyle = classify_enemy_ai(enm, EK_CRAWLER);
                snprintf(e->name, sizeof e->name, "%s", enm);
            }
        }
    }
}

static void play_bgm_if_exists(const char *path, bool loop, float vol, const char *fallback) {
    struct stat st;
    if (stat(path, &st) == 0) ss_audio_bgm(path, loop, vol);
    else ss_audio_bgm(fallback, loop, vol);
}

static void play_room_bgm(const char *id) {
    if (!strcmp(id, "bonetown")) ss_audio_bgm("romfs:/audio/bgm_town.ogg", true, 0.55f);
    else if (!strcmp(id, "tut_03") && g_bossDefeated) ss_audio_bgm("romfs:/audio/bgm_win.ogg", false, 0.60f);
    else if (!strncmp(id, "bay_", 4)) ss_audio_bgm("romfs:/audio/bgm_bay.ogg", true, 0.55f);
    else if (!strncmp(id, "abyss_", 6)) ss_audio_bgm("romfs:/audio/bgm_abyss.ogg", true, 0.55f);
    else if (!strncmp(id, "cog_", 4)) play_bgm_if_exists("romfs:/audio/bgm_cog.ogg", true, 0.55f, "romfs:/audio/bgm_song.ogg");
    else if (!strncmp(id, "cradle_", 7)) play_bgm_if_exists("romfs:/audio/bgm_cradle.ogg", true, 0.55f, "romfs:/audio/bgm_song.ogg");
    else if (!strncmp(id, "library_", 8)) play_bgm_if_exists("romfs:/audio/bgm_library.ogg", true, 0.55f, "romfs:/audio/bgm_song.ogg");
    else if (!strncmp(id, "slab_", 5)) play_bgm_if_exists("romfs:/audio/bgm_slab.ogg", true, 0.55f, "romfs:/audio/bgm_song.ogg");
    else if (!strncmp(id, "swamp_", 6)) play_bgm_if_exists("romfs:/audio/bgm_swamp.ogg", true, 0.55f, "romfs:/audio/bgm_greymoor.ogg");
    else if (!strncmp(id, "understore_", 11) || !strncmp(id, "under_", 6)) play_bgm_if_exists("romfs:/audio/bgm_understore.ogg", true, 0.55f, "romfs:/audio/bgm_song.ogg");
    else if (!strncmp(id, "ward_", 5)) play_bgm_if_exists("romfs:/audio/bgm_ward.ogg", true, 0.55f, "romfs:/audio/bgm_song.ogg");
    else if (!strncmp(id, "wisp_", 5)) play_bgm_if_exists("romfs:/audio/bgm_wisp.ogg", true, 0.55f, "romfs:/audio/bgm_greymoor.ogg");
    else if (!strncmp(id, "aqueduct_", 9)) play_bgm_if_exists("romfs:/audio/bgm_aqueduct.ogg", true, 0.55f, "romfs:/audio/bgm_docks.ogg");
    else if (!strncmp(id, "arborium_", 9)) play_bgm_if_exists("romfs:/audio/bgm_arborium.ogg", true, 0.55f, "romfs:/audio/bgm_shellwood.ogg");
    else if (!strncmp(id, "organ_", 6)) play_bgm_if_exists("romfs:/audio/bgm_organ.ogg", true, 0.55f, "romfs:/audio/bgm_song.ogg");
    else if (!strncmp(id, "peak_", 5)) play_bgm_if_exists("romfs:/audio/bgm_peak.ogg", true, 0.55f, "romfs:/audio/bgm_bone.ogg");
    else if (!strncmp(id, "clover_", 7)) play_bgm_if_exists("romfs:/audio/bgm_clover.ogg", true, 0.55f, "romfs:/audio/bgm_moss.ogg");
    else if (!strncmp(id, "wilds_", 6)) play_bgm_if_exists("romfs:/audio/bgm_wilds.ogg", true, 0.55f, "romfs:/audio/bgm_bone.ogg");
    else if (!strncmp(id, "song_", 5)) ss_audio_bgm("romfs:/audio/bgm_song.ogg", true, 0.55f);
    else if (!strncmp(id, "bell", 4)) ss_audio_bgm("romfs:/audio/bgm_bell.ogg", true, 0.55f);
    else if (!strncmp(id, "shell", 5)) ss_audio_bgm("romfs:/audio/bgm_shellwood.ogg", true, 0.55f);
    else if (!strncmp(id, "grey", 4)) ss_audio_bgm("romfs:/audio/bgm_greymoor.ogg", true, 0.55f);
    else if (!strncmp(id, "dock", 4)) ss_audio_bgm("romfs:/audio/bgm_docks.ogg", true, 0.55f);
    else if (!strncmp(id, "coral", 5)) ss_audio_bgm("romfs:/audio/bgm_coral.ogg", true, 0.55f);
    else if (!strncmp(id, "ant_", 4)) ss_audio_bgm("romfs:/audio/bgm_ant.ogg", true, 0.55f);
    else if (!strncmp(id, "bone", 4)) ss_audio_bgm("romfs:/audio/bgm_bone.ogg", true, 0.55f);
    else ss_audio_bgm("romfs:/audio/bgm_moss.ogg", true, 0.55f);
}

static void play_room_atmos(const char *id) {
    /* Layer the 21 authentic PC atmos_*.ogg ambient loops on NDSP Channel 1 */
    const char *p = NULL;
    if (!strncmp(id, "tut_", 4) || !strncmp(id, "mosstown", 8)) p = "romfs:/audio/sfx/atmos_moss_cave.ogg";
    else if (!strcmp(id, "room_forge") || !strncmp(id, "dock_", 5)) p = "romfs:/audio/sfx/atmos_deep_docks_interior.ogg";
    else if (!strncmp(id, "bone_east", 9)) p = "romfs:/audio/sfx/atmos_lava_far.ogg";
    else if (!strcmp(id, "bonetown") || !strncmp(id, "bone_", 5)) p = "romfs:/audio/sfx/atmos_blasted_steps.ogg";
    else if (!strncmp(id, "shell", 5)) p = "romfs:/audio/sfx/atmos_shellwood.ogg";
    else if (!strncmp(id, "grey", 4) || !strncmp(id, "halfway", 7)) p = "romfs:/audio/sfx/atmos_greymoor_interior.ogg";
    else if (!strncmp(id, "swamp", 5) || !strncmp(id, "shadow", 6)) p = "romfs:/audio/sfx/atmos_swamp.ogg";
    else if (!strncmp(id, "coral", 5)) p = "romfs:/audio/sfx/atmos_coral_gorge.ogg";
    else if (!strncmp(id, "cog_", 4)) p = "romfs:/audio/sfx/atmos_cogwork_core.ogg";
    else if (!strncmp(id, "weave", 5)) p = "romfs:/audio/sfx/atmos_weavers.ogg";
    else if (!strncmp(id, "dust_maze", 9)) p = "romfs:/audio/sfx/atmos_mistmaze.ogg";
    else if (!strncmp(id, "tube_", 5) || strstr(id, "_tube")) p = "romfs:/audio/sfx/atmos_inside_vent.ogg";
    else if (!strncmp(id, "cradle", 6) || !strncmp(id, "peak", 4)) p = "romfs:/audio/sfx/atmos_citadel_outside.ogg";
    else if (!strncmp(id, "song", 4) || !strncmp(id, "library", 7) || !strncmp(id, "hang_", 5) || !strncmp(id, "ward_", 5)) p = "romfs:/audio/sfx/atmos_citadel_halls.ogg";
    else if (!strncmp(id, "wilds", 5) || !strncmp(id, "ant_", 4)) p = "romfs:/audio/sfx/atmos_wilds.ogg";
    else if (!strncmp(id, "bay_", 4)) p = "romfs:/audio/sfx/atmos_thunder_storm.ogg";
    else if (!strncmp(id, "bell", 4)) p = "romfs:/audio/sfx/atmos_shellwood_no_wind.ogg";
    else if (!strncmp(id, "abyss", 5)) p = "romfs:/audio/sfx/atmos_lava_near_big.ogg";
    else p = "romfs:/audio/sfx/atmos_moss_cave.ogg";
    ss_audio_atmos(p, 0.24f);
}

static int   g_lastAreaId = -1;
static float g_areaBannerT = 0.0f;
static char  g_areaTitle[64] = "";

static int room_region_id(const char *id) {
    if (!id) return 0;
    if (!strcmp(id, "bonetown"))         return 1;
    if (!strncmp(id, "mosstown", 8))     return 2;
    if (!strncmp(id, "bone", 4))         return 3;
    if (!strncmp(id, "dock", 4))         return 4;
    if (!strncmp(id, "grey", 4))         return 5;
    if (!strncmp(id, "shell", 5))        return 6;
    if (!strncmp(id, "bell", 4))         return 7;
    if (!strncmp(id, "song_", 5) || !strncmp(id, "cog_", 4) || !strncmp(id, "library_", 8) || !strncmp(id, "cradle_", 7) || !strncmp(id, "ward_", 5))
                                         return 8;
    if (!strncmp(id, "coral", 5))        return 9;
    if (!strncmp(id, "abyss", 5))        return 10;
    if (!strncmp(id, "bay_", 4))         return 11;
    if (!strncmp(id, "ant_", 4))         return 12;
    if (!strncmp(id, "peak_", 5))        return 13;
    if (!strncmp(id, "swamp", 5) || !strncmp(id, "dust", 4))
                                         return 14;
    if (!strncmp(id, "slab_", 5))        return 15;
    if (!strncmp(id, "tut_", 4))         return 0;
    return 0;
}

static bool room_was_visited(const char *id) {
    for (int i = 0; i < g_roomsVisited; i++) {
        if (!strcmp(g_visitedRooms[i], id)) return true;
    }
    return false;
}

static void visit_room(const char *id) {
    if (!id || !id[0]) return;
    if (room_was_visited(id)) return;
    if (g_roomsVisited < 64) {
        snprintf(g_visitedRooms[g_roomsVisited], sizeof g_visitedRooms[0], "%s", id);
        g_roomsVisited++;
    }
}

static const char *region_name_loc(int aid) {
    static const char *AZH[16] = { "苔穴", "骨底镇", "苔藓乡", "髓骨洞窟", "深坞", "灰沼", "甲木林", "钟心镇", "圣堡", "珊瑚峡谷", "深渊", "纺络海湾", "猎手行军", "费伊山", "罪途", "石板狱" };
    static const char *AEN[16] = { "MOSS GROTTO", "BONE BOTTOM", "MOSSLANDS", "THE MARROW", "DEEP DOCKS", "GREYMOOR", "SHELLWOOD", "BELLHART", "THE CITADEL", "CORAL GORGE", "THE ABYSS", "PHARLOOM BAY", "HUNTER'S MARCH", "MOUNT FAY", "SINNER'S ROAD", "THE SLAB" };
    static const char *AES[16] = { "GRUTA MUSGOSA", "FONDO ÓSEO", "TIERRAS MUSGOSAS", "LA MÉDULA", "MUELLES PROFUNDOS", "PÁRAMO GRIS", "BOSQUE CORAZA", "CAMPANILLA", "LA CIUDADELA", "CAÑÓN CORAL", "EL ABISMO", "BAHÍA PHARLOOM", "MARCHA CAZADORA", "MONTE FAY", "SENDA PECADORA", "LA LOSA" };
    if (aid < 0 || aid >= 16) aid = 0;
    return (g_lang == LANG_ZH) ? AZH[aid] : (g_lang == LANG_ES ? AES[aid] : AEN[aid]);
}

static void trigger_area_banner(const char *id) {
    int aid = room_region_id(id);
    if (aid != g_lastAreaId) {
        g_lastAreaId = aid;
        snprintf(g_areaTitle, sizeof g_areaTitle, "%s", region_name_loc(aid));
        g_areaBannerT = 3.4f;
    }
}

static bool hit_box(float cx, float cy, float hw, float hh);

static void enter_room_gate(const char *id, const char *entryGate) {
    if (!room_load(&R, id)) return;
    visit_room(id);
    trigger_area_banner(id);
    float sx = R.spawnx, sy = R.spawny;
    int newFacing = P.facing ? P.facing : 1;
    if (entryGate && entryGate[0]) {
        for (int i = 0; i < R.ngates; i++) {
            if (!strcmp(R.gates[i].name, entryGate)) {
                sx = R.gates[i].ex;
                sy = R.gates[i].ey;
                if (!strncmp(entryGate, "left", 4)) newFacing = 1;
                else if (!strncmp(entryGate, "right", 5)) newFacing = -1;
                break;
            }
        }
    }
    P.x = sx; P.y = sy + 0.2f; P.facing = newFacing;
    // Universal safe gate-entry nudge: never spawn Hornet inside solid rock (e.g. bellway_03/04 fastTravel doors)
    if (hit_box(P.x, P.y + 0.80f, 0.35f, 0.75f)) {
        static const int DY_OFFS[] = { 0, 1, 2, 3, -1, 4 };
        static const int DX_OFFS[] = { 0, 1, -1, 2, -2, 3, -3, 4, -4 };
        bool nudged = false;
        for (int yi = 0; yi < 6 && !nudged; yi++) {
            for (int xi = 0; xi < 9 && !nudged; xi++) {
                float tx = sx + (float)DX_OFFS[xi];
                float ty = sy + 0.2f + (float)DY_OFFS[yi];
                if (tx >= 1.0f && tx <= (float)R.w - 1.0f && ty >= 1.0f && ty <= (float)R.h - 2.0f &&
                    !hit_box(tx, ty + 0.80f, 0.35f, 0.75f)) {
                    P.x = tx; P.y = ty;
                    nudged = true;
                }
            }
        }
    }
    g_weakMode = 0; g_weakT = 0.0f; g_faintT = 0.0f;
    g_pickupIdx = -1; g_pickupPhase = 0;
    P.vx = P.vy = 0; P.onGround = P.onWall = P.jumping = P.hardLanding = false;
    P.recoilT = 0.0f; P.recoilVx = 0.0f;
    if (entryGate && !strncmp(entryGate, "bot", 3)) {
        P.vy = 18.5f;
        int ix = (int)floorf(P.x), iy = (int)floorf(P.y);
        if (!room_solid(&R, ix, iy - 1)) {
            int pref = (!strcmp(id, "bonetown")) ? 1 : (P.facing ? P.facing : 1);
            int chosen = 0;
            int dirs[2] = { pref, -pref };
            for (int di = 0; di < 2 && !chosen; di++) {
                int d = dirs[di];
                for (int dx = 1; dx <= 5 && !chosen; dx++) {
                    for (int dy = -2; dy <= 3 && !chosen; dy++) {
                        if (room_solid(&R, ix + d * dx, iy + dy) &&
                            !room_solid(&R, ix + d * dx, iy + dy + 1) &&
                            !room_solid(&R, ix + d * dx, iy + dy + 2)) {
                            chosen = d;
                        }
                    }
                }
            }
            if (!chosen) {
                chosen = pref;
                if (hit_box(P.x + (float)chosen * 2.5f, P.y + 1.5f, 0.35f, 0.75f) &&
                    !hit_box(P.x - (float)chosen * 2.5f, P.y + 1.5f, 0.35f, 0.75f)) {
                    chosen = -chosen;
                }
            }
            P.vx = (float)chosen * 5.2f;
            P.recoilVx = P.vx;
            P.recoilT = 0.65f;
            P.facing = chosen;
        }
    } else if (entryGate && (!strncmp(entryGate, "left", 4) || !strncmp(entryGate, "right", 5))) {
        float aheadX = P.x + (float)newFacing * 1.5f;
        int ax = (int)floorf(aheadX), ay = (int)floorf(P.y);
        bool clearAhead = !hit_box(aheadX, P.y + 0.80f, 0.35f, 0.75f);
        bool floorAhead = room_solid(&R, ax, ay - 1) || room_solid(&R, ax, ay - 2);
        if (clearAhead && floorAhead) {
            P.vx = (float)newFacing * 5.8f;
            P.recoilVx = P.vx;
            P.recoilT = 0.22f;
        }
    }
    // Universal room-entry grace invulnerability (matches PC HeroController.EnterScene)
    if (P.invulnT < 0.75f) P.invulnT = 0.75f;
    // Hazard-safe entry nudge fallback
    for (int hi = 0; hi < R.nhazards; hi++) {
        HazardBox *hz = &R.hazards[hi];
        if (P.x >= hz->x0 - 0.35f && P.x <= hz->x1 + 0.35f &&
            P.y >= hz->y0 - 0.35f && P.y <= hz->y1 + 0.55f) {
            float safeY = hz->y1 + 0.6f;
            if (!hit_box(P.x, safeY + 0.80f, 0.35f, 0.75f)) {
                P.y = safeY;
            } else {
                float lx = hz->x0 - 0.8f, rx = hz->x1 + 0.8f;
                if (!hit_box(rx, P.y + 0.80f, 0.35f, 0.75f)) P.x = rx;
                else if (!hit_box(lx, P.y + 0.80f, 0.35f, 0.75f)) P.x = lx;
            }
            break;
        }
    }
    P.wallDir = P.airJumps = P.jumpSteps = P.jumpQueue = P.dashQueue = 0;
    P.coyoteT = P.turnT = P.dashT = P.dashCd = P.slashT = P.landT = 0;
    P.wallStickT = P.wallClingCd = P.fallTime = 0;
    g_safeX = P.x; g_safeY = P.y;
    for (int bi = 0; bi < NUM_BELLWAYS; bi++) {
        if (!strcmp(id, BELLWAYS[bi].room)) g_bellwayMask |= (1u << bi);
    }
    camx = P.x; camy = P.y + 1.5f;
    g_fadeT = 0.30f;
    g_gateCd = 0.85f;
    g_arenaLocked = false;
    memset(g_bossRocks, 0, sizeof g_bossRocks);
    memset(g_eshots, 0, sizeof g_eshots);
    g_bossMoveCycle = 0;
    spawn_enemies_for_room(id);
    room_prewarm_viewport(&R, camx, camy, 80);
    play_room_bgm(id);
    play_room_atmos(id);
    quests_on_enter_room(id);
#ifdef __HOST__
    if (P.hasQuill) HMET.roomsMapped++;
#endif
}

static void enter_room(const char *id, float sx, float sy, bool useSpawn) {
    if (useSpawn) { enter_room_gate(id, NULL); return; }
    if (!room_load(&R, id)) return;
    visit_room(id);
    trigger_area_banner(id);
    P.x = sx; P.y = sy + 0.3f;
    if (hit_box(P.x, P.y + 0.80f, 0.35f, 0.75f)) {
        static const int DY_OFFS[] = { 0, 1, 2, 3, -1, 4 };
        static const int DX_OFFS[] = { 0, 1, -1, 2, -2, 3, -3, 4, -4 };
        bool nudged = false;
        for (int yi = 0; yi < 6 && !nudged; yi++) {
            for (int xi = 0; xi < 9 && !nudged; xi++) {
                float tx = sx + (float)DX_OFFS[xi];
                float ty = sy + 0.3f + (float)DY_OFFS[yi];
                if (tx >= 1.0f && tx <= (float)R.w - 1.0f && ty >= 1.0f && ty <= (float)R.h - 2.0f &&
                    !hit_box(tx, ty + 0.80f, 0.35f, 0.75f)) {
                    P.x = tx; P.y = ty;
                    nudged = true;
                }
            }
        }
    }
    g_weakMode = 0; g_weakT = 0.0f; g_faintT = 0.0f;
    g_pickupIdx = -1; g_pickupPhase = 0;
    P.vx = P.vy = 0; P.onGround = P.onWall = P.jumping = P.hardLanding = false;
    P.recoilT = 0.0f; P.recoilVx = 0.0f;
    P.wallDir = P.airJumps = P.jumpSteps = P.jumpQueue = P.dashQueue = 0;
    P.coyoteT = P.turnT = P.dashT = P.dashCd = P.slashT = P.landT = 0;
    P.wallStickT = P.wallClingCd = P.fallTime = 0;
    g_safeX = P.x; g_safeY = P.y;
    for (int bi = 0; bi < NUM_BELLWAYS; bi++) {
        if (!strcmp(id, BELLWAYS[bi].room)) g_bellwayMask |= (1u << bi);
    }
    camx = P.x; camy = P.y + 1.5f;
    g_fadeT = 0.30f;
    g_gateCd = 0.85f;
    g_arenaLocked = false;
    memset(g_bossRocks, 0, sizeof g_bossRocks);
    memset(g_eshots, 0, sizeof g_eshots);
    g_bossMoveCycle = 0;
    spawn_enemies_for_room(id);
    room_prewarm_viewport(&R, camx, camy, 80);
    play_room_bgm(id);
    play_room_atmos(id);
    quests_on_enter_room(id);
#ifdef __HOST__
    if (P.hasQuill) HMET.roomsMapped++;
#endif
}

static void play_anim(const char *name, bool restart) {
    int idx = spr_anim(&S_HORNET, name);
    if (idx < 0) return;
    P.stateName = name;
    if (P.curAnim == idx && !restart) return;
    P.curAnim = idx; P.animT = 0; P.animFrame = 0; P.animDir = 1;
}

static bool tool_is_owned(int idx);
static void shop_reset(void);

static bool crest_is_owned(int c) {
    if (c == 0) return true; /* Hunter Crest is always owned at New Game */
    int unlocked = (g_bossDefeated ? 1 : 0) + (g_mossBerries / 2) + (g_fleasRescued / 3);
    return c <= unlocked;
}

static void player_init_new_game(void) {
    // 1:1 Silksong PlayerData.SetupNewPlayerData / [DefaultValue] attributes — zero junk starting gear!
    g_crest = PD_INIT_CREST_ID;
    for (int i = 0; i < NUM_TOOLS; i++) TOOLS[i].equipped = false;
    shop_reset();
    P.maxHp = PD_INIT_MAX_HEALTH;
    P.hp = PD_INIT_HEALTH;
    P.bonusMaxHp = 0;
    P.silk = PD_INIT_SILK;
    P.silkMax = PD_INIT_SILK_MAX;
    P.spoolUpgrades = 0;
    P.spoolFragments = 0;
    P.maskShards = 0;
    P.nailDamage = PD_INIT_NAIL_DAMAGE;
    P.rosaries = PD_INIT_GEO;
    P.toolAmmo = 0;
    P.activeTool = 0;
    P.fleaBrewT = 0.0f;
    P.shards = PD_INIT_SHELL_SHARDS;
    g_mossBerries = 0;
    g_fleasRescued = 0;
    g_bellwayMask = 0;
    g_nCollectedLog = 0;
    memset(g_collectedLog, 0, sizeof g_collectedLog);
    g_storyFlags = 0;
    g_mapsOwnedMask = 0;
    g_questsAccepted = 0; /* Granted after Chapel Maid wakeup dialogue in Bone Bottom */
    g_questsCompleted = 0;
    g_courierHp = 0;
    g_specialCharms = 0;
    g_relicsHeld = 0; g_relicsSold = 0;
    g_craftmetal = 0; g_paleOil = 0; g_simpleKeys = 0; g_needleTier = 0;
    g_bellhomeMask = 0; g_gramoTrack = 0; g_spaTickT = 0.0f;
    g_wishWallOpen = false; g_bellhomeDeskOpen = false; g_questBannerT = 0.0f;
    g_tubeMask = 0; g_tubeOpen = false; g_tubeSel = 0;
    g_subMask = 0; g_subOpen = false; g_subSel = 0;
    g_raceActive = false; g_raceT = 0.0f; g_raceBest = 0.0f;
    g_achMask = 0; g_npcGiftMask = 0;
    g_nJrnLog = 0; memset(g_jrnLog, 0, sizeof g_jrnLog); g_jrnModeLog = false; g_jrnLogSel = 0;
    g_weakT = 0.0f; g_weakShakeCd = 0.0f; g_weakMode = 0;
    g_faintT = 0.0f; g_storyDlgStage = 0;
    g_roomsVisited = 0; memset(g_visitedRooms, 0, sizeof g_visitedRooms);
    visit_room("tut_01");
    g_cocoonActive = false;
    g_cocoonRoom[0] = 0;
    g_cocoonX = 0; g_cocoonY = 0; g_cocoonRosaries = 0;
    g_bossDefeated = false;
    snprintf(g_benchRoom, sizeof g_benchRoom, "tut_01");
    g_benchX = 47.94f; g_benchY = 6.57f;
    g_hasSave = false;
    P.hasDash = PD_INIT_HAS_DASH != 0;
    P.hasBrolly = PD_INIT_HAS_BROLLY != 0;
    P.hasWalljump = PD_INIT_HAS_WALLJUMP != 0;
    P.hasDoubleJump = PD_INIT_HAS_DOUBLEJUMP != 0;
    P.hasChargeSlash = PD_INIT_HAS_CHARGE_SLASH != 0;
    P.hasSuperJump = PD_INIT_HAS_SUPER_JUMP != 0;
    P.hasHarpoonDash = PD_INIT_HAS_HARPOON_DASH != 0;
    P.hasNeedolin = PD_INIT_HAS_NEEDOLIN != 0;
    P.hasQuill = PD_INIT_HAS_QUILL != 0;
    P.hasBind = PD_INIT_HAS_BIND != 0;
    P.hasSprint = PD_INIT_HAS_SPRINT != 0;
    P.hasSilkSkill[0] = PD_INIT_HAS_NEEDLE_THROW != 0;
    P.hasSilkSkill[1] = PD_INIT_HAS_THREAD_SPHERE != 0;
    P.hasSilkSkill[2] = PD_INIT_HAS_PARRY != 0;
    P.hasSilkSkill[3] = PD_INIT_HAS_SILK_CHARGE != 0;
    P.hasSilkSkill[4] = PD_INIT_HAS_SILK_BOMB != 0;
    P.hasSilkSkill[5] = PD_INIT_HAS_SILK_BOSS_NEEDLE != 0;
    P.activeSilkSkill = 0;
}

static void player_reset(float sx, float sy) {
    P.x = sx; P.y = sy + 0.5f;
    P.vx = P.vy = 0; P.facing = 1;
    P.maxHp = PD_INIT_MAX_HEALTH + P.bonusMaxHp + (TOOLS[3].equipped ? 2 : 0);
    P.hp = P.maxHp;
    if (P.silkMax <= 0) P.silkMax = PD_INIT_SILK_MAX;
    if (P.nailDamage <= 0) P.nailDamage = PD_INIT_NAIL_DAMAGE;
    P.onGround = P.onWall = P.jumping = P.hardLanding = P.dying = false;
    P.wallDir = P.airJumps = P.jumpSteps = P.jumpQueue = P.dashQueue = 0;
    P.coyoteT = P.turnT = P.dashT = P.dashCd = P.slashT = P.landT = P.invulnT = P.recoilT = P.bindT = P.deathT = 0;
    P.wallStickT = P.wallClingCd = P.fallTime = 0;
    P.curAnim = -1; P.stateName = "Idle";
    play_anim("Idle", true);
    camx = P.x; camy = P.y + 1.5f;
}

static bool hit_box(float cx, float cy, float hw, float hh) {
    const float eps = 0.002f;
    int x0 = (int)floorf(cx - hw + eps), x1 = (int)floorf(cx + hw - eps);
    int y0 = (int)floorf(cy - hh + eps), y1 = (int)floorf(cy + hh - eps);
    for (int y = y0; y <= y1; y++)
        for (int x = x0; x <= x1; x++)
            if (room_solid(&R, x, y)) return true;
    for (int i = 0; i < R.nbarriers; i++) {
        Barrier *b = &R.barriers[i];
        if (b->broken) continue;
        if (cx + hw - eps > b->x0 && cx - hw + eps < b->x1 &&
            cy + hh - eps > b->y0 && cy - hh + eps < b->y1)
            return true;
    }
    return false;
}

/* ==================== Game Modes, Prologue, Act Cards, Dialogue ==================== */
typedef enum { GM_TITLE = 0, GM_SAVES, GM_CHAPTERS, GM_PROLOGUE, GM_VIDEO, GM_ACTCARD, GM_PLAY } GameMode;
static GameMode g_mode = GM_TITLE;
static int g_titleSel = 0, g_chapSel = 0;
static float g_seqT = 0.0f;
static int g_curAct = 1;
static char g_nextRoomAfterSeq[32] = "tut_01";
static bool g_playActAfterVideo = false;
static bool g_actSfx2Played = false;

// Dialogue box state (parses official Silksong <page> / <hpage> tags in ZH/EN/ES!)
#define MAX_DLG_PAGES 16
static struct {
    bool open;
    char speaker[48];
    char buf[4096];
    char *pages[MAX_DLG_PAGES];
    bool isHornet[MAX_DLG_PAGES];
    int npages, cur;
} D;

typedef struct {
    const char *room;
    float x, y;
    const char *nameZh, *nameEn, *nameEs;
    const char *sheet, *key;
    bool isShop;
    float patrolR;
    u8 shopCat; /* 0=none, 1=General, 2=Shakra(Maps), 3=Forge, 4=Pinmaster, 5=Druid/Bay */
    u8 spriteId; /* 0..15 matching npc_%d_* in npc_sprites.spr */
    u32 reqStory;    /* all bits must be set in g_storyFlags */
    u32 forbidStory; /* none of these bits may be set in g_storyFlags */
} NpcDef;

static const NpcDef NPCS[] = {
    { "bonetown",                 72.0f,  6.0f, "教堂侍女",        "Chapel Maid",        "Cuidadora",         "Bonebottom", "BB_CARETAKER_REPEAT",          false, 0.0f, 0, 10, 0,                   0 },
    { "bonetown",                277.1f,  6.0f, "佩布 (骨底商店)", "Pebb (Shop)",        "Pebb (Tienda)",     "Bonebottom", "BB_SHOPKEEP_MEET",             true,  0.0f, 1,  0, 0,                   0 },
    { "bonetown",                286.4f,  6.0f, "修补匠 (菲克瑟)", "Fixer Pilgrim",      "Reparador",         "Bonebottom", "BB_FIXER_GENERIC",             false, 3.0f, 0,  1, STORY_BONETOWN_WEAK, 0 },
    { "bonetown",                246.0f,  6.0f, "朝圣者",          "Pilgrim",            "Peregrino",         "Bonebottom", "BB_RESIDENT_PILGRIMSREST",     false, 4.5f, 0,  2, STORY_BONETOWN_WEAK, 0 },
    { "mosstown_02c",             45.7f,  4.45f,"苔藓德鲁伊",      "Moss Druid",         "Druida del Musgo",  "Bonebottom", "MOSSCREEP_MEET_ALT",           true,  0.0f, 5,  3, 0,                   0 },
    { "belltown",                 55.4f,  6.0f, "弗雷 (钟心商店)", "Frey (Belltown)",    "Frey (Tienda)",     "Belltown",   "SHOPKEEP_MEET_ALT",            true,  0.0f, 6,  4, 0,                   0 },
    { "belltown",                 76.7f,  6.0f, "帕沃 (钟心迎宾)", "Pavo (Greeter)",     "Pavo (Anfitrión)",  "Belltown",   "GREETER_MEET_ACT3",            false, 3.5f, 0,  5, 0,                   0 },
    { "room_forge",              114.2f, 31.0f, "熔炉之女",        "Forge Daughter",     "Hija de Forja",     "Forge",      "FORGE_DAUGHTER_MEET_1",        true,  0.0f, 3,  6, 0,                   0 },
    { "hang_13",                  74.2f, 35.0f, "圣堡管理员",      "Citadel Admin",      "Admin. Ciudadela",  "City",       "COG_STATUE_ALL_TALK_B",        false, 0.0f, 0,  7, 0,                   0 },
    { "library_08",               29.5f,  5.0f, "书库守密人",      "Vaultkeeper",        "Bibliotecario",     "City",       "LIBRARIAN_NO_RELICS_FULL",     false, 3.5f, 0,  8, 0,                   0 },
    { "bay_01",                  149.7f,  9.0f, "船虫",            "Boatbug",            "Bichobarco",        "Bay",        "BOATBUG_RETURN_DECLINE",       false, 0.0f, 0,  9, 0,                   0 },
    { "bone_01",                  68.4f,  6.0f, "谢尔玛",          "Sherma",             "Sherma",            "Wanderers",  "SHERMA_BONEGATE_MEET_3",       false, 3.0f, 0, 11, 0,                   0 },
    { "bone_04",                  56.8f, 12.0f, "沙克拉 (制图师)", "Shakra (Maps)",      "Shakra (Mapas)",    "Wanderers",  "MAPPER_MEET_BONE_1A",          true,  0.0f, 2, 12, 0,                   STORY_MET_SHAKRA },
    { "bonetown",                295.7f, 23.0f, "沙克拉 (制图师)", "Shakra (Maps)",      "Shakra (Mapas)",    "Wanderers",  "MAPPER_MEET_BONE_1A",          true,  0.0f, 2, 12, STORY_MET_SHAKRA,    0 },
    { "belltown_room_relic",      26.3f,  6.0f, "斯克朗奇 (遗物)", "Scrounge (Relics)",  "Scrounge (Rel.)",   "Belltown",   "RELIC_DEALER_MEET",            true,  2.5f, 7, 13, 0,                   0 },
    { "belltown_room_pinsmith",   25.8f,  6.0f, "普林尼 (针匠)",   "Plinney (Pinmaster)","Plinney (Agujas)",  "Belltown",   "PINSMITH_QUEST_REPEAT",        true,  0.0f, 4, 14, 0,                   0 },
    { "bay_shop",                 18.4f,  5.0f, "海湾商人",        "Bay Shopkeeper",     "Mercader Bahía",    "Bay",        "BAY_SHOP_MEET",                true,  0.0f, 1, 15, 0,                   0 },
    /* Extended Authentic PC NPCs (verified coordinates & dedicated sprites from Unity scene/tk2d bundles) */
    { "belltown_room_doctor",     25.9f,  7.0f, "雅纳碧医生",      "Doctor Yarnaby",     "Dra. Yarnaby",      "Belltown",   "DOCTOR_CURSE_FIX_OFFER",       false, 0.0f, 0, 16, 0,                   0 },
    { "bone_east_umbrella",       27.6f,  6.0f, "裁缝师",          "Seamstress",         "Costurera",         "Wilds",      "SEAMSTRESS_BROLLY_QUEST_OFFER",false, 0.0f, 0, 17, 0,                   0 },
    { "under_17",                 76.5f, 24.5f, "第十二建筑师",    "Twelfth Architect",  "Arquitecto XII",    "Under",      "ARCHITECT_SHOP_TALK_REPEAT",   true,  0.0f, 8, 18, 0,                   0 },
    { "peak_mask_maker",          19.7f,  5.0f, "面具制作师",      "Mask Maker",         "Forjador Máscaras", "Peak",       "MASK_MAKER_MEET",              false, 0.0f, 0, 19, 0,                   0 },
    { "room_huntress",            14.0f,  5.0f, "女猎手",          "Huntress",           "Cazadora",          "Wilds",      "HUNTRESS_QUEST_DECLINE",       false, 0.0f, 0, 20, 0,                   0 },
    { "room_pinstress",           25.1f,  6.0f, "针艺大师",        "Pinstress",          "Maestra Agujas",    "Quests",     "QUEST_PINSTRESS_BATTLE_PRE_DESC_WALL", false, 0.0f, 0, 21, 0,          0 },
    { "room_caravan_interior",    14.1f,  5.0f, "穆什卡 (旅团长)", "Mooshka (Caravan)",  "Mooshka",           "Caravan",    "TROUPE_LEADER_GREYMOOR_REPEAT",false, 0.0f, 0, 22, 0,                   0 },
    { "greymoor_08",              42.5f,  3.0f, "穆什卡 (跳蚤旅团)","Mooshka (Caravan)", "Mooshka",           "Caravan",    "TROUPE_LEADER_GREYMOOR_REPEAT",false, 2.5f, 0, 22, 0,                   0 },
    { "room_diving_bell",         23.8f,  6.0f, "巴洛 (潜钟技师)", "Ballow (Diving Bell)","Ballow",           "Forge",      "BALLOW_DIVING_BELL_PT2",       false, 0.0f, 0, 23, 0,                   0 },
    { "halfway_01",               25.1f, 19.0f, "努努 (猎人图鉴)", "Nuu (Journal)",      "Nuu",               "Caravan",    "TROUPE_MEMBER_SHORT_BREW_FULL",false, 1.5f, 0, 24, 0,                   0 },
    { "bone_east_14b",           246.0f, 19.0f, "蘑菇先生",        "Mr. Mushroom",       "Sr. Champiñón",     "Quests",     "QUEST_MRMUSHROOM_DESC_END",    false, 0.0f, 0, 25, 0,                   0 },
};
#define NUM_NPCS ((int)(sizeof(NPCS)/sizeof(NPCS[0])))

typedef struct {
    float x, vx, waitT, animT;
    int facing; /* 1=right, -1=left */
} NpcState;
static NpcState g_npcState[NUM_NPCS];
static int g_activeNpcIdx = -1;
static bool g_shakraStayInBone04 = false;

static void npcs_reset(void) {
    g_activeNpcIdx = -1;
    g_shakraStayInBone04 = false;
    for (int ni = 0; ni < NUM_NPCS; ni++) {
        g_npcState[ni].x = NPCS[ni].x;
        g_npcState[ni].vx = 0.0f;
        g_npcState[ni].waitT = 1.0f + (float)(ni % 3) * 0.6f;
        g_npcState[ni].animT = (float)ni * 0.35f;
        g_npcState[ni].facing = (ni & 1) ? -1 : 1;
    }
}

static bool npc_is_visible(int i) {
    if (i < 0 || i >= NUM_NPCS) return false;
    if (strcmp(NPCS[i].room, R.id) != 0) return false;
    /* Keep Shakra visible in bone_04 for the entire stay after first meeting her — never vanish mid-room! */
    if (!strcmp(NPCS[i].room, "bone_04") && NPCS[i].spriteId == 12 && g_shakraStayInBone04) return true;
    if ((g_storyFlags & NPCS[i].reqStory) != NPCS[i].reqStory) return false;
    if (NPCS[i].forbidStory && (g_storyFlags & NPCS[i].forbidStory) != 0) return false;
    return true;
}

/* ==================== Authentic Silksong Quests / Wishes & Wish Walls ==================== */
typedef struct {
    const char *room;
    float x, y;
    const char *nameZh, *nameEn, *nameEs;
} WishBoardDef;

static const WishBoardDef WISH_BOARDS[] = {
    { "bonetown",     262.0f, 6.0f, "骸底镇祈愿墙",   "Bone Bottom Wish Wall", "Muro de Deseos (Hueso)" },
    { "belltown",      49.0f, 6.0f, "钟心镇祈愿墙",   "Bellhart Wish Wall",    "Muro de Deseos (Campana)" },
    { "song_enclave",  71.8f, 6.0f, "圣歌盟地祈愿墙", "Songclave Wish Wall",   "Muro de Deseos (Canto)" },
};
#define NUM_WISH_BOARDS ((int)(sizeof(WISH_BOARDS)/sizeof(WISH_BOARDS[0])))

typedef struct {
    int board; /* -1=Main Story, 0=bonetown, 1=belltown, 2=song_enclave */
    const char *trSheet, *trTitleKey, *trDescKey;
    const char *fbTitleZh, *fbTitleEn;
    const char *fbDescZh, *fbDescEn;
    const char *rewZh, *rewEn;
    int goal;
    int kind; /* 0=StoryCitadel, 1=StoryEnding, 2=MossBerry, 3=DonateShards, 4=Kills, 5=Fleas, 6=DonateRosaries, 7=VisitShellwood, 8=CourierBonebottom, 9=PaleOil */
} QuestDef;

static const QuestDef QUESTS[] = {
    { -1, "Quests", "MQ_CITADEL_SEEKER_NAME", "MQ_CITADEL_SEEKER_DESC",
      "至伟圣堡", "The Great Citadel", "攀越纺络各地，抵达王国之巅的圣堡。", "Ascend Pharloom to reach the Citadel.",
      "主线 · +100 念珠", "Main · +100 Rosaries", 1, 0 },
    { -1, "Quests", "MQ_CITADEL_INVESTIGATE_NAME", "MQ_CITADEL_ASCENT_DESC_SILK",
      "寂静圣堡", "Silent Citadel", "直面导致纺络陷入丝咒的元凶。", "Confront the source of Pharloom's haunting.",
      "主线 · +300 念珠", "Main · +300 Rosaries", 1, 1 },
    {  0, "Bonebottom", NULL, "MOSSCREEP_WISHWALL",
      "采摘苔莓", "Berry Picking", "为苔藓德鲁伊采集 3 颗珍贵的苔莓。", "Gather 3 Mossberries for the Moss Druid.",
      "德鲁伊之眼 +80 念珠", "Druid's Eye +80 Ros.", 3, 2 },
    {  0, "Bonebottom", NULL, "BB_FIXER_Q1_UNACCEPTED",
      "骸底镇修缮", "Bone Bottom Repairs", "向骸底镇祈愿墙捐献 60 枚甲壳碎片协助重建。", "Donate 60 Shell Shards to rebuild Bone Bottom.",
      "+60 念珠 · 营地修复", "+60 Ros. · Camp Fixed", 60, 3 },
    {  0, "Quests", NULL, "QUEST_PILGRIM_RAGS_DESC_WALL",
      "朝圣者的衣钵", "Garb of the Pilgrims", "击败 8 名受丝咒侵蚀的敌人以解脱朝圣者。", "Defeat 8 haunted foes across Pharloom.",
      "+90 念珠 · 纺丝碎片", "+90 Ros. · Spool Frag", 8, 4 },
    {  0, "Quests", "QUEST_ROCK_ROLLERS_TITLE", "QUEST_ROCK_ROLLERS_DESC_WALL",
      "爆燃燧甲虫", "Volatile Flintbeetles", "在髓骨洞窟等地狩猎并累计击败 15 名敌人。", "Hunt enemies across The Marrow (15 kills).",
      "+120 念珠 · 工艺金属", "+120 Ros. · Craftmetal", 15, 4 },
    {  0, "Quests", NULL, NULL,
      "迷途的跳蚤", "The Lost Fleas", "在纺络各地寻找并解救 3 只迷失的跳蚤。", "Find and rescue 3 Lost Fleas across Pharloom.",
      "+120 念珠 · 跳蚤酿剂", "+120 Ros. · Flea Brew", 3, 5 },
    {  1, "Quests", "QUEST_BELL_HOUSE_CONT_TITLE", NULL,
      "钟心荣光", "Bellhart's Glory", "捐献 100 念珠修复钟心镇，获赠大黄蜂的专属钟居！", "Donate 100 Rosaries to earn Hornet's Bellhome!",
      "解锁大黄蜂钟居", "Unlock Bellhome", 100, 6 },
    {  1, "Quests", NULL, "QUEST_SAVE_COURIER_SHORT_DESC",
      "失踪的信使", "My Missing Courier", "前往甲木林 (Shellwood) 搜寻失踪信使蒂普的踪迹。", "Search Shellwood for the missing courier Tipp.",
      "+100 念珠 · 解锁配送", "+100 Ros. · Couriers", 1, 7 },
    {  1, "Quests", "QUEST_COURIER_BONEBOTTOM_NAME", NULL,
      "骸底镇补给", "Bone Bottom Supplies", "易碎配送！携带物资从钟心镇送至骸底镇祈愿墙（限受击<3次）。", "Fragile! Deliver parcel to Bone Bottom (<3 hits).",
      "+180 念珠", "+180 Rosaries", 1, 8 },
    {  1, "Belltown", NULL, "PINSMITH_QUEST_REPEAT",
      "针匠的秘油", "Pinmaster's Oil", "寻得苍白之油 (Pale Oil) 并带给针匠普林尼锻造。", "Bring Pale Oil to Plinney in Bellhart.",
      "免费苍白锻造 +6伤", "Free Pale Forge +6 DMG", 1, 9 },
    {  2, "Quests", NULL, "Q_SOUL_SNARE_PRE_DESC_WALL",
      "圣歌盟地重建", "Songclave Restoration", "向圣歌盟地祈愿墙捐献 100 枚甲壳碎片支援圣堡营地。", "Donate 100 Shell Shards to fortify Songclave.",
      "+250 念珠 · 面具碎片", "+250 Ros. · Mask Shard", 100, 3 },
};
#define NUM_QUESTS ((int)(sizeof(QUESTS)/sizeof(QUESTS[0])))

static const char *quest_title(int qi) {
    if (qi < 0 || qi >= NUM_QUESTS) return "";
    const QuestDef *q = &QUESTS[qi];
    if (q->trTitleKey) {
        const char *v = ss_tr(q->trSheet, q->trTitleKey);
        if (v && v[0] && strcmp(v, q->trTitleKey) != 0) return v;
    }
    return (g_lang == LANG_ZH) ? q->fbTitleZh : q->fbTitleEn;
}

static const char *quest_desc(int qi) {
    if (qi < 0 || qi >= NUM_QUESTS) return "";
    const QuestDef *q = &QUESTS[qi];
    if (q->trDescKey) {
        const char *v = ss_tr(q->trSheet, q->trDescKey);
        if (v && v[0] && strcmp(v, q->trDescKey) != 0) return v;
    }
    return (g_lang == LANG_ZH) ? q->fbDescZh : q->fbDescEn;
}

static bool visited_prefix(const char *pref) {
    size_t n = strlen(pref);
    for (int i = 0; i < g_roomsVisited; i++) {
        if (!strncmp(g_visitedRooms[i], pref, n)) return true;
    }
    return false;
}

static int quest_progress(int qi) {
    if (qi < 0 || qi >= NUM_QUESTS) return 0;
    const QuestDef *q = &QUESTS[qi];
    switch (q->kind) {
        case 0: return (g_storyFlags & STORY_CITADEL_ARRIVE) ? 1 : 0;
        case 1: return (g_storyFlags & STORY_ENDING_A) ? 1 : 0;
        case 2: return g_mossBerries;
        case 3: return P.shards;
        case 4: return g_totalKills;
        case 5: return g_fleasRescued;
        case 6: return P.rosaries;
        case 7: return visited_prefix("shellwood_") ? 1 : 0;
        case 8: return (g_courierHp > 0 && !strcmp(R.id, "bonetown")) ? 1 : 0;
        case 9: return g_paleOil;
        default: return 0;
    }
}

static void trigger_quest_banner(int kind, const char *title, const char *sub) {
    g_questBannerKind = kind;
    g_questBannerT = 3.8f;
    snprintf(g_questBannerTitle, sizeof g_questBannerTitle, "%s", title ? title : "");
    snprintf(g_questBannerSub, sizeof g_questBannerSub, "%s", sub ? sub : "");
    ss_audio_sfx((kind == 2 || kind == 4) ? "sfx_wish_done" : "sfx_wish_new");
    burst_parts(P.x, P.y + 1.2f, 18, 5.5f, 0.55f, 2.8f, -2.5f, 255, 232, 165);
}

static void quest_accept(int qi) {
    if (qi < 0 || qi >= NUM_QUESTS) return;
    if ((g_questsAccepted & (1u << qi)) || (g_questsCompleted & (1u << qi))) return;
    g_questsAccepted |= (1u << qi);
    if (QUESTS[qi].kind == 8) g_courierHp = 3;
    if (QUESTS[qi].board < 0) {
        trigger_quest_banner(0, quest_title(qi), quest_desc(qi));
    } else {
        const char *sub = (g_lang == LANG_ZH) ? "已承接祈愿 · 查看背包[祈愿]页" : "Wish Promised · Check Wishes tab";
        trigger_quest_banner(1, quest_title(qi), sub);
    }
}

static void upgrade_silk_spool(int delta);

static bool quest_can_turn_in(int qi) {
    if (qi < 0 || qi >= NUM_QUESTS) return false;
    if (!(g_questsAccepted & (1u << qi)) || (g_questsCompleted & (1u << qi))) return false;
    return quest_progress(qi) >= QUESTS[qi].goal;
}

static bool quest_complete(int qi) {
    if (qi < 0 || qi >= NUM_QUESTS) return false;
    if (g_questsCompleted & (1u << qi)) return false;
    const QuestDef *q = &QUESTS[qi];
    if (q->kind == 3 && P.shards < q->goal) return false;
    if (q->kind == 6 && P.rosaries < q->goal) return false;
    if (quest_progress(qi) < q->goal) return false;
    if (q->kind == 3) P.shards -= q->goal;
    if (q->kind == 6) P.rosaries -= q->goal;
    if (q->kind == 9 && g_paleOil > 0) g_paleOil--;
    if (q->kind == 8) g_courierHp = 0;

    g_questsAccepted |= (1u << qi);
    g_questsCompleted |= (1u << qi);
    g_currencyT = 3.5f;

    /* Grant authentic rewards */
    switch (qi) {
        case 0: P.rosaries += 100; g_questsAccepted |= (1u << 1); break;
        case 1: P.rosaries += 300; break;
        case 2: g_specialCharms |= (1u << 0); P.rosaries += 80; break; /* Druid's Eye */
        case 3: P.rosaries += 60; break;
        case 4: P.rosaries += 90; P.spoolFragments++; if (P.spoolFragments >= 2) { P.spoolFragments -= 2; upgrade_silk_spool(1); } break;
        case 5: P.rosaries += 120; g_craftmetal++; break;
        case 6: P.rosaries += 120; P.toolAmmo = 10; break;
        case 7: g_bellhomeMask |= (1u << 0) | (1u << 1); break; /* Unlock Hornet's Bellhome + Desk */
        case 8: P.rosaries += 100; break;
        case 9: P.rosaries += 180; break;
        case 10: P.nailDamage += 6; g_needleTier++; P.rosaries += 150; break;
        case 11: P.rosaries += 250; P.maskShards++; if (P.maskShards >= 4) { P.maskShards -= 4; if (P.maxHp < 10) { P.bonusMaxHp++; P.maxHp++; } P.hp = P.maxHp; } break;
    }
    trigger_quest_banner(2, quest_title(qi), (g_lang == LANG_ZH) ? q->rewZh : q->rewEn);
    return true;
}

/* Multi-Network Fast Travel Stations: Ventrica Tubes & Bay Submersible (Fast Travel.txt) */
typedef struct { const char *room; float x, y; const char *trKey, *fbZh, *fbEn; } TravelNode;
static const TravelNode TUBES[] = {
    { "tube_hub",          49.5f, 38.0f, "TUBE_NAME_HUB",        "终界站",   "Terminus" },
    { "song_enclave_tube", 19.7f,  5.0f, "TUBE_NAME_ENCLAVE",    "始源钟殿", "First Shrine" },
    { "arborium_tube",     19.7f,  5.0f, "TUBE_NAME_ARBORIUM",   "忆廊",     "Memorium" },
    { "song_01",           48.0f, 35.0f, "TUBE_NAME_SONG",       "圣咏殿",   "Choral Chambers" },
    { "under_01",          24.5f,  8.0f, "TUBE_NAME_UNDER",      "圣堡工厂", "Underworks" },
    { "library_01",        24.5f,  2.0f, "TUBE_NAME_CITYBELLWAY","圣堡钟道", "Grand Bellway" },
    { "hang_01",           24.5f, 11.0f, "TUBE_NAME_HANG",       "高庭",     "High Halls" },
};
#define NUM_TUBES ((int)(sizeof(TUBES)/sizeof(TUBES[0])))

static const TravelNode SUBS[] = {
    { "bay_01",            142.0f,  9.0f, "BAY_LOCATION_TOWN",     "纺络湾",     "Pharloom Bay" },
    { "bay_cave_sub",       73.8f, 17.0f, "BAY_LOCATION_DEEPCAVE", "溺亡海渊",   "Drowned Abyss" },
    { "bay_submersible",    26.0f,  7.0f, "BAY_LOCATION_RAFT",     "潜艇舱",     "Submersible" },
    { "bay_fort_sub",       24.0f,  6.0f, "BAY_LOCATION_FORT",     "劫掠者堡垒", "Raider Fort" },
    { "bay_island",        354.0f,  9.0f, "BAY_LOCATION_PILLARS",  "大石柱群",   "Great Pillars" },
    { "bay_mansion",       347.5f,  7.0f, "BAY_LOCATION_MANSION",  "盐沫庄园",   "Saltwater Mansion" },
};
#define NUM_SUBS ((int)(sizeof(SUBS)/sizeof(SUBS[0])))

/* 16 Tracked Silksong Achievements (Achievements.txt) */
typedef struct { const char *trKey, *fbZh, *fbEn, *descZh, *descEn; } AchDef;
static const AchDef ACHS[16] = {
    { "FIRST_WISH_DESC",        "初次许愿",   "First Wish",      "完成你的首个祈愿",          "Complete your first Wish" },
    { "FIRST_MASK_NAME",        "面甲护体",   "Masked",          "首次提升生命上限",          "Increase Max Health" },
    { "ALL_MAPS_NAME",          "制图师",     "Cartographer",    "拥有 3 张以上区域地图",     "Own 3+ area maps" },
    { "MATERIUM_FULL_NAME",     "物性全知",   "Materium Scholar","鉴定古遗物或收集工艺金属",  "Appraise a Relic" },
    { "DEFEATED_LACE_2_NAME",   "初战告捷",   "First Victory",   "击败首位头目 (苔藓之母)",   "Defeat your first Boss" },
    { "JOURNAL_HALF_DESC",      "努努的赞赏", "Hunter's Mark",   "累计击败 20 名纺络敌人",    "Defeat 20 Pharloom foes" },
    { "SPEEDRUN_1_NAME",        "疾丝跑者",   "Sprintmaster",    "赢得纺络竞速赛冠军",        "Win the Sprintmaster race" },
    { "ENDING_C_NAME",          "缚丝囚神",   "Citadel Reached", "抵达至伟圣堡",              "Reach The Citadel" },
    { NULL,                     "钟心新居",   "Bellhome Owner",  "获得并踏入大黄蜂钟居",      "Unlock Hornet's Bellhome" },
    { NULL,                     "寒锋初成",   "Needle Forged",   "在普林尼处首次打磨织针",    "Sharpen Needle at Plinney" },
    { NULL,                     "跳蚤之友",   "Flea Friend",     "解救 3 只以上迷途跳蚤",     "Rescue 3+ Lost Fleas" },
    { NULL,                     "深渊下潜",   "Into The Abyss",  "搭乘深坞潜钟下潜深渊",      "Descend via Diving Bell" },
    { NULL,                     "旅者之友",   "Pilgrim's Ally",  "累计达成 5 项祈愿",         "Complete 5 Wishes" },
    { NULL,                     "时代见证者", "Herald's Witness","遇见神秘的蘑菇先生",        "Encounter Mr. Mushroom" },
    { NULL,                     "圣脉旅人",   "Tube Traveler",   "使用圣脉枢管或潜艇传送",    "Use Ventrica or Bay Sub" },
    { NULL,                     "钢铁意志",   "Steel Soul",      "在钢铁之魂模式下存活探险",  "Play in Steel Soul Mode" },
};

static const char *ach_title(int id) {
    if (id < 0 || id >= 16) return "";
    if (ACHS[id].trKey) {
        const char *v = ss_tr("Achievements", ACHS[id].trKey);
        if (v && v[0] && strcmp(v, ACHS[id].trKey) != 0) return v;
    }
    return (g_lang == LANG_ZH) ? ACHS[id].fbZh : ACHS[id].fbEn;
}

static void ach_unlock(int id) {
    if (id < 0 || id >= 16) return;
    if (g_achMask & (1u << id)) return;
    g_achMask |= (1u << id);
    trigger_quest_banner(4, ach_title(id), (g_lang == LANG_ZH) ? ACHS[id].descZh : ACHS[id].descEn);
}

static void enemy_norm_key(const char *raw, char *out, size_t outSz);

static void jrn_record_kill(const char *rawName) {
    if (!rawName || !*rawName) return;
    char key[36];
    enemy_norm_key(rawName, key, sizeof key);
    if (!key[0]) return;
    for (int i = 0; i < g_nJrnLog; i++) {
        if (!strcmp(g_jrnLog[i].name, key)) { g_jrnLog[i].kills++; return; }
    }
    if (g_nJrnLog < MAX_JRN_LOG) {
        snprintf(g_jrnLog[g_nJrnLog].name, sizeof g_jrnLog[g_nJrnLog].name, "%s", key);
        g_jrnLog[g_nJrnLog].kills = 1;
        g_nJrnLog++;
    }
}

static void quests_check_auto(void) {
    /* Auto-complete Main Story quests when their flags trigger */
    if ((g_storyFlags & STORY_CITADEL_ARRIVE) && !(g_questsCompleted & (1u << 0))) quest_complete(0);
    if ((g_storyFlags & STORY_ENDING_A) && !(g_questsCompleted & (1u << 1))) quest_complete(1);
    /* Wait until any active Wish banner finishes before popping an Achievement toast! */
    if (g_questBannerT > 0.0f) return;
    /* Achievement checks */
    if (g_questsCompleted != 0) ach_unlock(0);
    int qcnt = 0; for (int i = 0; i < NUM_QUESTS; i++) if (g_questsCompleted & (1u << i)) qcnt++;
    if (qcnt >= 5) ach_unlock(12);
    if (P.bonusMaxHp > 0) ach_unlock(1);
    int mcnt = 0; for (int i = 0; i < 16; i++) if (g_mapsOwnedMask & (1u << i)) mcnt++;
    if (mcnt >= 3) ach_unlock(2);
    if (g_relicsSold > 0) ach_unlock(3);
    if (g_bossDefeated) ach_unlock(4);
    if (g_totalKills >= 20) ach_unlock(5);
    if (g_storyFlags & STORY_CITADEL_ARRIVE) ach_unlock(7);
    if (g_bellhomeMask & 1u) ach_unlock(8);
    if (g_needleTier > 0) ach_unlock(9);
    if (g_fleasRescued >= 3) ach_unlock(10);
    if (g_steelSoul) ach_unlock(15);
}

static void quests_on_enter_room(const char *id) {
    if (!strcmp(id, "belltown_room_spare")) g_bellhomeMask |= (1u << 0) | (1u << 1);
    /* Quest 0 (The Great Citadel) is revealed by Chapel Maid's wakeup dialogue in bonetown;
       silently ensure it's tracked if loading an old save in a later zone. */
    if (strncmp(id, "tut_", 4) != 0 && strcmp(id, "bonetown") != 0 &&
        !(g_questsAccepted & (1u << 0)) && !(g_questsCompleted & (1u << 0))) {
        g_questsAccepted |= (1u << 0);
    }
    for (int i = 0; i < NUM_TUBES; i++) {
        if (!strcmp(id, TUBES[i].room)) { g_tubeMask |= (1u << i) | 1u; break; }
    }
    for (int i = 0; i < NUM_SUBS; i++) {
        if (!strcmp(id, SUBS[i].room)) { g_subMask |= (1u << i) | 1u; break; }
    }
    if (strcmp(id, "sprintmaster_cave") != 0) g_raceActive = false;
    quests_check_auto();
}

static bool wishwall_shows_quest(int board, int qi) {
    if (qi < 0 || qi >= NUM_QUESTS) return false;
    if (QUESTS[qi].board == board) return true;
    /* Allow turning in Bone Bottom Supplies directly at Bone Bottom Wish Wall! */
    if (board == 0 && qi == 9 && (g_questsAccepted & (1u << 9)) && !(g_questsCompleted & (1u << 9))) return true;
    return false;
}

static int wishwall_first_idx(int board) {
    for (int i = 0; i < NUM_QUESTS; i++) if (wishwall_shows_quest(board, i)) return i;
    return 0;
}

static int wishwall_step_idx(int board, int cur, int dir) {
    for (int s = 1; s <= NUM_QUESTS; s++) {
        int cand = (cur + dir * s + NUM_QUESTS) % NUM_QUESTS;
        if (wishwall_shows_quest(board, cand)) return cand;
    }
    return cur;
}

typedef struct {
    const char *nameZh, *nameEn, *nameEs;
    const char *descZh, *descEn, *descEs;
    const char *icon;
    int cost;
    int kind; /* 0=Spool, 1=Mask, 2=Needle, 3=Tool0, 4=Tool1, 5=Tool5, 6=AreaMap, 7=Magnetite, 8=MagmaBell, 9=Craftmetal, 10=Gramophone, 11=Spa, 12=Lacquer, 13=SellRelic, 14=TradeBerry */
    int maxStock, bought;
} ShopItem;

static ShopItem SHOP_ITEMS[] = {
    { "纺丝碎片",   "Spool Shard",     "Frag. Carrete",   "丝线储备上限+1",        "Max Silk +1",           "Seda máx. +1",      "inv_spell_core", 60,  0, 9, 0 },
    { "面具碎片",   "Mask Shard",      "Frag. Máscara",   "生命上限+1",            "Max Health +1",         "Salud máx. +1",     "inv_mask",       80,  1, 5, 0 },
    { "织针打磨",   "Sharpen Needle",  "Afilar Aguja",    "普林尼锻造·伤害+4",     "Pinmaster Forge +4",    "Forja +4 daño",     "inv_needle",    100,  2, 4, 0 },
    { "疾行之靴",   "Swift Boots",     "Botas Veloz",     "移速+18%·装备",         "Speed +18%",            "Velocidad +18%",    "tool_dash",      40,  3, 1, 0 },
    { "漂浮披风",   "Drifter Cloak",   "Capa Flotante",   "滞空滑翔·装备",         "Air Glide",             "Planeo aéreo",      "tool_cloak",     50,  4, 1, 0 },
    { "罗盘针",     "Compass Pin",     "Brújula",         "地图实时定位",          "Map Position Pin",      "Posición en mapa",  "tool_compass",   30,  5, 1, 0 },
    { "区域地图",   "Area Map",        "Mapa de Zona",    "当前区域地图",          "Current Region Map",    "Mapa actual",       "tab_map",        40,  6, 1, 0 },
    { "磁铁胸针",   "Magnetite Brooch","Broche Imán",     "大幅扩大念珠吸取范围",  "Wide Rosary Magnet",    "Imán de rosarios",  "inv_rosary",     65,  7, 1, 0 },
    { "熔岩护铃",   "Magma Bell",      "Campana Magma",   "熔岩/陷阱伤害免疫一次", "Shields Lava/Hazards",  "Protege de lava",   "tool_ring",      90,  8, 1, 0 },
    { "工艺金属",   "Craftmetal",      "Metal Artesanal", "稀有锻造金属 +25碎片",  "Rare Metal +25 Shards", "Metal raro +25",    "inv_shard",      75,  9, 3, 0 },
    { "钟居留声机", "Gramophone",      "Gramófono",       "安装至大黄蜂钟居播放音乐","Play OST in Bellhome", "Música en hogar",   "inv_spell_core", 80, 10, 1, 0 },
    { "钟居温泉桶", "Bellhome Spa",    "Spa de Campana",  "钟居内持续回复灵丝",    "Restores Silk at Home", "Restaura Seda",     "tool_brew",     110, 11, 1, 0 },
    { "钟居红金漆", "Bellhome Lacquer","Laca Carmesí",    "红金织丝装潢大黄蜂钟居","Decorate Bellhome",     "Decorar hogar",     "inv_backboard",  70, 12, 1, 0 },
    { "鉴定出售遗物","Appraise Relic", "Tasar Reliquia",  "交付1件遗物换120念珠",  "Sell 1 Relic → +120",   "Vender → +120",     "inv_rosary",      0, 13,99, 0 },
    { "交付苔莓",   "Trade Mossberry", "Dar Baya Musgo",  "1苔莓换45念珠(满3赠护符)","1 Berry→+45 (3=Charm)","1 Baya→+45",        "tool_brew",       0, 14,99, 0 },
};
#define NUM_SHOP_ITEMS ((int)(sizeof(SHOP_ITEMS)/sizeof(SHOP_ITEMS[0])))

static void shop_reset(void) {
    for (int i = 0; i < NUM_SHOP_ITEMS; i++) SHOP_ITEMS[i].bought = 0;
}

static bool tool_is_owned(int idx) {
    if (idx == 0) return SHOP_ITEMS[3].bought > 0 || P.hasDash;
    if (idx == 1) return SHOP_ITEMS[4].bought > 0 || P.hasBrolly;
    if (idx == 2) return P.hasSilkSkill[0] || g_mossBerries >= 1;
    if (idx == 3) return P.bonusMaxHp >= 1;
    if (idx == 4) return g_fleasRescued >= 1;
    if (idx == 5) return SHOP_ITEMS[5].bought > 0 || P.hasQuill;
    return false;
}

static bool g_shopOpen = false;
static int  g_shopSel = 0;
static char g_shopTitle[48] = "商人商店";
static char g_shopMsg[160] = "";
static float g_shopMsgT = 0.0f;
static bool g_dlgHasShop = false;

static void upgrade_silk_spool(int delta) {
    if (delta <= 0) return;
    P.spoolUpgrades += delta;
    P.silkMax += delta;
    if (P.silkMax > 18) P.silkMax = 18;
    P.silk = P.silkMax;
    ss_audio_sfx("bind");
    burst_parts(P.x, P.y + 1.2f, 16, 5.5f, 0.45f, 2.8f, -2.0f, 255, 252, 240);
    snprintf(g_shopMsg, sizeof g_shopMsg, "纺丝升级！丝线储备上限 → %d", P.silkMax);
    g_shopMsgT = 2.6f;
}

static float g_bossTitleT = 0.0f;
static char  g_bossTitleName[64] = "";
static float g_bossIntroT = 0.0f;
static float g_bossFocusX = 0.0f, g_bossFocusY = 0.0f;

static void spawn_boss_rock(float x, float ceilY, float floorY, float delay) {
    for (int i = 0; i < MAX_BOSS_ROCKS; i++) {
        if (!g_bossRocks[i].active) {
            g_bossRocks[i].active = true;
            g_bossRocks[i].x = x;
            g_bossRocks[i].y = ceilY;
            g_bossRocks[i].vy = 0.0f;
            g_bossRocks[i].floorY = floorY;
            g_bossRocks[i].anticT = delay;
            return;
        }
    }
}

static void spawn_boss_crawler(float x, float ceilY, float minX, float maxX) {
    if (g_nEnemies >= MAX_ENEMIES) return;
    int aliveCrawlers = 0;
    for (int i = 0; i < g_nEnemies; i++) {
        if (g_enemies[i].life == ES_ALIVE && g_enemies[i].kind == EK_CRAWLER) aliveCrawlers++;
    }
    if (aliveCrawlers >= 2) return;
    Enemy *c = &g_enemies[g_nEnemies++];
    memset(c, 0, sizeof *c);
    c->life = ES_ALIVE; c->kind = EK_CRAWLER;
    c->x = x; c->y = ceilY; c->homeX = x; c->homeY = ceilY;
    c->minX = minX; c->maxX = maxX;
    c->hp = c->maxHp = 15; c->geoDrop = 0; c->shardDrop = 1;
    c->facing = (P.x >= x) ? 1 : -1;
    snprintf(c->name, sizeof c->name, "Mossbone_Crawler_Summon");
}

static const char *boss_display_name(const char *raw, const char *roomId) {
    static const struct { const char *pref; const char *sheet; const char *key; } MAP[] = {
        { "Mossbone_Mother",            "Journal", "NAME_MOSSBONE_MOTHER" },
        { "moss_mother",                "Journal", "NAME_MOSSBONE_MOTHER" },
        { "Lost_Lace",                  "Journal", "NAME_LOST_LACE" },
        { "Lace_Boss",                  "Journal", "NAME_LACE" },
        { "Spinner_Boss",               "Journal", "NAME_SPINNER_BOSS" },
        { "Splinter_Queen",             "Journal", "NAME_SPLINTER_QUEEN" },
        { "Last_Judge",                 "Journal", "NAME_LAST_JUDGE" },
        { "Silk_Boss",                  "Journal", "NAME_SILK_BOSS" },
        { "Skull_King",                 "Journal", "NAME_SKULL_KING" },
        { "Pierce_Dmg_Receiver",        "Journal", "NAME_SKULL_KING" },
        { "Tormented_Trobbio",          "Journal", "NAME_TORMENTED_TROBBIO" },
        { "Trobbio",                    "Journal", "NAME_TROBBIO" },
        { "Phantom",                    "Journal", "NAME_PHANTOM" },
        { "Seth",                       "Journal", "NAME_SETH" },
        { "Crawfather",                 "Journal", "NAME_CRAWFATHER" },
        { "First_Weaver",               "Journal", "NAME_FIRST_WEAVER" },
        { "Flower_Queen",               "Journal", "NAME_FLOWER_QUEEN" },
        { "Hunter_Queen",               "Journal", "NAME_HUNTER_QUEEN" },
        { "Swamp_Shaman",               "Journal", "NAME_SWAMP_SHAMAN" },
        { "Roachkeeper_Chef",           "Journal", "NAME_ROACHKEEPER_CHEF" },
        { "Pinstress_Boss",             "Journal", "NAME_PINSTRESS_BOSS" },
        { "Slab_Fly_Broodmother",       "Journal", "NAME_SLAB_FLY_BROODMOTHER" },
        { "Giant_Centipede",            "Journal", "NAME_GIANT_CENTIPEDE" },
        { "Coral_King",                 "Titles",  "CORAL_KING_MAIN" },
        { "Coral_Warrior_Grey",         "Journal", "NAME_CORAL_WARRIOR_GREY" },
        { "Coral_Brawler",              "Journal", "NAME_CORAL_BRAWLER" },
        { "Coral_Conch_Driller",        "Titles",  "DRILLER_SOLO_MAIN" },
        { "Driller_",                   "Titles",  "DRILLERS_MAIN" },
        { "Garmond_Black_Threaded",     "Journal", "NAME_GARMOND" },
        { "Garmond_Fighter",            "Journal", "NAME_GARMOND_ZAZA" },
        { "Dock_Guard_Thrower",         "Journal", "NAME_DOCK_GUARD_THROWER" },
        { "Dock_Guard_Slasher",         "Titles",  "DOCK_GUARD_SOLO_MAIN" },
        { "Song_Knight",                "Journal", "NAME_SONG_KNIGHT" },
        { "Song_Heavy_Sentry",          "Journal", "NAME_SONG_HEAVY_SENTRY" },
        { "Song_Reed_Grand",            "Journal", "NAME_SONG_REED_GRAND" },
        { "Song_Automaton_Ball",        "Journal", "NAME_SONG_AUTOMATON_BALL" },
        { "Bay_Pirate_Hulk_Kelp",       "Journal", "NAME_PIRATE_BOSS_KELP" },
        { "Bay_Pirate_Hulk",            "Journal", "NAME_PIRATE_HUGE" },
        { "Bay_Pirate_Boss",            "Journal", "NAME_PIRATE_BOSS" },
        { "Bay_Gull_Huge",              "Titles",  "BAY_GULL_BOSS_MAIN" },
        { "Blue_Angel",                 "Titles",  "BAY_BLUE_ANGEL_MAIN" },
        { "Blue_Assistant",             "Titles",  "BLUE_ASSISTANT_MAIN" },
        { "Abyss_Mass",                 "Titles",  "ABYSS_MASS_MAIN" },
        { "Black_Thread_Core",          "Journal", "NAME_BLACK_THREAD_CORE" },
        { "Cloverstag_White",           "Journal", "NAME_CLOVERSTAG_WHITE" },
        { "Bone_Flyer_Giant",           "Journal", "NAME_BONE_FLYER_GIANT" },
        { "Bone_Hopper_Giant",          "Journal", "NAME_BONE_HOPPER_GIANT" },
        { "Bone_Hunter_Trapper",        "Journal", "NAME_BONE_HUNTER_TRAPPER" },
        { "Bone_Hunter_Fly_Chief",      "Journal", "NAME_BONE_HUNTER_CHIEF" },
        { "Bone_Hunter_Throw",          "Journal", "NAME_BONE_HUNTER_THROW" },
        { "Bone_Hunter_Child",          "Journal", "NAME_BONE_HUNTER_CHILD" },
        { "Giant_Flea",                 "Journal", "NAME_GIANT_FLEA" },
        { "Gloom_Beast",                "Journal", "NAME_GLOOM_BEAST" },
        { "Rhino",                      "Journal", "NAME_RHINO" },
        { "Roof_Crab",                  "Journal", "NAME_ROOF_CRAB" },
        { "Rosary_Pilgrim",             "Journal", "NAME_ROSARY_PILGRIM" },
        { "Zap_Core_Enemy",             "Journal", "NAME_ZAP_CORE_ENEMY" },
        { "Swamp_Muckman",              "Journal", "NAME_SWAMP_MUCKMAN" },
        { "White_Palace_Fly",           "Journal", "NAME_WHITE_PALACE_FLY" },
        { "Centipede_Trap",             "Journal", "NAME_SAND_CENTIPEDE" },
        { "Bell_Beast",                 "Titles",  "BELLBEAST_MAIN" },
    };
    if (!raw || !*raw) return (g_lang == LANG_ZH) ? "未知强敌" : "Unknown Foe";
    if (!strncmp(raw, "Dancer_", 7)) {
        const char *k = (roomId && !strncmp(roomId, "clover_", 7)) ? "CLOVER_DANCERS_MAIN" : "COGWORK_DANCERS_MAIN";
        const char *v = ss_tr("Titles", k);
        if (v && strcmp(v, k) != 0 && v[0]) return v;
    }
    for (int i = 0; i < (int)(sizeof(MAP) / sizeof(MAP[0])); i++) {
        if (!strncmp(raw, MAP[i].pref, strlen(MAP[i].pref))) {
            const char *v = ss_tr(MAP[i].sheet, MAP[i].key);
            if (v && strcmp(v, MAP[i].key) != 0 && v[0]) return v;
        }
    }
    // Dynamic fallback: try Journal NAME_<UPPER_PREFIX>
    char key[80] = "NAME_";
    int ki = 5;
    for (const char *p = raw; *p && ki < 76; p++) {
        if (*p == '(') break;
        char c = *p;
        if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
        else if (c == ' ' || c == '-') c = '_';
        key[ki++] = c;
    }
    while (ki > 5 && key[ki - 1] == '_') ki--;
    key[ki] = 0;
    const char *v = ss_tr("Journal", key);
    if (v && strcmp(v, key) != 0 && v[0]) return v;
    return raw;
}

static bool save_bench_load(void) {
    FILE *f = fopen(save_path_for(g_saveSlot, true), "rb");
    if (!f) return false;
    char magic[16] = "";
    char rm[48] = "tut_01";
    float bx = 47.94f, by = 6.57f;
    int hp=5, maxHp=5, bMaxHp=0, silk=0, silkMax=9, nailDmg=5, spUp=0, spFr=0, mSh=0;
    int ros=0, sh=0, cr=0, ask=0, bdef=0;
    unsigned int abMask=0, tMask=0;
    int shopB[6] = {0};
    if (fscanf(f, "%15s %47s %f %f %d %d %d %d %d %d %d %d %d %d %d %d %d %d %u %u %d %d %d %d %d %d",
               magic, rm, &bx, &by, &hp, &maxHp, &bMaxHp, &silk, &silkMax, &nailDmg,
               &spUp, &spFr, &mSh, &ros, &sh, &cr, &ask, &bdef, &abMask, &tMask,
               &shopB[0], &shopB[1], &shopB[2], &shopB[3], &shopB[4], &shopB[5]) == 26 && (!strcmp(magic, "SSSV2") || !strcmp(magic, "SSSV3") || !strcmp(magic, "SSSV4"))) {
        if (!strcmp(magic, "SSSV3") || !strcmp(magic, "SSSV4")) {
            int ca = 0, cr2 = 0; char crm[48] = ""; float cx2 = 0, cy2 = 0;
            if (fscanf(f, "%d %47s %f %f %d", &ca, crm, &cx2, &cy2, &cr2) == 5) {
                g_cocoonActive = (ca != 0);
                snprintf(g_cocoonRoom, sizeof g_cocoonRoom, "%s", crm);
                g_cocoonX = cx2; g_cocoonY = cy2; g_cocoonRosaries = cr2;
            }
        }
        snprintf(g_benchRoom, sizeof g_benchRoom, "%s", rm);
        g_benchX = bx; g_benchY = by;
        P.hp = hp > 0 ? hp : 5;
        P.bonusMaxHp = bMaxHp;
        P.maxHp = maxHp > 0 ? maxHp : 5;
        P.silk = silk;
        P.silkMax = silkMax >= 9 ? silkMax : 9;
        P.nailDamage = nailDmg > 0 ? nailDmg : 5;
        P.spoolUpgrades = spUp;
        P.spoolFragments = spFr;
        P.maskShards = mSh;
        P.rosaries = ros;
        P.shards = sh;
        if (cr >= 0 && cr < NUM_CRESTS) g_crest = cr;
        if (ask >= 0 && ask < 6) P.activeSilkSkill = ask;
        g_bossDefeated = (bdef != 0);
        P.hasDash        = (abMask & (1u << 0)) != 0;
        P.hasBrolly      = (abMask & (1u << 1)) != 0;
        P.hasWalljump    = (abMask & (1u << 2)) != 0;
        P.hasDoubleJump  = (abMask & (1u << 3)) != 0;
        P.hasChargeSlash = (abMask & (1u << 4)) != 0;
        P.hasSuperJump   = (abMask & (1u << 5)) != 0;
        P.hasHarpoonDash = (abMask & (1u << 6)) != 0;
        P.hasNeedolin    = (abMask & (1u << 7)) != 0;
        P.hasQuill       = (abMask & (1u << 8)) != 0;
        P.hasBind        = (abMask & (1u << 9)) != 0;
        P.hasSprint      = (abMask & (1u << 10)) != 0;
        for (int k = 0; k < 6; k++) P.hasSilkSkill[k] = (abMask & (1u << (11 + k))) != 0;
        for (int i = 0; i < NUM_TOOLS; i++) TOOLS[i].equipped = (tMask & (1u << i)) != 0;
        for (int i = 0; i < NUM_SHOP_ITEMS && i < 6; i++) SHOP_ITEMS[i].bought = shopB[i];
        if (!strcmp(magic, "SSSV4")) {
            int mb = 0, fl = 0, ta = 10, at = 0, ncl = 0;
            unsigned int bwm = 1u;
            if (fscanf(f, "%d %d %u %d %d %d", &mb, &fl, &bwm, &ta, &at, &ncl) == 6) {
                g_mossBerries = mb >= 0 ? mb : 0;
                g_fleasRescued = fl >= 0 ? fl : 0;
                g_bellwayMask = bwm;
                P.toolAmmo = (ta >= 0 && ta <= 10) ? ta : 10;
                P.activeTool = (at >= 0 && at < 3) ? at : 0;
                g_nCollectedLog = 0;
                for (int ci = 0; ci < ncl && ci < MAX_COLLECTED_LOG; ci++) {
                    char crm[48], ck[32]; int rx = 0, ry = 0;
                    if (fscanf(f, "%47s %31s %d %d", crm, ck, &rx, &ry) == 4) {
                        CollectedEntry *e = &g_collectedLog[g_nCollectedLog++];
                        snprintf(e->room, sizeof e->room, "%s", crm);
                        snprintf(e->kind, sizeof e->kind, "%s", ck);
                        e->rx = rx; e->ry = ry;
                    }
                }
            }
            {
                char sline[128];
                unsigned sf = 0, mf = 0, qa = 0, qc = 0, sc = 0, bh = 0;
                int chp = 0, rh = 0, rs = 0, cm = 0, po = 0, sk = 0, nt = 0;
                int s2[8] = {0};
                while (fgets(sline, sizeof sline, f)) {
                    if (sscanf(sline, "STORY %u", &sf) == 1) { g_storyFlags = (u32)sf; }
                    else if (sscanf(sline, "MAPS %u", &mf) == 1) { g_mapsOwnedMask = (u32)mf; }
                    else if (sscanf(sline, "QUESTS %u %u %d %u", &qa, &qc, &chp, &sc) == 4) {
                        g_questsAccepted = (u32)qa; g_questsCompleted = (u32)qc;
                        g_courierHp = chp; g_specialCharms = (u32)sc;
                    } else if (sscanf(sline, "ITEMS %d %d %d %d %d %d %u", &rh, &rs, &cm, &po, &sk, &nt, &bh) == 7) {
                        g_relicsHeld = rh; g_relicsSold = rs; g_craftmetal = cm;
                        g_paleOil = po; g_simpleKeys = sk; g_needleTier = nt; g_bellhomeMask = (u32)bh;
                    } else if (sscanf(sline, "SHOP2 %d %d %d %d %d %d %d %d",
                                      &s2[0], &s2[1], &s2[2], &s2[3], &s2[4], &s2[5], &s2[6], &s2[7]) == 8) {
                        for (int si = 0; si < 8 && (7 + si) < NUM_SHOP_ITEMS; si++) SHOP_ITEMS[7 + si].bought = s2[si];
                    } else {
                        unsigned tm = 0, sm = 0, am = 0; int ss = 0;
                        char jn[36]; int jk = 0;
                        if (sscanf(sline, "NET %u %u %u %d", &tm, &sm, &am, &ss) == 4) {
                            g_tubeMask = (u32)tm; g_subMask = (u32)sm; g_achMask = (u32)am; g_steelSoul = (ss != 0);
                        } else if (sscanf(sline, "JRNE %35s %d", jn, &jk) == 2 && g_nJrnLog < MAX_JRN_LOG) {
                            snprintf(g_jrnLog[g_nJrnLog].name, sizeof g_jrnLog[g_nJrnLog].name, "%s", jn);
                            g_jrnLog[g_nJrnLog].kills = jk;
                            g_nJrnLog++;
                        }
                    }
                }
            }
        }
        g_hasSave = true;
    }
    fclose(f);
    return g_hasSave;
}

static void save_bench_store(const char *room, float bx, float by) {
    if (room && *room) {
        snprintf(g_benchRoom, sizeof g_benchRoom, "%s", room);
        g_benchX = bx; g_benchY = by;
        g_benchMsgT = 2.6f;
    }
#ifndef __HOST__
    mkdir("sdmc:/3ds", 0777);
    mkdir("sdmc:/3ds/ss3ds", 0777);
#endif
    unsigned int abMask =
        (P.hasDash ? 1u<<0 : 0) | (P.hasBrolly ? 1u<<1 : 0) | (P.hasWalljump ? 1u<<2 : 0) | (P.hasDoubleJump ? 1u<<3 : 0) |
        (P.hasChargeSlash ? 1u<<4 : 0) | (P.hasSuperJump ? 1u<<5 : 0) | (P.hasHarpoonDash ? 1u<<6 : 0) |
        (P.hasNeedolin ? 1u<<7 : 0) | (P.hasQuill ? 1u<<8 : 0) | (P.hasBind ? 1u<<9 : 0) | (P.hasSprint ? 1u<<10 : 0);
    for (int k = 0; k < 6; k++) if (P.hasSilkSkill[k]) abMask |= (1u << (11 + k));
    unsigned int tMask = 0;
    for (int i = 0; i < NUM_TOOLS; i++) if (TOOLS[i].equipped) tMask |= (1u << i);
    FILE *f = fopen(save_path(), "wb");
    if (f) {
        fprintf(f, "SSSV4 %s %.2f %.2f %d %d %d %d %d %d %d %d %d %d %d %d %d %d %u %u %d %d %d %d %d %d %d %s %.2f %.2f %d\n",
                g_benchRoom, g_benchX, g_benchY, P.hp, P.maxHp, P.bonusMaxHp, P.silk, P.silkMax, P.nailDamage,
                P.spoolUpgrades, P.spoolFragments, P.maskShards, P.rosaries, P.shards, g_crest, P.activeSilkSkill,
                g_bossDefeated ? 1 : 0, abMask, tMask,
                SHOP_ITEMS[0].bought, SHOP_ITEMS[1].bought, SHOP_ITEMS[2].bought,
                SHOP_ITEMS[3].bought, SHOP_ITEMS[4].bought, SHOP_ITEMS[5].bought,
                g_cocoonActive ? 1 : 0, g_cocoonRoom[0] ? g_cocoonRoom : "none", g_cocoonX, g_cocoonY, g_cocoonRosaries);
        fprintf(f, "%d %d %u %d %d %d\n", g_mossBerries, g_fleasRescued, g_bellwayMask, P.toolAmmo, P.activeTool, g_nCollectedLog);
        for (int ci = 0; ci < g_nCollectedLog; ci++) {
            fprintf(f, "%s %s %d %d\n", g_collectedLog[ci].room, g_collectedLog[ci].kind, g_collectedLog[ci].rx, g_collectedLog[ci].ry);
        }
        fprintf(f, "STORY %u\n", (unsigned)g_storyFlags);
        fprintf(f, "MAPS %u\n", (unsigned)g_mapsOwnedMask);
        fprintf(f, "QUESTS %u %u %d %u\n", (unsigned)g_questsAccepted, (unsigned)g_questsCompleted, g_courierHp, (unsigned)g_specialCharms);
        fprintf(f, "ITEMS %d %d %d %d %d %d %u\n", g_relicsHeld, g_relicsSold, g_craftmetal, g_paleOil, g_simpleKeys, g_needleTier, (unsigned)g_bellhomeMask);
        fprintf(f, "SHOP2 %d %d %d %d %d %d %d %d\n",
                SHOP_ITEMS[7].bought, SHOP_ITEMS[8].bought, SHOP_ITEMS[9].bought, SHOP_ITEMS[10].bought,
                SHOP_ITEMS[11].bought, SHOP_ITEMS[12].bought, SHOP_ITEMS[13].bought, SHOP_ITEMS[14].bought);
        fprintf(f, "NET %u %u %u %d\n", (unsigned)g_tubeMask, (unsigned)g_subMask, (unsigned)g_achMask, g_steelSoul ? 1 : 0);
        for (int ji = 0; ji < g_nJrnLog; ji++) {
            fprintf(f, "JRNE %s %d\n", g_jrnLog[ji].name, g_jrnLog[ji].kills);
        }
        fclose(f);
        g_hasSave = true;
        g_saveIconT = 2.0f;
    }
}

static bool shop_buy(int idx) {
    if (idx < 0 || idx >= NUM_SHOP_ITEMS) return false;
    ShopItem *it = &SHOP_ITEMS[idx];
    if (it->kind == 6) {
        int aid = room_region_id(R.id);
        if (g_mapsOwnedMask & (1u << aid)) {
            snprintf(g_shopMsg, sizeof g_shopMsg, "%s",
                     (g_lang == LANG_ZH) ? "已售罄！" : (g_lang == LANG_ES ? "¡Agotado!" : "Sold out!"));
            g_shopMsgT = 1.6f;
            return false;
        }
        if (P.rosaries < it->cost) {
            snprintf(g_shopMsg, sizeof g_shopMsg,
                     (g_lang == LANG_ZH) ? "念珠不足 (需要 %d)" : (g_lang == LANG_ES ? "Faltan rosarios (%d)" : "Not enough Rosaries (%d)"),
                     it->cost);
            g_shopMsgT = 1.6f;
            return false;
        }
        P.rosaries -= it->cost;
        g_mapsOwnedMask |= (1u << aid);
        if (aid == 1) g_mapsOwnedMask |= (1u << 0);
        g_currencyT = 3.0f;
        ss_audio_sfx("sfx_map_upd");
        snprintf(g_shopMsg, sizeof g_shopMsg,
                 (g_lang == LANG_ZH) ? "已购得地图：%s" : (g_lang == LANG_ES ? "Mapa adquirido: %s" : "Map acquired: %s"),
                 region_name_loc(aid));
        g_shopMsgT = 2.4f;
#ifdef __HOST__
        HMET.shopPurchases++;
#endif
        return true;
    }
    /* Special barter items: Relic Appraisal (13) & Mossberry Trade (14) */
    if (it->kind == 13) {
        if (g_relicsHeld <= 0) {
            snprintf(g_shopMsg, sizeof g_shopMsg, "%s",
                     (g_lang == LANG_ZH) ? "你身上没有待鉴定的遗物" : "No Relics to appraise");
            g_shopMsgT = 1.8f;
            return false;
        }
        g_relicsHeld--;
        g_relicsSold++;
        it->bought++;
        P.rosaries += 120;
        g_currencyT = 3.0f;
        ss_audio_sfx("sfx_shop");
        snprintf(g_shopMsg, sizeof g_shopMsg,
                 (g_lang == LANG_ZH) ? "斯克朗奇鉴定了古遗物！+120 念珠 (累计 %d)" : "Relic appraised! +120 Rosaries (%d sold)",
                 g_relicsSold);
        g_shopMsgT = 2.6f;
        return true;
    }
    if (it->kind == 14) {
        if (g_mossBerries <= 0) {
            snprintf(g_shopMsg, sizeof g_shopMsg, "%s",
                     (g_lang == LANG_ZH) ? "你身上没有苔莓可交付" : "No Mossberries to trade");
            g_shopMsgT = 1.8f;
            return false;
        }
        g_mossBerries--;
        it->bought++;
        P.rosaries += 45;
        g_currencyT = 3.0f;
        ss_audio_sfx("sfx_shop");
        if (it->bought >= 3 && !(g_specialCharms & (1u << 0))) {
            g_specialCharms |= (1u << 0);
            snprintf(g_shopMsg, sizeof g_shopMsg, "%s",
                     (g_lang == LANG_ZH) ? "获赠德鲁伊之眼！(受击回丝) +45念珠" : "Received Druid's Eye! (+Silk on hit)");
            trigger_quest_banner(2, (g_lang == LANG_ZH) ? "德鲁伊之眼" : "Druid's Eye",
                                 (g_lang == LANG_ZH) ? "受击时恢复灵丝" : "Gain Silk when hit");
        } else {
            snprintf(g_shopMsg, sizeof g_shopMsg,
                     (g_lang == LANG_ZH) ? "交付苔莓！+45 念珠 (已交付 %d/3)" : "Mossberry traded! +45 Rosaries (%d/3)",
                     it->bought);
        }
        g_shopMsgT = 2.6f;
        return true;
    }
    int realCost = it->cost;
    if (it->kind == 2) {
        /* Authentic Plinney Needle Sharpening: 1st sharpen is FREE, or Pale Oil waives cost! */
        if (g_needleTier == 0 || g_paleOil > 0) realCost = 0;
        else realCost = 100 + g_needleTier * 80;
    }
    if (it->bought >= it->maxStock) {
        snprintf(g_shopMsg, sizeof g_shopMsg, "%s",
                 (g_lang == LANG_ZH) ? "已售罄！" : (g_lang == LANG_ES ? "¡Agotado!" : "Sold out!"));
        g_shopMsgT = 1.6f;
        return false;
    }
    if (P.rosaries < realCost) {
        snprintf(g_shopMsg, sizeof g_shopMsg,
                 (g_lang == LANG_ZH) ? "念珠不足 (需要 %d)" : (g_lang == LANG_ES ? "Faltan rosarios (%d)" : "Need %d Rosaries"),
                 realCost);
        g_shopMsgT = 1.6f;
        return false;
    }
    P.rosaries -= realCost;
    it->bought++;
    g_currencyT = 3.0f;
    ss_audio_sfx("pickup");
    if (it->kind == 0) {
        upgrade_silk_spool(1);
    } else if (it->kind == 1) {
        if (P.bonusMaxHp < 5) P.bonusMaxHp++;
        P.maxHp = PD_INIT_MAX_HEALTH + P.bonusMaxHp + (TOOLS[3].equipped ? 2 : 0);
        P.hp = P.maxHp;
        snprintf(g_shopMsg, sizeof g_shopMsg,
                 (g_lang == LANG_ZH) ? "生命上限提升 → %d" : (g_lang == LANG_ES ? "Salud máx. → %d" : "Max Health → %d"), P.maxHp);
        g_shopMsgT = 2.4f;
    } else if (it->kind == 2) {
        bool usedOil = (g_needleTier > 0 && g_paleOil > 0);
        if (usedOil) g_paleOil--;
        g_needleTier++;
        P.nailDamage += usedOil ? 6 : 4;
        static const char *TIER_ZH[5] = { "旧织针", "磨利织针", "璀璨织针", "蜂钢织针", "苍白织针" };
        const char *tn = TIER_ZH[g_needleTier < 5 ? g_needleTier : 4];
        if (g_lang == LANG_ZH) snprintf(g_shopMsg, sizeof g_shopMsg, "%s 锻成！伤害 → %d", tn, P.nailDamage);
        else snprintf(g_shopMsg, sizeof g_shopMsg, "Needle Forged (Tier %d)! DMG → %d", g_needleTier, P.nailDamage);
        g_shopMsgT = 2.6f;
    } else if (it->kind == 3) {
        TOOLS[0].equipped = true;
        snprintf(g_shopMsg, sizeof g_shopMsg, "%s",
                 (g_lang == LANG_ZH) ? "已装备：疾行之靴" : (g_lang == LANG_ES ? "Equipado: Botas" : "Equipped: Swift Boots"));
        g_shopMsgT = 2.4f;
    } else if (it->kind == 4) {
        TOOLS[1].equipped = true;
        snprintf(g_shopMsg, sizeof g_shopMsg, "%s",
                 (g_lang == LANG_ZH) ? "已装备：漂浮披风" : (g_lang == LANG_ES ? "Equipado: Capa" : "Equipped: Drifter Cloak"));
        g_shopMsgT = 2.4f;
    } else if (it->kind == 5) {
        TOOLS[5].equipped = true;
        snprintf(g_shopMsg, sizeof g_shopMsg, "%s",
                 (g_lang == LANG_ZH) ? "已装备：罗盘针" : (g_lang == LANG_ES ? "Equipado: Brújula" : "Equipped: Compass Pin"));
        g_shopMsgT = 2.4f;
    } else if (it->kind == 7) {
        g_specialCharms |= (1u << 1);
        snprintf(g_shopMsg, sizeof g_shopMsg, "%s",
                 (g_lang == LANG_ZH) ? "已获得：磁铁胸针 (自动吸取远处念珠)" : "Acquired: Magnetite Brooch");
        g_shopMsgT = 2.4f;
    } else if (it->kind == 8) {
        g_specialCharms |= (1u << 2);
        snprintf(g_shopMsg, sizeof g_shopMsg, "%s",
                 (g_lang == LANG_ZH) ? "已获得：熔岩护铃 (抵御熔岩/陷阱伤害)" : "Acquired: Magma Bell");
        g_shopMsgT = 2.4f;
    } else if (it->kind == 9) {
        g_craftmetal++;
        P.shards += 25;
        snprintf(g_shopMsg, sizeof g_shopMsg,
                 (g_lang == LANG_ZH) ? "购得工艺金属 (%d) +25 碎片" : "Craftmetal (%d) +25 Shards", g_craftmetal);
        g_shopMsgT = 2.4f;
    } else if (it->kind == 10) {
        g_bellhomeMask |= (1u << 0) | (1u << 1) | (1u << 2);
        snprintf(g_shopMsg, sizeof g_shopMsg, "%s",
                 (g_lang == LANG_ZH) ? "留声机已送至大黄蜂钟居！" : "Gramophone delivered to Bellhome!");
        g_shopMsgT = 2.6f;
    } else if (it->kind == 11) {
        g_bellhomeMask |= (1u << 0) | (1u << 1) | (1u << 3);
        snprintf(g_shopMsg, sizeof g_shopMsg, "%s",
                 (g_lang == LANG_ZH) ? "温泉浴桶已送至大黄蜂钟居！" : "Bellhome Spa installed!");
        g_shopMsgT = 2.6f;
    } else if (it->kind == 12) {
        g_bellhomeMask |= (1u << 0) | (1u << 1) | (1u << 4);
        snprintf(g_shopMsg, sizeof g_shopMsg, "%s",
                 (g_lang == LANG_ZH) ? "大黄蜂钟居已粉刷红金织丝漆！" : "Bellhome Lacquer applied!");
        g_shopMsgT = 2.6f;
    }
#ifdef __HOST__
    HMET.shopPurchases++;
#endif
    return true;
}

static bool shop_item_visible(int idx) {
    if (idx < 0 || idx >= NUM_SHOP_ITEMS) return false;
    u8 cat = (g_activeNpcIdx >= 0 && g_activeNpcIdx < NUM_NPCS) ? NPCS[g_activeNpcIdx].shopCat : 1;
    int k = SHOP_ITEMS[idx].kind;
    if (cat == 2) return (k == 5 || k == 6);                                   /* Shakra: Compass + Area Map */
    if (cat == 3) return (k == 0 || k == 8 || k == 9 || k == 3 || k == 4);     /* Forge Daughter: Magma Bell, Craftmetal, Tools */
    if (cat == 4) return (k == 2);                                             /* Plinney: Tiered Needle Sharpening */
    if (cat == 5) return (k == 14 || k == 0 || k == 1);                        /* Moss Druid: Trade Mossberry + Shards */
    if (cat == 6) return (k == 10 || k == 11 || k == 12 || k == 0 || k == 1);  /* Frey (Belltown): Bellhome Furniture + Shards */
    if (cat == 7) return (k == 13);                                            /* Scrounge (Relic Seeker): Appraise & Sell Relics */
    if (cat == 8) return (k == 9 || k == 0 || k == 1 || k == 8);               /* Twelfth Architect: Craftmetal, Spool, Mask, Magma Bell */
    return (k == 0 || k == 1 || k == 7 || k == 9 || k == 3);                   /* Pebb / Bay Shop: General + Magnetite Brooch + Craftmetal */
}

static int shop_first_visible(void) {
    for (int i = 0; i < NUM_SHOP_ITEMS; i++) if (shop_item_visible(i)) return i;
    return 0;
}

static int shop_step_visible(int cur, int dir) {
    for (int s = 1; s <= NUM_SHOP_ITEMS; s++) {
        int cand = (cur + dir * s + NUM_SHOP_ITEMS) % NUM_SHOP_ITEMS;
        if (shop_item_visible(cand)) return cand;
    }
    return cur;
}

static const char *npc_voice_for_speaker(const char *speaker, int pageIdx) {
    int h = 0;
    if (speaker) { for (const unsigned char *s = (const unsigned char *)speaker; *s; s++) h += *s; }
    int v3 = ((pageIdx >= 0 ? pageIdx : 0) + h) % 3;
    int v2 = ((pageIdx >= 0 ? pageIdx : 0) + h) & 1;
    static const char *const V_PEBB[3]   = { "v_pebb_0",   "v_pebb_1",   "v_pebb_2" };
    static const char *const V_CM[3]     = { "v_cm_0",     "v_cm_1",     "v_cm_2" };
    static const char *const V_SHAKRA[3] = { "v_shakra_0", "v_shakra_1", "v_shakra_2" };
    static const char *const V_PILG[3]   = { "v_pilg_0",   "v_pilg_1",   "v_pilg_2" };
    static const char *const V_DRUID[3]  = { "v_druid_0",  "v_druid_1",  "v_druid_2" };
    static const char *const V_BELL[3]   = { "v_bell_0",   "v_bell_1",   "v_bell_2" };
    static const char *const V_HERM[3]   = { "v_herm_0",   "v_herm_1",   "v_herm_2" };
    static const char *const V_FORGE[3]  = { "v_forge_0",  "v_forge_1",  "v_forge_2" };
    static const char *const V_SHERMA[3] = { "v_sherma_0", "v_sherma_1", "v_sherma_2" };
    static const char *const V_PLIN[3]   = { "v_plin_0",   "v_plin_1",   "v_plin_2" };
    static const char *const V_PAVO[2]   = { "v_pavo_0",   "v_pavo_1" };
    static const char *const V_VAULT[3]  = { "v_vault_0",  "v_vault_1",  "v_vault_2" };
    static const char *const V_BAY[3]    = { "v_bay_0",    "v_bay_1",    "v_bay_2" };
    static const char *const V_YARN[3]   = { "v_yarn_0",   "v_yarn_1",   "v_yarn_2" };
    static const char *const V_SEAM[3]   = { "v_seam_0",   "v_seam_1",   "v_seam_2" };
    static const char *const V_ARCH[3]   = { "v_arch_0",   "v_arch_1",   "v_arch_2" };
    static const char *const V_HUNT[3]   = { "v_hunt_0",   "v_hunt_1",   "v_hunt_2" };
    static const char *const V_PINS[2]   = { "v_pins_0",   "v_pins_1" };
    static const char *const V_FLEA[3]   = { "v_flea_0",   "v_flea_1",   "v_flea_2" };
    static const char *const V_BALLOW[3] = { "v_ballow_0", "v_ballow_1", "v_ballow_2" };
    static const char *const V_NUU[2]    = { "v_nuu_0",    "v_nuu_1" };
    if (!speaker) return V_PILG[v3];
    if (strstr(speaker, "谢尔玛") || strstr(speaker, "Sherma")) return V_SHERMA[v3];
    if (strstr(speaker, "侍女") || strstr(speaker, "Maid") || strstr(speaker, "Cuidadora")) return V_CM[v3];
    if (strstr(speaker, "普林尼") || strstr(speaker, "Plinney")) return V_PLIN[v3];
    if (strstr(speaker, "帕沃") || strstr(speaker, "Pavo") || strstr(speaker, "迎宾") || strstr(speaker, "Greeter")) return V_PAVO[v2];
    if (strstr(speaker, "守密人") || strstr(speaker, "Vault") || strstr(speaker, "Librar")) return V_VAULT[v3];
    if (strstr(speaker, "船虫") || strstr(speaker, "Boat") || strstr(speaker, "海湾") || strstr(speaker, "Bay")) return V_BAY[v3];
    if (strstr(speaker, "雅纳碧") || strstr(speaker, "Yarnaby") || strstr(speaker, "医生")) return V_YARN[v3];
    if (strstr(speaker, "裁缝") || strstr(speaker, "Seamstress")) return V_SEAM[v3];
    if (strstr(speaker, "建筑师") || strstr(speaker, "Architect") || strstr(speaker, "管理员") || strstr(speaker, "Admin")) return V_ARCH[v3];
    if (strstr(speaker, "女猎手") || strstr(speaker, "Huntress")) return V_HUNT[v3];
    if (strstr(speaker, "针艺") || strstr(speaker, "Pinstress")) return V_PINS[v2];
    if (strstr(speaker, "穆什卡") || strstr(speaker, "Mooshka") || strstr(speaker, "跳蚤") || strstr(speaker, "Caravan")) return V_FLEA[v3];
    if (strstr(speaker, "巴洛") || strstr(speaker, "Ballow")) return V_BALLOW[v3];
    if (strstr(speaker, "努努") || strstr(speaker, "Nuu")) return V_NUU[v2];
    if (strstr(speaker, "佩布") || strstr(speaker, "Pebb") || strstr(speaker, "修补匠") || strstr(speaker, "Fixer")) return V_PEBB[v3];
    if (strstr(speaker, "沙克拉") || strstr(speaker, "Shakra")) return V_SHAKRA[v3];
    if (strstr(speaker, "苔藓") || strstr(speaker, "德鲁伊") || strstr(speaker, "Druid") || strstr(speaker, "蘑菇") || strstr(speaker, "Mushroom")) return V_DRUID[v3];
    if (strstr(speaker, "熔炉") || strstr(speaker, "锻造") || strstr(speaker, "Forge")) return V_FORGE[v3];
    if (strstr(speaker, "弗雷") || strstr(speaker, "Frey") || strstr(speaker, "钟心") || strstr(speaker, "Belltown")) return V_BELL[v3];
    if (strstr(speaker, "隐士") || strstr(speaker, "Hermit") || strstr(speaker, "遗物") || strstr(speaker, "Relic") || strstr(speaker, "面具") || strstr(speaker, "Mask")) return V_HERM[v3];
    return V_PILG[v3];
}

static void hornet_battle_cry(bool force) {
    static const char *const H_ATK[8] = {
        "h_atk_0", "h_atk_1", "h_atk_2", "h_atk_3",
        "h_atk_4", "h_atk_5", "h_atk_6", "h_atk_7"
    };
    if (!force && g_hornetVoiceCd > 0.0f) return;
    ss_audio_sfx(H_ATK[(g_hornetVoiceIdx++) & 7]);
    g_hornetVoiceCd = force ? 0.65f : 1.15f;
}

static void hornet_hurt_cry(void) {
    static const char *const H_HURT[3] = { "h_hurt_0", "h_hurt_1", "h_hurt_2" };
    ss_audio_sfx(H_HURT[(g_hornetVoiceIdx++) % 3]);
    g_hornetVoiceCd = 0.60f;
}

static const char *bug_cry_for_enemy(const Enemy *e, int idx) {
    const char *n = e ? e->name : "";
    if (strstr(n, "Cog") || strstr(n, "Clock") || strstr(n, "Architect")) return "bug_cry3";
    if (strstr(n, "Buzzer") || strstr(n, "Wasp") || strstr(n, "Spitter")) return "bug_cry4";
    if (strstr(n, "Hunter") || strstr(n, "Ant") || strstr(n, "Skarr")) return (idx & 1) ? "bug_cry5" : "bug_cry2";
    if (strstr(n, "Moss") || strstr(n, "Flutter") || strstr(n, "Moth") || strstr(n, "Clover")) return "bug_cry7";
    if (strstr(n, "Roller") || strstr(n, "Thumper") || strstr(n, "Goomba") || strstr(n, "Brawler")) return "bug_cry8";
    if (strstr(n, "Shell") || strstr(n, "Swamp") || strstr(n, "Wisp") || strstr(n, "Mite") || strstr(n, "Dust")) return "bug_cry9";
    if (strstr(n, "Song") || strstr(n, "Vault") || strstr(n, "Choir") || strstr(n, "Library") || strstr(n, "Under")) return "bug_cry10";
    if (e && e->kind == EK_FLY) return (idx & 1) ? "bug_cry6" : "bug_cry3";
    return (idx & 1) ? "bug_cry2" : "bug_cry1";
}

static void update_npcs(float dt) {
    for (int i = 0; i < NUM_NPCS; i++) {
        if (!npc_is_visible(i)) continue;
        NpcState *st = &g_npcState[i];
        st->animT += dt;
        bool busy = (D.open || g_shopOpen) && (g_activeNpcIdx == i);
        float dist = fabsf(P.x - st->x);
        if (busy || (dist < 4.5f && fabsf(P.y - NPCS[i].y) < 3.5f)) {
            st->vx = 0.0f;
            if (dist > 0.25f) st->facing = (P.x >= st->x) ? 1 : -1;
            continue;
        }
        if (NPCS[i].patrolR <= 0.1f) {
            st->vx = 0.0f;
            continue;
        }
        if (st->waitT > 0.0f) {
            st->waitT -= dt;
            st->vx = 0.0f;
            if (st->waitT <= 0.0f) {
                int dir = (st->x > NPCS[i].x + NPCS[i].patrolR * 0.5f) ? -1 :
                          ((st->x < NPCS[i].x - NPCS[i].patrolR * 0.5f) ? 1 : -st->facing);
                if (dir == 0) dir = 1;
                st->vx = (float)dir * 1.8f;
                st->facing = dir;
            }
        } else {
            float nx = st->x + st->vx * dt;
            float minX = NPCS[i].x - NPCS[i].patrolR;
            float maxX = NPCS[i].x + NPCS[i].patrolR;
            int ax = (int)floorf(nx + (st->vx > 0 ? 0.6f : -0.6f));
            int ay = (int)floorf(NPCS[i].y);
            bool wallAhead = room_solid(&R, ax, ay) || room_solid(&R, ax, ay + 1);
            bool floorAhead = room_solid(&R, ax, ay - 1) || room_solid(&R, ax, ay - 2);
            if (nx < minX || nx > maxX || wallAhead || !floorAhead) {
                if (nx < minX) st->x = minX;
                if (nx > maxX) st->x = maxX;
                st->vx = 0.0f;
                st->waitT = 2.2f;
            } else {
                st->x = nx;
                st->facing = (st->vx >= 0) ? 1 : -1;
            }
        }
    }
}

static void dialogue_open(const char *speaker, const char *sheet, const char *key) {
    const char *raw = ss_tr(sheet, key);
    if (!raw || !*raw) return;
    memset(&D, 0, sizeof D);
    strncpy(D.speaker, speaker, sizeof(D.speaker) - 1);
    strncpy(D.buf, raw, sizeof(D.buf) - 1);
    char *p = D.buf;
    bool hornet = false;
    while (*p && D.npages < MAX_DLG_PAGES) {
        if (!strncmp(p, "<hpage>", 7)) { hornet = true; p += 7; continue; }
        if (!strncmp(p, "<page", 5)) {
            char *gt = strchr(p, '>');
            if (gt) { hornet = false; p = gt + 1; continue; }
        }
        D.pages[D.npages] = p;
        D.isHornet[D.npages] = hornet;
        D.npages++;
        // Find next <page or <hpage
        char *nx = strstr(p, "<page");
        char *nh = strstr(p, "<hpage>");
        char *cut = (nx && nh) ? (nx < nh ? nx : nh) : (nx ? nx : nh);
        if (!cut) break;
        *cut = 0;
        p = cut + 1;
        if (!strncmp(cut + 1, "hpage>", 6)) { hornet = true; p = cut + 7; }
        else {
            char *gt = strchr(cut + 1, '>');
            if (gt) { hornet = false; p = gt + 1; }
        }
    }
    if (D.npages > 0) {
        D.open = true; D.cur = 0;
        if (D.isHornet[0]) ss_audio_sfx("v_hornet_0");
        else {
            const char *v = npc_voice_for_speaker(D.speaker, 0);
            if (v) ss_audio_sfx(v);
        }
    }
}

static void start_act_card(int actNum, const char *destRoom) {
    g_mode = GM_ACTCARD;
    g_curAct = actNum;
    g_seqT = 0.0f;
    g_actSfx2Played = false;
    strncpy(g_nextRoomAfterSeq, destRoom, sizeof(g_nextRoomAfterSeq) - 1);
    ss_audio_stop_bgm();
    ss_audio_stop_atmos();
    ss_audio_sfx("act_card1");
}

static void start_cutscene(const char *vidName, bool thenAct1, const char *destRoom) {
    strncpy(g_nextRoomAfterSeq, destRoom, sizeof(g_nextRoomAfterSeq) - 1);
    g_playActAfterVideo = thenAct1;
    if (ss_video_start(vidName)) {
        g_mode = GM_VIDEO;
    } else if (thenAct1) {
        start_act_card(1, destRoom);
    } else {
        g_mode = GM_PLAY;
        enter_room(destRoom, 0, 0, true);
    }
}

static const char *mount_game_data(void) {
    // Exact hk3ds-src/source/main.c external SD RomFS architecture (NOT a single huge CIA!)
    struct stat st;
    Handle fh = 0;
    if (R_SUCCEEDED(FSUSER_OpenFileDirectly(&fh, ARCHIVE_SDMC, fsMakePath(PATH_EMPTY, ""),
                                            fsMakePath(PATH_ASCII, "/3ds/ss3ds/" SS3DS_DATAFILE), FS_OPEN_READ, 0))) {
        if (R_SUCCEEDED(romfsMountFromFile(fh, 0, "romfs"))) {
            if (stat("romfs:/gfx/knight.spr", &st) == 0) return "SD:/3ds/ss3ds/" SS3DS_DATAFILE;
            romfsUnmount("romfs");
        } else {
            FSFILE_Close(fh);
        }
    }
#ifdef SS_HD
    // Fallback to standard ss3ds.romfs if ss3ds_hd.romfs is not yet copied
    fh = 0;
    if (R_SUCCEEDED(FSUSER_OpenFileDirectly(&fh, ARCHIVE_SDMC, fsMakePath(PATH_EMPTY, ""),
                                            fsMakePath(PATH_ASCII, "/3ds/ss3ds/ss3ds.romfs"), FS_OPEN_READ, 0))) {
        if (R_SUCCEEDED(romfsMountFromFile(fh, 0, "romfs"))) {
            if (stat("romfs:/gfx/knight.spr", &st) == 0) return "SD:/3ds/ss3ds/ss3ds.romfs";
            romfsUnmount("romfs");
        } else {
            FSFILE_Close(fh);
        }
    }
#endif
    if (R_SUCCEEDED(romfsMountSelf("romfs"))) {
        if (stat("romfs:/gfx/knight.spr", &st) == 0) return "embedded RomFS";
        romfsUnmount("romfs");
    }
    return NULL;
}

static void check_room_gates(void) {
    if (g_gateCd > 0 || g_arenaLocked) return;
    for (int i = 0; i < R.ngates; i++) {
        Gate *g = &R.gates[i];
        if (!g->target[0]) continue;
        // Background doorways ("door*") require pressing UP to enter — never suck player in while walking past!
        if (!strncmp(g->name, "door", 4)) continue;
        // Tight doorway trigger box (no premature 2.2-unit early suction!)
        if (P.x >= g->x0 - 0.35f && P.x <= g->x1 + 0.35f && P.y >= g->y0 - 0.40f && P.y <= g->y1 + 0.50f) {
            char tgt[48], ent[40];
            if (resolve_gate_full(R.id, g->name, g->target, g->entry, tgt, sizeof tgt, ent, sizeof ent) && strcmp(tgt, R.id) != 0) {
                if (!strcmp(tgt, "song_01") && !(g_storyFlags & STORY_CITADEL_ARRIVE)) {
                    g_storyFlags |= STORY_CITADEL_ARRIVE;
                    start_act_card(2, "song_01");
                    return;
                }
                if (!strcmp(tgt, "abyss_01") && !(g_storyFlags & STORY_ACT3_INTRO)) {
                    g_storyFlags |= STORY_ACT3_INTRO;
                    start_cutscene("act_03_intro", false, "abyss_01");
                    return;
                }
#ifdef __HOST__
                HMET.gateTransitions++;
                snprintf(HMET.lastTrans, sizeof HMET.lastTrans, "%s:%s->%s:%s", R.id, g->name, tgt, ent);
#endif
                enter_room_gate(tgt, ent);
                return;
            }
        }
    }
}

static void update_drops(float dt) {
    for (int i = 0; i < MAX_DROPS; i++) {
        Drop *d = &g_drops[i];
        if (!d->active) continue;
        d->life -= dt;
        if (d->life <= 0) { d->active = false; continue; }
        d->vy -= 30.0f * dt;
        float nx = d->x + d->vx * dt;
        if (!room_solid(&R, (int)floorf(nx), (int)floorf(d->y))) d->x = nx;
        else d->vx = -d->vx * 0.4f;
        float ny = d->y + d->vy * dt;
        if (!room_solid(&R, (int)floorf(d->x), (int)floorf(ny))) {
            d->y = ny;
        } else {
            if (d->vy < 0) {
                d->y = floorf(d->y) + 0.25f;
                d->vy = fabsf(d->vy) > 3.5f ? -d->vy * 0.45f : 0.0f;
                d->vx *= 0.65f;
            } else d->vy = 0;
        }
        // Magnetic pickup for rosary (0), shell shard (4), and dropped moss_berry (5)
        if ((d->kind == 0 || d->kind == 4 || d->kind == 5) && !P.dying) {
            float dx = P.x - d->x, dy = (P.y + 0.9f) - d->y;
            float dist = sqrtf(dx * dx + dy * dy);
            float maxLife = 14.0f;
            if (dist < 1.3f && d->life < maxLife - 0.18f) {
                d->active = false;
                if (d->kind == 0) {
                    P.rosaries += d->val;
                    g_currencyT = 4.0f;
                    vfx_spawn("rflash_", 3, d->x, d->y, 0.24f, 0.72f, 1.05f, false, true);
                    ss_audio_sfx("sfx_rosary");
                } else if (d->kind == 4) {
                    P.shards += d->val;
                    g_currencyT = 4.0f;
                    vfx_spawn("rflash_", 3, d->x, d->y, 0.24f, 0.65f, 0.95f, false, true);
                    ss_audio_sfx("sfx_shard");
                } else if (d->kind == 5) {
                    unlock_pickup_kind("moss_berry");
                    spawn_wave_fx(P.x, P.y + 0.9f, 1.4f);
                    ss_audio_sfx("bind");
                    burst_parts(d->x, d->y, 16, 6.0f, 0.45f, 2.8f, 6.0f, 145, 235, 110);
#ifdef __HOST__
                    HMET.pickupsCollected++;
#endif
                }
            } else if (dist < ((g_specialCharms & (1u << 1)) ? 10.5f : 4.5f) && d->life < maxLife - 0.35f) {
                float pull = (g_specialCharms & (1u << 1)) ? 52.0f : 35.0f;
                d->vx += (dx / dist) * pull * dt;
                d->vy += (dy / dist) * pull * dt;
            }
        }
    }
    for (int i = 0; i < MAX_WAVES; i++) {
        if (!g_waves[i].active) continue;
        g_waves[i].t += dt;
        if (g_waves[i].t >= g_waves[i].dur) g_waves[i].active = false;
    }
    for (int i = 0; i < MAX_FLEAS_FLY; i++) {
        FlyingFlea *ff = &g_flyFleas[i];
        if (!ff->active) continue;
        ff->t += dt;
        ff->x += ff->vx * dt;
        ff->y += ff->vy * dt;
        ff->vy += 1.5f * dt;
        if (ff->t > 2.2f) ff->active = false;
    }
}

static void damage_enemy(Enemy *e, int dmg, bool isSilkSkill, float kbX, float kbY) {
    if (!e || e->life != ES_ALIVE || dmg <= 0) return;
    e->hp -= dmg;
    e->flashT = 0.14f;
    g_hitstopT = 0.045f;
    g_shakeT = 0.11f;
    if (!isSilkSkill) {
        int gain = 1 + CRESTS[g_crest].silkBonus;
        P.silk += gain;
        if (P.silk > P.silkMax) P.silk = P.silkMax;
    }
    ss_audio_sfx("hit");
#ifdef __HOST__
    HMET.hitsLanded++;
    HMET.totalDmgDealt += dmg;
    if (isSilkSkill) HMET.silkSkillDamage += dmg;
#endif
    burst_parts(e->x, e->y, 10, 8.5f, 0.28f, 2.6f, 12.0f, 245, 255, 235);
    burst_parts(e->x, e->y, 6,  5.5f, 0.35f, 3.0f, 16.0f, 130, 215, 110);
    vfx_spawn("hitb_", 4, e->x, e->y + 0.8f, 0.26f, 0.65f, 1.15f, P.facing < 0, true);
    if (e->kind != EK_BOSS) {
        e->kbVx = kbX;
        e->kbVy = kbY;
    } else {
        e->kbVx = kbX * 0.25f;
        /* Multi-phase transitions & Stun triggers (Phase 1 -> Stun1/Phase 2 -> Stun2/Phase 3) */
        if (e->hp > 0) {
            if (e->bossPhase == 1 && e->hp <= (e->maxHp * 2) / 3) {
                e->bossPhase = 2;
                e->stunsTriggered++;
                e->state = 5; e->timer = 0.90f; e->vx = 0; e->vy = 0;
                vfx_spawn("stun_", 4, e->x, e->y + 1.0f, 0.48f, 0.8f, 1.4f, false, true);
#ifdef __HOST__
                HMET.bossStuns++;
                if (HMET.bossPhaseMax < 2) HMET.bossPhaseMax = 2;
#endif
            } else if (e->bossPhase == 2 && e->hp <= e->maxHp / 3) {
                e->bossPhase = 3;
                e->stunsTriggered++;
                e->state = 5; e->timer = 0.90f; e->vx = 0; e->vy = 0;
                vfx_spawn("stun_", 4, e->x, e->y + 1.0f, 0.48f, 0.8f, 1.4f, false, true);
#ifdef __HOST__
                HMET.bossStuns++;
                if (HMET.bossPhaseMax < 3) HMET.bossPhaseMax = 3;
#endif
            }
        }
    }
    if (e->hp <= 0) {
        g_totalKills++;
        jrn_record_kill(e->name);
        quests_check_auto();
#ifdef __HOST__
        HMET.enemiesKilled++;
#endif
        if (e->kind == EK_BOSS) {
            e->life = ES_BOSS_DYING;
            e->timer = 0.45f; e->animT = 0;
            burst_parts(e->x, e->y, 24, 11.0f, 0.55f, 3.5f, 14.0f, 255, 245, 220);
            vfx_spawn("pblast_", 4, e->x, e->y + 1.2f, 0.65f, 0.8f, 2.2f, false, true);
            vfx_spawn("quake_", 4, e->x, e->y + 0.5f, 0.58f, 0.9f, 2.1f, false, true);
            if (!strncmp(R.id, "abyss", 5)) vfx_spawn("shade_", 4, e->x, e->y + 1.0f, 0.65f, 1.0f, 2.0f, false, true);
            ss_audio_sfx("boss_die");
            if (!strcmp(R.id, "cradle_03") && !(g_storyFlags & STORY_ENDING_A)) {
                g_storyFlags |= STORY_ENDING_A;
                start_cutscene("ending_a", false, "bonetown");
            }
#ifdef __HOST__
            HMET.bossDefeated++;
#endif
        } else {
            e->life = ES_DYING_AIR;
            e->vx = (kbX >= 0 ? 1.0f : -1.0f) * 9.5f;
            e->vy = 9.0f;
            e->animT = 0;
            g_hitstopT = 0.045f;
            /* Species-matched death VFX & blood/silk particles */
            bool isVoid   = (strstr(e->name, "Abyss") || strstr(e->name, "Shadow") || strstr(e->name, "Black_Thread") || strstr(e->name, "Gloom"));
            bool isMoss   = (!strncmp(R.id, "tut_", 4) || strstr(e->name, "Moss"));
            bool isHaunt  = (strstr(e->name, "Pilgrim") || strstr(e->name, "Song") || strstr(e->name, "Weaver") || strstr(e->name, "Lace") || strstr(e->name, "Bell"));
            u8 pr = 235, pg = 185, pb = 115;
            if (isMoss)       { pr = 150; pg = 225; pb = 125; }
            else if (isHaunt) { pr = 245; pg = 240; pb = 218; }
            else if (isVoid)  { pr =  75; pg =  65; pb =  98; }
            vfx_spawn(isVoid ? "shade_" : "death_fx_", 4, e->x, e->y + 0.5f, 0.42f, 0.65f, 1.35f, false, true);
            burst_parts(e->x, e->y, 16, 9.0f, 0.45f, 3.0f, 15.0f, pr, pg, pb);
            ss_audio_sfx("enemy_die");
            /* Physical bouncing Rosaries (kind = 0) */
            int ndrop = e->geoDrop > 0 ? (e->geoDrop > 8 ? 8 : e->geoDrop) : 0;
            if (ndrop > 0) {
                int base = e->geoDrop / ndrop;
                int rem  = e->geoDrop % ndrop;
                for (int r = 0; r < ndrop; r++)
                    spawn_drop_val(0, e->x, e->y, (r - ndrop * 0.5f) * 2.2f, 6.0f + (r & 1) * 2.5f, base + (r < rem ? 1 : 0));
            }
            /* Physical bouncing Shell Shards (kind = 4, world_shard) */
            int ns = e->shardDrop > 0 ? (e->shardDrop > 6 ? 6 : e->shardDrop) : 0;
            if (ns > 0) {
                int sbase = e->shardDrop / ns;
                int srem  = e->shardDrop % ns;
                for (int s = 0; s < ns; s++)
                    spawn_drop_val(4, e->x, e->y + 0.2f, (s - ns * 0.5f) * 2.4f + 0.8f, 6.8f + (s & 1) * 2.6f, sbase + (s < srem ? 1 : 0));
            }
            // Authentic Aspid Collector mossberry drop in bone_01b / bone_05b / bonegrave / bonetown!
            if (e->kind == EK_FLY &&
                (!strcmp(R.id, "bone_01b") || !strcmp(R.id, "bone_05b") || !strcmp(R.id, "bonegrave") || !strcmp(R.id, "bonetown")) &&
                !pickup_was_collected(R.id, "enemy_moss_berry", 0, 0)) {
                pickup_mark_collected(R.id, "enemy_moss_berry", 0, 0);
                spawn_drop_val(5, e->x, e->y + 0.4f, 0.0f, 8.5f, 1);
                burst_parts(e->x, e->y + 0.3f, 14, 5.5f, 0.45f, 2.6f, 6.0f, 145, 235, 110);
            }
        }
    }
}

static void spawn_proj(int kind, float x, float y, float vx, float vy, int dmg, float life) {
    for (int i = 0; i < MAX_PROJ; i++) {
        if (!g_proj[i].active) {
            P.swingId++;
            g_proj[i] = (Projectile){ true, kind, x, y, vx, vy, life, dmg, P.swingId };
            return;
        }
    }
}

static void use_active_red_tool(void) {
    if (P.dying || P.bindT > 0) return;
    if (!tool_is_owned(2) && !tool_is_owned(4)) {
        snprintf(g_shopMsg, sizeof g_shopMsg, "%s", (g_lang == LANG_ZH) ? "尚未获得主动工具" : (g_lang == LANG_ES ? "Sin herramientas" : "No tool owned"));
        g_shopMsgT = 1.4f;
        return;
    }
    if (P.activeTool == 2) {
        if (!tool_is_owned(4) || P.toolAmmo < 2) { snprintf(g_shopMsg, sizeof g_shopMsg, "%s", (g_lang == LANG_ZH) ? "跳蚤酒未获得或弹药不足" : "Unavailable / No ammo"); g_shopMsgT = 1.4f; return; }
        P.toolAmmo -= 2;
        P.fleaBrewT = 8.0f;
        ss_audio_sfx("bind");
        burst_parts(P.x, P.y + 0.9f, 14, 5.5f, 0.45f, 2.5f, -3.0f, 255, 225, 115);
        snprintf(g_shopMsg, sizeof g_shopMsg, "%s", (g_lang == LANG_ZH) ? "跳蚤酒！移速与攻速提升" : (g_lang == LANG_ES ? "¡Brebaje de pulga!" : "Flea Brew! Speed UP"));
        g_shopMsgT = 1.8f;
    } else if (P.activeTool == 1) {
        if (P.toolAmmo < 1) { snprintf(g_shopMsg, sizeof g_shopMsg, "工具弹药不足"); g_shopMsgT = 1.4f; return; }
        P.toolAmmo -= 1;
        ss_audio_sfx("slash");
        spawn_proj(0, P.x + P.facing * 0.9f, P.y + 0.95f, P.facing * 32.0f, -3.5f, P.nailDamage, 0.55f);
        spawn_proj(0, P.x + P.facing * 0.9f, P.y + 0.95f, P.facing * 34.0f,  0.0f, P.nailDamage, 0.55f);
        spawn_proj(0, P.x + P.facing * 0.9f, P.y + 0.95f, P.facing * 32.0f,  3.5f, P.nailDamage, 0.55f);
    } else {
        if (P.toolAmmo < 1) { snprintf(g_shopMsg, sizeof g_shopMsg, "工具弹药不足"); g_shopMsgT = 1.4f; return; }
        P.toolAmmo -= 1;
        ss_audio_sfx("slash");
        spawn_proj(0, P.x + P.facing * 0.9f, P.y + 0.95f, P.facing * 35.0f, 0.0f, P.nailDamage, 0.60f);
    }
}

static void cast_silk_skill(void) {
    int sk = P.activeSilkSkill;
    if (sk < 0 || sk >= 6 || !P.hasSilkSkill[sk]) return;
    int cost = PD_SILK_SKILL_COST + CRESTS[g_crest].skillCostDelta;
    if (cost < 1) cost = 1;
    if (P.silk < cost) return;
    P.silk -= cost;
    float sm = CRESTS[g_crest].skillMul;
#ifdef __HOST__
    HMET.silkSkillsCast++;
#endif
    ss_audio_sfx("dash");
    if (sk == 1 || sk == 4) ss_audio_sfx("h_yell");
    else hornet_battle_cry(true);
    if (sk == 0) {
        /* Silkspear: fast piercing horizontal needle (15 base dmg) */
        int dmg = (int)roundf(15.0f * sm);
        spawn_proj(0, P.x + P.facing * 0.8f, P.y + 0.9f, P.facing * 34.0f, 0.0f, dmg, 0.65f);
        burst_parts(P.x + P.facing * 0.8f, P.y + 0.9f, 12, 9.0f, 0.30f, 2.8f, 0.0f, 255, 250, 240);
        vfx_spawn("fball_", 4, P.x + P.facing * 1.1f, P.y + 0.9f, 0.34f, 0.80f, 1.35f, P.facing < 0, true);
    } else if (sk == 1) {
        /* Thread Storm: radial silk AoE around Hornet (18 base dmg) */
        int dmg = (int)roundf(18.0f * sm);
        burst_parts(P.x, P.y + 0.9f, 22, 11.0f, 0.38f, 3.0f, 0.0f, 255, 252, 245);
        vfx_spawn("web_", 4, P.x, P.y + 0.9f, 0.42f, 0.95f, 1.65f, false, true);
        for (int i = 0; i < g_nEnemies; i++) {
            Enemy *e = &g_enemies[i];
            if (e->life != ES_ALIVE) continue;
            float dx = e->x - P.x, dy = e->y - (P.y + 0.9f);
            if (dx * dx + dy * dy <= 4.8f * 4.8f)
                damage_enemy(e, dmg, true, (dx >= 0 ? 10.0f : -10.0f), 5.0f);
        }
    } else if (sk == 2) {
        /* Cross Stitch: parry invuln + wide counter AoE (20 base dmg) */
        int dmg = (int)roundf(20.0f * sm);
        P.invulnT = 0.45f;
        burst_parts(P.x, P.y + 0.9f, 18, 10.0f, 0.32f, 2.8f, 0.0f, 255, 220, 225);
        vfx_spawn("parry_", 3, P.x, P.y + 0.9f, 0.32f, 0.90f, 1.55f, P.facing < 0, true);
        for (int i = 0; i < g_nEnemies; i++) {
            Enemy *e = &g_enemies[i];
            if (e->life != ES_ALIVE) continue;
            float dx = e->x - P.x, dy = e->y - (P.y + 0.9f);
            if (dx * dx + dy * dy <= 4.2f * 4.2f)
                damage_enemy(e, dmg, true, (dx >= 0 ? 12.0f : -12.0f), 6.0f);
        }
    } else if (sk == 3) {
        /* Sharpdart: invuln piercing silk dash (16 base dmg) */
        P.silkDashT = 0.16f;
        P.invulnT = 0.28f;
        P.swingId++;
        P.vx = P.facing * 36.0f; P.vy = 0.0f;
        burst_parts(P.x, P.y + 0.9f, 14, 8.0f, 0.28f, 2.8f, 0.0f, 255, 245, 250);
    } else if (sk == 4) {
        /* Rune Rage: silk rune detonation AoE (22 base dmg) */
        int dmg = (int)roundf(22.0f * sm);
        burst_parts(P.x + P.facing * 1.5f, P.y + 0.9f, 24, 12.0f, 0.45f, 3.2f, 0.0f, 255, 210, 230);
        vfx_spawn("rping_", 3, P.x + P.facing * 1.5f, P.y + 0.9f, 0.40f, 0.90f, 1.65f, false, true);
        vfx_spawn("fball_", 4, P.x + P.facing * 1.5f, P.y + 0.9f, 0.42f, 0.95f, 1.60f, false, true);
        for (int i = 0; i < g_nEnemies; i++) {
            Enemy *e = &g_enemies[i];
            if (e->life != ES_ALIVE) continue;
            float dx = e->x - P.x, dy = e->y - (P.y + 0.9f);
            if (dx * dx + dy * dy <= 5.2f * 5.2f)
                damage_enemy(e, dmg, true, (dx >= 0 ? 11.0f : -11.0f), 7.0f);
        }
    } else if (sk == 5) {
        /* Pale Nails: 3 homing pale needles (8 base dmg each = 24 total) */
        vfx_spawn("shade_", 4, P.x, P.y + 1.0f, 0.44f, 0.85f, 1.45f, P.facing < 0, true);
        int dmg = (int)roundf(8.0f * sm);
        for (int k = 0; k < 3; k++) {
            float vy = (k - 1) * 4.0f;
            spawn_proj(1, P.x + P.facing * 0.6f, P.y + 0.9f + (k - 1) * 0.45f, P.facing * 24.0f, vy, dmg, 1.2f);
        }
    }
}

static void update_projectiles(float dt) {
    for (int i = 0; i < MAX_PROJ; i++) {
        Projectile *pr = &g_proj[i];
        if (!pr->active) continue;
        pr->life -= dt;
        if (pr->life <= 0) { pr->active = false; continue; }
        if (pr->kind == 1) {
            /* Homing Pale Nail seeks nearest alive enemy */
            float bestD = 9999.0f; int bi = -1;
            for (int j = 0; j < g_nEnemies; j++) {
                if (g_enemies[j].life != ES_ALIVE) continue;
                float dx = g_enemies[j].x - pr->x, dy = g_enemies[j].y - pr->y;
                float d = dx * dx + dy * dy;
                if (d < bestD) { bestD = d; bi = j; }
            }
            if (bi >= 0 && bestD > 0.01f) {
                float d = sqrtf(bestD);
                float tx = ((g_enemies[bi].x - pr->x) / d) * 28.0f;
                float ty = ((g_enemies[bi].y - pr->y) / d) * 28.0f;
                pr->vx += (tx - pr->vx) * dt * 12.0f;
                pr->vy += (ty - pr->vy) * dt * 12.0f;
            }
        }
        pr->x += pr->vx * dt;
        pr->y += pr->vy * dt;
        for (int j = 0; j < g_nEnemies; j++) {
            Enemy *e = &g_enemies[j];
            if (e->life != ES_ALIVE || e->lastSwing == pr->swingId) continue;
            float r = (e->kind == EK_BOSS) ? 2.6f : 1.3f;
            if (fabsf(pr->x - e->x) < r && fabsf(pr->y - e->y) < r) {
                e->lastSwing = pr->swingId;
                damage_enemy(e, pr->damage, true, (pr->vx >= 0 ? 8.0f : -8.0f), 3.0f);
                if (pr->kind == 1) { pr->active = false; break; }
            }
        }
    }
}

static void update_enemies(float dt) {
    bool slashing = (P.slashT > 0.03f) && !P.dying;
    bool isUp = slashing && P.stateName && !strcmp(P.stateName, "UpSlash");
    bool isDown = slashing && P.stateName && !strcmp(P.stateName, "DownSpike");
    float px = P.x, py = P.y + 0.9f;

    for (int i = 0; i < g_nEnemies; i++) {
        Enemy *e = &g_enemies[i];
        if (e->life == ES_GONE) continue;
        e->animT += dt;
        if (e->flashT > 0) e->flashT -= dt;
        if (e->turnT > 0) e->turnT -= dt;

        // Real corpse physics: Death Air -> Death Land!
        if (e->life == ES_DYING_AIR) {
            e->vy -= 34.0f * dt;
            float nx = e->x + e->vx * dt;
            if (!room_solid(&R, (int)floorf(nx), (int)floorf(e->y))) e->x = nx;
            else e->vx = -e->vx * 0.35f;
            float ny = e->y + e->vy * dt;
            if (!room_solid(&R, (int)floorf(e->x), (int)floorf(ny - 0.3f))) {
                e->y = ny;
            } else if (e->vy < 0) {
                e->y = floorf(e->y) + 0.45f;
                e->vx = 0; e->vy = 0;
                e->life = ES_DEAD_LAND;
                e->animT = 0;
                e->timer = 4.0f;
                ss_audio_sfx("land");
            }
            continue;
        }
        if (e->life == ES_DEAD_LAND) {
            e->timer -= dt;
            if (e->timer <= 0) e->life = ES_GONE;
            continue;
        }
        if (e->life == ES_BOSS_DYING) {
            e->timer -= dt;
            e->flashT = 0.08f;
            e->x += sinf(e->animT * 55.0f) * 0.08f;
            e->y += cosf(e->animT * 48.0f) * 0.06f;
            float bMinX = g_arenaLocked ? (g_arenaMinX + 1.25f) : e->minX;
            float bMaxX = g_arenaLocked ? (g_arenaMaxX - 1.25f) : e->maxX;
            if (e->x < bMinX) e->x = bMinX;
            if (e->x > bMaxX) e->x = bMaxX;
            if (e->y < e->baseY + 1.0f) e->y = e->baseY + 1.0f;
            if (e->y > e->baseY + 8.0f) e->y = e->baseY + 8.0f;
            if (e->timer <= 0) {
                e->life = ES_GONE;
                g_bossDefeated = true;
                pickup_mark_collected(R.id, "boss_defeated", 0, 0);
                g_arenaLocked = false;
                memset(g_bossRocks, 0, sizeof g_bossRocks);
                g_shakeT = 0.45f;
                g_hitstopT = 0.12f;
                // Only Mossbone Mother explodes into green moss chunks; all bosses burst silk/gold particles + rosaries + shards!
                if (e->bossType == 0) {
                    spawn_drop(1, e->x - 0.8f, e->y + 0.6f, -7.5f, 11.0f);
                    spawn_drop(2, e->x,        e->y + 1.0f,  1.5f, 13.0f);
                    spawn_drop(3, e->x + 0.8f, e->y + 0.4f,  8.0f, 10.0f);
                }
                burst_parts(e->x, e->y + 0.6f, 28, 12.0f, 0.65f, 3.6f, 10.0f, 255, 240, 198);
                int bGeo = e->geoDrop > 0 ? e->geoDrop : 24;
                int bnd = bGeo > 12 ? 12 : bGeo;
                int bbase = bGeo / bnd, brem = bGeo % bnd;
                for (int r = 0; r < bnd; r++) {
                    float a = -6.0f + (float)r * (12.0f / (float)bnd);
                    spawn_drop_val(0, e->x, e->y, a, 7.0f + (r % 4) * 2.2f, bbase + (r < brem ? 1 : 0));
                }
                int bSh = e->shardDrop > 0 ? e->shardDrop : (e->bossType != 0 ? 4 : 0);
                if (bSh > 0) {
                    int bsnd = bSh > 6 ? 6 : bSh;
                    int bsbase = bSh / bsnd, bsrem = bSh % bsnd;
                    for (int s = 0; s < bsnd; s++) {
                        float a = -5.0f + (float)s * (10.0f / (float)bsnd);
                        spawn_drop_val(4, e->x, e->y + 0.4f, a, 8.2f + (s % 3) * 2.0f, bsbase + (s < bsrem ? 1 : 0));
                    }
                }
                ss_audio_bgm("romfs:/audio/bgm_win.ogg", false, 0.65f);
            }
            continue;
        }

        // Knockback decay with real wall, cliff & boss arena bounds check!
        if (fabsf(e->kbVx) > 0.1f || fabsf(e->kbVy) > 0.1f) {
            float nx = e->x + e->kbVx * dt;
            if (e->kind == EK_BOSS) {
                float bMinX = g_arenaLocked ? (g_arenaMinX + 1.25f) : e->minX;
                float bMaxX = g_arenaLocked ? (g_arenaMaxX - 1.25f) : e->maxX;
                if (nx < bMinX) { nx = bMinX; e->kbVx = 0; }
                if (nx > bMaxX) { nx = bMaxX; e->kbVx = 0; }
            }
            bool blocked = room_solid(&R, (int)floorf(nx), (int)floorf(e->y));
            if (e->kind == EK_CRAWLER && !room_solid(&R, (int)floorf(nx), (int)floorf(e->y - 0.9f))) blocked = true;
            if (!blocked) e->x = nx;
            if (e->kind != EK_CRAWLER) {
                float ny = e->y + e->kbVy * dt;
                if (e->kind == EK_BOSS) {
                    if (ny < e->baseY + 1.0f) { ny = e->baseY + 1.0f; e->kbVy = 0; }
                    if (ny > e->baseY + 8.0f) { ny = e->baseY + 8.0f; e->kbVy = 0; }
                }
                if (!room_solid(&R, (int)floorf(e->x), (int)floorf(ny))) e->y = ny;
            }
            e->kbVx *= expf(-10.0f * dt);
            e->kbVy *= expf(-10.0f * dt);
        }

        float dx = px - e->x;
        float dy = py - e->y;
        float dist = sqrtf(dx * dx + dy * dy);

        if (e->kind == EK_FLY) {
            /* Authentic Silksong Flying AI: AI_FLY_DRILL (Mossmir) / AI_FLY_SHOOT (Ranged) / AI_FLY_SWOOP (Swooper) */
            if (dist < 13.5f) {
                if (!e->aggro && g_bugCryCd <= 0.0f) {
                    ss_audio_sfx(bug_cry_for_enemy(e, i));
                    g_bugCryCd = 1.2f;
                }
                e->aggro = true;
            }
            else if (dist > 22.0f) { e->aggro = false; e->state = 0; }
            e->timer -= dt;
            if (!e->aggro) {
                float nx = e->x + e->vx * dt;
                if (nx < e->minX || nx > e->maxX || room_solid(&R, (int)floorf(nx + (e->vx > 0 ? 0.6f : -0.6f)), (int)floorf(e->y)))
                    e->vx = -e->vx;
                else e->x = nx;
                float ny = e->y + (e->homeY + sinf(e->animT * 3.0f + i) * 0.9f - e->y) * dt * 2.5f;
                if (!room_solid(&R, (int)floorf(e->x), (int)floorf(ny))) e->y = ny;
                e->facing = (e->vx >= 0) ? 1 : -1;
            } else if (e->aiStyle == AI_FLY_SHOOT) {
                float idealD = 6.8f;
                float tx = px + (e->x >= px ? idealD : -idealD);
                float ty = py + 3.0f + sinf(e->animT * 3.2f + i) * 0.6f;
                e->vx += ((tx - e->x) * 2.4f - e->vx) * dt * 4.0f;
                e->vy += ((ty - e->y) * 2.4f - e->vy) * dt * 4.0f;
                if (e->vx > 5.5f) e->vx = 5.5f;
                if (e->vx < -5.5f) e->vx = -5.5f;
                float nx = e->x + e->vx * dt, ny = e->y + e->vy * dt;
                if (!room_solid(&R, (int)floorf(nx), (int)floorf(e->y))) e->x = nx;
                if (!room_solid(&R, (int)floorf(e->x), (int)floorf(ny))) e->y = ny;
                e->facing = (dx >= 0) ? 1 : -1;
                if (e->state == 0 && e->timer <= 0) { e->state = 1; e->timer = 0.42f; }
                else if (e->state == 1) {
                    e->y += sinf(e->animT * 38.0f) * 0.06f;
                    if (e->timer <= 0) {
                        float dd = dist > 0.4f ? dist : 1.0f;
                        bool lob = (strstr(e->name, "Bomber") || strstr(e->name, "Bell"));
                        if (lob) spawn_eshot(e->x, e->y, (dx / dd) * 8.5f, 7.5f, 22.0f);
                        else     spawn_eshot(e->x, e->y, (dx / dd) * 11.0f, (dy / dd) * 11.0f, 0.0f);
                        ss_audio_sfx("sfx_e_spit");
                        e->state = 0; e->timer = 1.65f;
                    }
                }
            } else if (e->aiStyle == AI_FLY_SWOOP) {
                if (e->state == 0) { e->state = 1; e->timer = 0.90f; }
                else if (e->state == 1) {
                    float tx = px + (e->x >= px ? 4.2f : -4.2f);
                    float ty = py + 3.4f;
                    float gdx = tx - e->x, gdy = ty - e->y, gd = sqrtf(gdx*gdx + gdy*gdy) + 0.001f;
                    e->vx += ((gdx / gd) * 6.8f - e->vx) * dt * 5.0f;
                    e->vy += ((gdy / gd) * 5.8f - e->vy) * dt * 5.0f;
                    float nx = e->x + e->vx * dt, ny = e->y + e->vy * dt;
                    if (!room_solid(&R, (int)floorf(nx), (int)floorf(e->y))) e->x = nx;
                    if (!room_solid(&R, (int)floorf(e->x), (int)floorf(ny))) e->y = ny;
                    e->facing = (dx >= 0) ? 1 : -1;
                    if (gd < 1.8f || e->timer <= 0) { e->state = 2; e->timer = 0.35f; e->vx = 0; e->vy = 0; }
                } else if (e->state == 2) {
                    e->facing = (dx >= 0) ? 1 : -1;
                    e->y += sinf(e->animT * 42.0f) * 0.07f;
                    if (e->timer <= 0) {
                        e->state = 3; e->timer = 0.70f;
                        float dd = dist > 0.4f ? dist : 1.0f;
                        e->vx = (dx / dd) * 14.0f;
                        e->vy = (dy / dd) * 11.5f;
                        ss_audio_sfx("sfx_e_dive");
                    }
                } else if (e->state == 3) {
                    e->vy += 12.0f * dt;
                    float nx = e->x + e->vx * dt, ny = e->y + e->vy * dt;
                    bool hitW = room_solid(&R, (int)floorf(nx), (int)floorf(e->y));
                    bool hitF = room_solid(&R, (int)floorf(e->x), (int)floorf(ny));
                    if (!hitW) e->x = nx;
                    if (!hitF) e->y = ny;
                    if (hitW || hitF || e->timer <= 0) { e->state = 4; e->timer = 0.60f; e->vx *= 0.25f; e->vy = 2.0f; }
                } else {
                    float ny = e->y + 2.5f * dt;
                    if (!room_solid(&R, (int)floorf(e->x), (int)floorf(ny))) e->y = ny;
                    if (e->timer <= 0) { e->state = 1; e->timer = 0.90f; }
                }
            } else if (e->state == 0) {
                /* AI_FLY_DRILL (Mossmir / MossBone Fly): Initiate -> Get Above */
                e->state = 1; e->timer = 0.95f;
            } else if (e->state == 1) {
                /* Authentic Silksong Mossmir (MossBone Fly): Get Above — fly DIRECTLY above Hornet's head! */
                float tx = px;
                float ty = py + 4.2f;
                float gdx = tx - e->x, gdy = ty - e->y;
                float gd = sqrtf(gdx * gdx + gdy * gdy) + 0.001f;
                e->vx += ((gdx / gd) * 7.2f - e->vx) * dt * 6.0f;
                e->vy += ((gdy / gd) * 6.5f - e->vy) * dt * 6.0f;
                float nx = e->x + e->vx * dt, ny = e->y + e->vy * dt;
                if (!room_solid(&R, (int)floorf(nx), (int)floorf(e->y))) e->x = nx;
                if (!room_solid(&R, (int)floorf(e->x), (int)floorf(ny))) e->y = ny;
                e->facing = (dx >= 0) ? 1 : -1;
                if ((fabsf(e->x - px) < 0.85f && e->y > py + 2.2f) || e->timer <= 0) {
                    e->state = 2; e->timer = 0.34f; e->vx = 0; e->vy = 0;
                }
            } else if (e->state == 2) {
                e->facing = (dx >= 0) ? 1 : -1;
                e->y += sinf(e->animT * 48.0f) * 0.09f;
                if (e->timer <= 0) {
                    e->state = 3; e->timer = 0.65f;
                    e->vx = 0.0f;
                    e->vy = -17.5f;
                    ss_audio_sfx("sfx_e_dive");
                }
            } else if (e->state == 3) {
                float ny = e->y + e->vy * dt;
                bool hitF = room_solid(&R, (int)floorf(e->x), (int)floorf(ny - 0.35f));
                if (!hitF) e->y = ny;
                if (hitF || e->timer <= 0) {
                    e->state = 4; e->timer = 0.72f; e->vx = 0.0f; e->vy = 0.0f;
                    if (hitF) {
                        ss_audio_sfx("land");
                        burst_parts(e->x, e->y - 0.3f, 6, 4.5f, 0.25f, 2.0f, 10.0f, 180, 210, 165);
                    }
                }
            } else {
                if (e->timer < 0.45f) {
                    e->vy += (3.8f - e->vy) * dt * 4.0f;
                    float ny = e->y + e->vy * dt;
                    if (!room_solid(&R, (int)floorf(e->x), (int)floorf(ny))) e->y = ny;
                }
                e->facing = (dx >= 0) ? 1 : -1;
                if (e->timer <= 0) { e->state = 1; e->timer = 0.95f; }
            }
        } else if (e->kind == EK_CRAWLER) {
            /* Grounded enemies: 5 authentic Silksong archetypes (Patrol / Hopper / Warrior / Ranged / Static) */
            int curX = (int)floorf(e->x);
            int curY = (int)floorf(e->y);
            bool onFloor = room_solid(&R, curX, (int)floorf(e->y - 0.70f));
            if (!onFloor || e->vy > 0.1f) {
                e->vy -= 30.0f * dt;
                if (e->vy < -18.0f) e->vy = -18.0f;
                float ny = e->y + e->vy * dt;
                if (e->vy < 0 && room_solid(&R, curX, (int)floorf(ny - 0.55f))) {
                    e->y = floorf(ny - 0.55f) + 1.55f;
                    e->vy = 0.0f;
                    onFloor = true;
                } else if (!room_solid(&R, curX, (int)floorf(ny + 0.4f))) {
                    e->y = ny;
                } else {
                    e->vy = 0.0f;
                }
            } else {
                e->vy = 0.0f;
            }
            e->timer -= dt;
            int oldF = e->facing;
            if (e->aiStyle == AI_CRAWL_STATIC) {
                e->vx = 0.0f;
                e->facing = (dx >= 0) ? 1 : -1;
            } else if (e->aiStyle == AI_CRAWL_HOPPER) {
                if (e->state == 0) {
                    if (fabsf(dx) < 8.5f && fabsf(dy) < 3.5f && onFloor && e->timer <= 0) {
                        e->state = 1; e->timer = 0.30f; e->vx = 0; e->facing = (dx >= 0) ? 1 : -1;
                    } else {
                        if (fabsf(e->vx) < 1.0f) e->vx = e->facing * 2.4f;
                        e->facing = (e->vx >= 0) ? 1 : -1;
                    }
                } else if (e->state == 1) {
                    e->vx = 0;
                    if (e->timer <= 0) {
                        e->state = 2; e->timer = 0.70f;
                        e->vx = e->facing * 8.8f; e->vy = 13.5f;
                        if (g_bugCryCd <= 0.0f) { ss_audio_sfx((i & 1) ? "bug_cry2" : "bug_cry1"); g_bugCryCd = 1.4f; }
                        else ss_audio_sfx("jump");
                    }
                } else {
                    if (onFloor && e->vy <= 0 && e->timer < 0.55f) { e->state = 0; e->timer = 0.90f; e->vx = 0; }
                }
            } else if (e->aiStyle == AI_CRAWL_WARRIOR) {
                if (e->state == 0) {
                    if (fabsf(dx) < 5.2f && fabsf(dy) < 2.6f && onFloor && e->timer <= 0) {
                        e->state = 1; e->timer = 0.38f; e->vx = 0; e->facing = (dx >= 0) ? 1 : -1;
                    } else if (fabsf(dx) < 10.0f && fabsf(dy) < 3.0f) {
                        e->facing = (dx >= 0) ? 1 : -1;
                        e->vx = e->facing * 4.0f;
                    } else {
                        if (fabsf(e->vx) < 1.0f) e->vx = e->facing * 2.4f;
                        e->facing = (e->vx >= 0) ? 1 : -1;
                    }
                } else if (e->state == 1) {
                    e->vx = 0;
                    if (e->timer <= 0) {
                        e->state = 2; e->timer = 0.28f;
                        e->vx = e->facing * 14.5f;
                        ss_audio_sfx("sfx_e_spike");
                        burst_parts(e->x + e->facing * 0.8f, e->y + 0.4f, 6, 5.5f, 0.22f, 2.2f, 0.0f, 255, 240, 210);
                    }
                } else if (e->state == 2) {
                    if (e->timer <= 0) { e->state = 3; e->timer = 0.65f; e->vx = 0; }
                } else {
                    e->vx *= expf(-8.0f * dt);
                    if (e->timer <= 0) { e->state = 0; e->timer = 0.45f; }
                }
            } else if (e->aiStyle == AI_CRAWL_RANGED) {
                if (fabsf(dx) < 10.5f && fabsf(dy) < 4.0f) {
                    e->facing = (dx >= 0) ? 1 : -1;
                    if (e->state == 0) {
                        e->vx = (fabsf(dx) < 4.5f) ? (-e->facing * 3.0f) : 0.0f;
                        if (e->timer <= 0) { e->state = 1; e->timer = 0.42f; e->vx = 0; }
                    } else {
                        e->vx = 0;
                        if (e->timer <= 0) {
                            float dd = dist > 0.4f ? dist : 1.0f;
                            spawn_eshot(e->x + e->facing * 0.6f, e->y + 0.5f, (dx / dd) * 10.5f, 5.2f, 16.0f);
                            ss_audio_sfx("sfx_e_spit");
                            e->state = 0; e->timer = 1.60f;
                        }
                    }
                } else {
                    e->state = 0;
                    if (fabsf(e->vx) < 1.0f) e->vx = e->facing * 2.2f;
                    e->facing = (e->vx >= 0) ? 1 : -1;
                }
            } else if (e->aiStyle == AI_CRAWL_ROLLER) {
                /* Authentic Bone Thumper / Bone Roller / Bone Goomba Large rolling-charge FSM */
                bool isThumper = (strstr(e->name, "Thumper") != NULL);
                if (e->state == 0) {
                    if (fabsf(dx) < 10.5f && fabsf(dy) < 3.5f && onFloor && e->timer <= 0) {
                        e->state = 1; e->timer = 0.40f; e->vx = 0.0f; e->facing = (dx >= 0) ? 1 : -1;
                    } else {
                        if (fabsf(e->vx) < 0.8f) e->vx = e->facing * 2.0f;
                        e->vx = (e->vx >= 0) ? 2.0f : -2.0f;
                        e->facing = (e->vx >= 0) ? 1 : -1;
                    }
                } else if (e->state == 1) {
                    e->vx = 0.0f;
                    e->facing = (dx >= 0) ? 1 : -1;
                    e->x += sinf(e->animT * 50.0f) * 0.04f;
                    if (e->timer <= 0) {
                        e->state = 2; e->timer = 0.85f;
                        e->vx = e->facing * (isThumper ? 13.5f : 15.0f);
                        ss_audio_sfx("sfx_e_charge");
                        burst_parts(e->x - e->facing * 0.6f, e->y - 0.1f, 8, 6.0f, 0.28f, 2.4f, 6.0f, 215, 208, 190);
                    }
                } else if (e->state == 2) {
                    if (e->timer <= 0) {
                        e->state = 3; e->timer = 0.72f; e->vx = 0.0f;
                        if (e->contactDmg >= 2) {
                            g_shakeT = fmaxf(g_shakeT, 0.16f);
                            ss_audio_sfx("land");
                            burst_parts(e->x, e->y - 0.2f, 10, 6.5f, 0.34f, 2.6f, 8.0f, 210, 202, 182);
                        }
                    }
                } else {
                    e->vx *= expf(-9.0f * dt);
                    if (e->timer <= 0) { e->state = 0; e->timer = 0.45f; }
                }
            } else {
                if (fabsf(dx) < 6.5f && fabsf(dy) < 2.2f) {
                    float dir = (dx >= 0) ? 1.0f : -1.0f;
                    e->vx = dir * 4.8f;
                    e->facing = (int)dir;
                } else {
                    if (fabsf(e->vx) < 1.0f) e->vx = e->facing * 2.6f;
                    e->vx = (e->vx >= 0) ? 2.6f : -2.6f;
                    e->facing = (e->vx >= 0) ? 1 : -1;
                }
            }
            if (e->facing != oldF) { e->turnT = 0.25f; e->animT = 0; }
            if (dist < 9.5f && !e->aggro && g_bugCryCd <= 0.0f) {
                e->aggro = true;
                ss_audio_sfx(bug_cry_for_enemy(e, i));
                g_bugCryCd = 1.25f;
            } else if (dist > 16.0f) {
                e->aggro = false;
            }
            if (fabsf(e->vx) > 0.05f) {
                float nx = e->x + e->vx * dt;
                int aheadX = (int)floorf(nx + (e->vx >= 0 ? 0.55f : -0.55f));
                bool wallAhead = room_solid(&R, aheadX, curY);
                bool cliffAhead = onFloor && (e->aiStyle != AI_CRAWL_HOPPER || e->state == 0) && !room_solid(&R, aheadX, (int)floorf(e->y - 0.85f));
                /* Respect NPC safe zones (matching PC Mapper/NPC Enemy Range) so enemies never pile on top of NPCs! */
                bool npcZoneAhead = false;
                for (int ni = 0; ni < NUM_NPCS; ni++) {
                    if (npc_is_visible(ni) && fabsf(nx - g_npcState[ni].x) < 5.2f && fabsf(e->y - NPCS[ni].y) < 4.5f) {
                        if ((e->vx < 0 && nx < e->x && e->x >= g_npcState[ni].x) ||
                            (e->vx > 0 && nx > e->x && e->x <= g_npcState[ni].x) ||
                            fabsf(nx - g_npcState[ni].x) < fabsf(e->x - g_npcState[ni].x)) {
                            npcZoneAhead = true;
                            break;
                        }
                    }
                }
                if (wallAhead || cliffAhead || npcZoneAhead || nx < e->minX || nx > e->maxX) {
                    if (e->aiStyle == AI_CRAWL_ROLLER && e->state == 2) {
                        e->state = 3; e->timer = 0.72f; e->vx = 0.0f;
                        if (e->contactDmg >= 2) {
                            g_shakeT = fmaxf(g_shakeT, 0.16f);
                            ss_audio_sfx("land");
                            burst_parts(e->x, e->y - 0.2f, 10, 6.5f, 0.34f, 2.6f, 8.0f, 210, 202, 182);
                        }
                    } else {
                        e->vx = -e->vx;
                        if (e->state == 0) e->facing = -e->facing;
                        e->turnT = 0.25f; e->animT = 0;
                    }
                } else {
                    e->x = nx;
                }
            }
        } else if (e->kind == EK_BOSS) {
            // Authentic Silksong Boss multi-phase state machine (matched to Mossbone Mother 68-state PlayMakerFSM!):
            // states: 6=dormant, 4=roar intro, 0=hover/choose, 1=swoop antic, 2=swoop dive, 3=recover, 5=stun,
            //         7=ceiling slam fly-up, 8=ceiling slam impact + stalactite rocks / mossgrub summon!
            float phMul = (e->bossPhase == 3) ? 1.38f : (e->bossPhase == 2 ? 1.18f : 1.0f);
            float swoopSpd = (!strcmp(R.id, "tut_03")) ? 18.0f : (16.0f + (float)(e->bossType % 4) * 2.0f);
            bool groundedBoss = boss_is_grounded(e);
            float floorY = e->baseY;
            float swoopY = groundedBoss ? (floorY + 0.55f) : (floorY + 2.35f); // Official tut_03 Swoop Height = 18.19 (floor 15.8 + 2.39)
            float ceilY  = floorY + 8.0f;  // Official tut_03 Max Height = 23.8 (floor 15.8 + 8.0)
            float hoverY = fminf(e->homeY, floorY + 5.6f);
            if (hoverY < floorY + 3.0f) hoverY = floorY + 4.0f;
            float restY = groundedBoss ? (floorY + 0.55f) : hoverY;
            if (e->state == 6) {
                bool inArena = (P.x >= e->minX - 1.5f && P.x <= e->maxX + 1.5f && fabsf(P.y - floorY) < 7.5f);
#ifdef __HOST__
                if (g_hostTargetBoss) inArena = true;
#endif
                if (inArena) {
                    e->state = 4;
                    e->timer = 1.60f;
                    e->aggro = true;
                    g_arenaLocked = true;
                    g_arenaMinX = (!strcmp(R.id, "tut_03")) ? 44.10f : (e->minX - 1.0f);
                    g_arenaMaxX = (!strcmp(R.id, "tut_03")) ? 69.98f : (e->maxX + 1.0f);
                    g_arenaFloorY = floorY;
                    g_shakeT = 0.65f;
                    ss_audio_sfx("roar");
                    play_bgm_if_exists("romfs:/audio/bgm_boss.ogg", true, 0.58f, "romfs:/audio/bgm_battle.ogg");
                    snprintf(g_bossTitleName, sizeof g_bossTitleName, "%s", boss_display_name(e->name, R.id));
                    g_bossTitleT = 2.8f;
                    g_bossIntroT = 1.60f;
                    g_bossFocusX = e->x; g_bossFocusY = e->y;
                    P.vx = 0; P.facing = (e->x >= P.x) ? 1 : -1;
                    burst_parts(e->x, e->y, 24, 14.0f, 0.55f, 3.2f, 0.0f, 245, 255, 235);
                    vfx_spawn("roar_", 4, e->x, e->y + 1.2f, 0.58f, 0.75f, 1.90f, false, true);
#ifdef __HOST__
                    HMET.bossRoars++;
                    if (HMET.bossPhaseMax < 1) HMET.bossPhaseMax = 1;
#endif
                }
                continue;
            }
            e->timer -= dt;
            if (e->state == 4) { // Roar intro cutscene
                e->facing = (dx >= 0) ? 1 : -1;
                e->y += (restY - e->y) * dt * (groundedBoss ? 6.0f : 2.5f);
                if (e->timer > 0.25f) {
                    g_shakeT = 0.12f;
                    if (((int)(e->timer * 30.0f) & 3) == 0)
                        burst_parts(e->x, e->y, 6, 12.0f, 0.35f, 2.8f, 0.0f, 235, 250, 220);
                    if (((int)(e->timer * 10.0f) & 3) == 0)
                        vfx_spawn("roar_", 4, e->x, e->y + 1.2f, 0.42f, 0.65f, 1.65f, false, true);
                }
                if (e->timer <= 0) { e->state = 0; e->timer = 0.90f / phMul; }
            } else if (e->state == 5) { // Stunned on arena floor
                e->y += ((groundedBoss ? (floorY + 0.55f) : (floorY + 1.0f)) - e->y) * dt * 6.0f;
                if (e->timer <= 0) { e->state = 3; e->timer = 0.55f / phMul; }
            } else if (e->state == 0) { // Hover / Ground Idle & Move Choice
                float ny = groundedBoss
                    ? (e->y + (restY - e->y) * dt * 6.0f)
                    : (e->y + (restY - e->y) * dt * 2.8f + sinf(e->animT * 3.5f * phMul) * 0.04f);
                if (!room_solid(&R, (int)floorf(e->x), (int)floorf(ny))) e->y = ny;
                e->facing = (dx >= 0) ? 1 : -1;
                if (e->timer <= 0) {
                    g_bossMoveCycle++;
                    if (e->bossType == 0 && (g_bossMoveCycle % 2 == 0)) {
                        e->state = 7; e->timer = 0.75f / phMul; e->vx = 0; e->vy = 0;
                    } else {
                        e->state = 1; e->timer = 0.48f / phMul; e->vx = 0; e->vy = 0;
                    }
                }
            } else if (e->state == 1) { // Swoop / Dash Antic
                e->facing = (dx >= 0) ? 1 : -1;
                if (groundedBoss) {
                    e->x += sinf(e->animT * 32.0f) * 0.06f;
                    e->y = floorY + 0.55f;
                } else {
                    float ny = e->y + sinf(e->animT * 32.0f) * 0.12f;
                    if (!room_solid(&R, (int)floorf(e->x), (int)floorf(ny))) e->y = ny;
                }
                if (e->timer <= 0) {
                    e->state = 2; e->timer = 1.35f / phMul;
                    float dir = (dx >= 0) ? 1.0f : -1.0f;
                    e->vx = dir * swoopSpd * phMul;
                    if (groundedBoss) {
                        e->vy = 0.0f;
                    } else {
                        e->vy = (swoopY - e->y) * (3.2f * phMul);
                        if (e->vy > -7.0f && e->y > swoopY + 0.6f) e->vy = -10.5f * phMul;
                    }
                    ss_audio_sfx("sfx_e_dive");
                }
            } else if (e->state == 2) { // Swoop Dive / Ground Charge Dash
                float nx = e->x + e->vx * dt;
                float ny = e->y;
                if (groundedBoss) {
                    e->vy = 0.0f;
                    ny = floorY + 0.55f;
                } else {
                    if (e->y <= swoopY + 0.35f) e->vy = (swoopY - e->y) * 6.5f;
                    ny = e->y + e->vy * dt;
                    if (ny < floorY + 1.0f) ny = floorY + 1.0f;
                    if (ny > ceilY) ny = ceilY;
                }
                bool hitW = (nx <= e->minX || nx >= e->maxX || room_solid(&R, (int)floorf(nx), (int)floorf(e->y)));
                if (!hitW) e->x = nx;
                if (!room_solid(&R, (int)floorf(e->x), (int)floorf(ny))) e->y = ny;
                if (hitW || e->timer <= 0) {
                    e->vx = 0; e->vy = 0; e->state = 3; e->timer = 0.75f / phMul;
                    g_shakeT = 0.20f;
                    ss_audio_sfx("land");
                }
            } else if (e->state == 7) { // Ceiling Slam: Fly Up to Max Height (23.8)
                e->facing = (dx >= 0) ? 1 : -1;
                float ny = e->y + (ceilY - e->y) * dt * 6.5f;
                if (!room_solid(&R, (int)floorf(e->x), (int)floorf(ny))) e->y = ny;
                if (e->timer <= 0 || fabsf(ceilY - e->y) < 0.6f) {
                    e->state = 8; e->timer = 0.65f / phMul;
                    g_shakeT = 0.45f;
                    ss_audio_sfx("land");
                    burst_parts(e->x, ceilY + 0.5f, 20, 11.0f, 0.50f, 3.0f, 12.0f, 185, 205, 165);
                    if ((g_bossMoveCycle / 3) % 2 == 1) {
                        spawn_boss_rock(e->minX + 3.5f + frand01() * 3.0f, ceilY, floorY, 0.45f);
                        spawn_boss_rock(e->homeX + (frand01() - 0.5f) * 4.0f, ceilY, floorY, 0.58f);
                        spawn_boss_rock(e->maxX - 3.5f - frand01() * 3.0f, ceilY, floorY, 0.70f);
                    } else {
                        spawn_boss_crawler(e->homeX + (dx >= 0 ? -5.0f : 5.0f), ceilY - 0.5f, e->minX, e->maxX);
                        spawn_boss_rock(P.x, ceilY, floorY, 0.50f);
                    }
                }
            } else if (e->state == 8) { // Ceiling Slam Recover
                if (e->timer <= 0) { e->state = 3; e->timer = 0.65f / phMul; }
            } else { // State 3: Swoop/Slam/Charge Recover
                float recY = groundedBoss ? (floorY + 0.55f) : ((e->timer > 0.35f) ? (floorY + 2.6f) : hoverY);
                float ny = e->y + (recY - e->y) * dt * (groundedBoss ? 6.0f : 3.5f);
                if (!room_solid(&R, (int)floorf(e->x), (int)floorf(ny))) e->y = ny;
                if (e->timer <= 0) { e->state = 0; e->timer = 0.85f / phMul; }
            }
            /* Hard arena containment clamp so bosses can NEVER escape the battle gates */
            {
                float bMinX = g_arenaLocked ? (g_arenaMinX + 1.25f) : e->minX;
                float bMaxX = g_arenaLocked ? (g_arenaMaxX - 1.25f) : e->maxX;
                float minY  = groundedBoss ? (floorY + 0.55f) : (floorY + 1.0f);
                if (e->x < bMinX) { e->x = bMinX; e->vx = fabsf(e->vx) * 0.65f + 4.5f; e->facing = 1; }
                if (e->x > bMaxX) { e->x = bMaxX; e->vx = -(fabsf(e->vx) * 0.65f + 4.5f); e->facing = -1; }
                if (e->y < minY)  { e->y = minY; if (e->vy < 0) e->vy = 0; }
                if (e->y > ceilY) { e->y = ceilY; if (e->vy > 0) e->vy = 0; }
            }
        }

        // Harpoon Dash (Clawline) or Sharpdart piercing contact hit
        if ((P.harpoonT > 0 || P.silkDashT > 0) && e->life == ES_ALIVE && e->lastSwing != P.swingId) {
            float hr = (e->kind == EK_BOSS) ? 2.8f : 1.5f;
            if (fabsf(e->x - P.x) < hr && fabsf(e->y - (P.y + 0.9f)) < hr) {
                e->lastSwing = P.swingId;
                bool isSilk = (P.silkDashT > 0);
                int dmg = isSilk ? (int)roundf(16.0f * CRESTS[g_crest].skillMul)
                                 : (int)roundf((float)P.nailDamage * CRESTS[g_crest].dmgMul * 1.5f);
                damage_enemy(e, dmg, isSilk, P.facing * 12.0f, 4.0f);
            }
        }

        // Generous directional needle slash hitbox
        if (slashing && e->life == ES_ALIVE && e->lastSwing != P.swingId) {
            bool hit = false;
            float er = (e->kind == EK_BOSS) ? 2.5f : 1.15f;
            float ex = e->x - P.x, ey = e->y - (P.y + 0.9f);
            if (isUp) hit = (fabsf(ex) < 1.9f + er * 0.5f) && (ey > -0.4f && ey < 3.8f + er * 0.5f);
            else if (isDown) hit = (fabsf(ex) < 1.9f + er * 0.5f) && (ey < 0.6f && ey > -3.4f - er * 0.5f);
            else {
                float fwd = ex * P.facing;
                hit = (fwd > -0.4f && fwd < 3.6f + er * 0.5f) && (fabsf(ey) < 1.8f + er * 0.5f);
            }
            if (hit) {
                e->lastSwing = P.swingId;
                float mult = CRESTS[g_crest].dmgMul * (P.nextSlashCharged ? 2.5f : 1.0f);
                int dmg = (int)roundf((float)P.nailDamage * mult);
                if (dmg < 1) dmg = 1;
                float kbX = (isUp || isDown) ? (ex >= 0 ? 4.0f : -4.0f) : (P.facing * 12.0f);
                float kbY = isUp ? 9.0f : (isDown ? -4.0f : 3.5f);
                damage_enemy(e, dmg, false, kbX, kbY);
                if (isDown) {
                    P.vy = SS_DOWNSPIKE_REBOUND;
                    P.jumping = false;
                    P.airJumps = (P.hasDoubleJump ? 1 : 0) + CRESTS[g_crest].extraJumps;
                    P.dashCd = 0.05f;
                } else if (!isUp) {
                    P.recoilT = 0.11f;
                    P.recoilVx = -P.facing * SS_RECOIL_HOR_VEL;
                }
            }
        }

        // Player contact damage
        float cr = (e->kind == EK_BOSS) ? 2.0f : 0.90f;
        if (e->life == ES_ALIVE && !P.dying && P.invulnT <= 0 && P.dashT <= 0 && P.silkDashT <= 0 &&
#ifdef __HOST__
            !g_hostGodMode &&
#endif
            fabsf(P.x - e->x) < cr && fabsf((P.y + 0.8f) - e->y) < cr) {
            int cd = (e->contactDmg > 0) ? e->contactDmg : 1;
            P.hp -= cd;
            if (g_specialCharms & (1u << 0)) {
                P.silk += 1; if (P.silk > P.silkMax) P.silk = P.silkMax; /* Druid's Eye */
            }
            if (g_courierHp > 0) {
                g_courierHp--;
                if (g_courierHp <= 0) {
                    g_questsAccepted &= ~(1u << 9);
                    trigger_quest_banner(3, (g_lang == LANG_ZH) ? "易碎包裹已损毁！" : "Parcel Destroyed!",
                                         (g_lang == LANG_ZH) ? "可返回钟心镇祈愿墙重新接取" : "Re-accept at Bellhart Wish Wall");
                }
            }
            P.bindT = 0;
            P.invulnT = 1.0f;
            P.bindT = 0.0f; // Taking damage interrupts Bind healing!
            P.recoilT = 0.20f;
            P.recoilVx = (P.x < e->x ? -1 : 1) * 10.5f;
            P.vy = 10.0f;
            g_hitstopT = 0.08f;
            g_shakeT = 0.20f;
            ss_audio_sfx("hurt");
            hornet_hurt_cry();
            if (P.hp <= 0) {
                P.dying = true; P.deathT = 1.15f;
                P.vx = 0; P.vy = 0;
                play_anim("Death", true);
                vfx_spawn("death_fx_", 4, P.x, P.y + 0.6f, 0.65f, 0.85f, 1.55f, false, true);
                ss_audio_sfx("hero_die");
            }
        }
    }
    // Update enemy projectiles (needle-deflectable!)
    for (int i = 0; i < MAX_ESHOTS; i++) {
        EnemyShot *s = &g_eshots[i];
        if (!s->active) continue;
        s->life -= dt;
        s->vy -= s->grav * dt;
        s->x += s->vx * dt;
        s->y += s->vy * dt;
        if (s->life <= 0 || room_solid(&R, (int)floorf(s->x), (int)floorf(s->y))) {
            s->active = false;
            burst_parts(s->x, s->y, 6, 5.0f, 0.25f, 2.0f, 6.0f, 255, 195, 130);
            continue;
        }
        if (slashing && fabsf(s->x - (P.x + P.facing * 1.4f)) < 2.2f && fabsf(s->y - (P.y + 0.9f)) < 1.8f) {
            s->active = false;
            ss_audio_sfx("sfx_parry");
            burst_parts(s->x, s->y, 8, 7.0f, 0.28f, 2.2f, 2.0f, 255, 250, 230);
            continue;
        }
        if (!P.dying && P.invulnT <= 0 && fabsf(s->x - P.x) < 0.85f && fabsf(s->y - (P.y + 0.9f)) < 1.0f) {
            P.hp--; P.invulnT = 1.25f; P.bindT = 0; g_shakeT = 0.18f;
            ss_audio_sfx("hurt");
            hornet_hurt_cry();
            if (P.hp <= 0) { P.hp = 0; P.dying = true; P.deathT = 1.1f; }
            s->active = false;
            burst_parts(s->x, s->y, 8, 6.0f, 0.30f, 2.2f, 6.0f, 255, 175, 110);
        }
    }
    // Update falling Mossbone Stalactite rocks from Boss Ceiling Slam
    for (int i = 0; i < MAX_BOSS_ROCKS; i++) {
        BossRock *rk = &g_bossRocks[i];
        if (!rk->active) continue;
        if (rk->anticT > 0) {
            rk->anticT -= dt;
            if (((int)(rk->anticT * 25.0f) & 1) == 0)
                spawn_part(rk->x + (frand01() - 0.5f) * 0.8f, rk->y, 0.0f, -3.5f, 0.25f, 2.2f, 8.0f, 195, 210, 175, 210, false);
        } else {
            rk->vy -= 34.0f * dt;
            rk->y += rk->vy * dt;
            if (!P.dying && P.invulnT <= 0 && fabsf(P.x - rk->x) < 1.0f && fabsf((P.y + 0.9f) - rk->y) < 1.1f) {
                P.hp--; P.invulnT = 1.25f; P.bindT = 0; g_shakeT = 0.22f;
                ss_audio_sfx("hurt");
                if (P.hp <= 0) { P.hp = 0; P.dying = true; P.deathT = 1.1f; }
                rk->active = false;
                burst_parts(rk->x, rk->y, 12, 8.0f, 0.35f, 2.6f, 12.0f, 170, 185, 155);
            } else if (rk->y <= rk->floorY + 0.4f) {
                rk->active = false;
                ss_audio_sfx("land");
                burst_parts(rk->x, rk->floorY + 0.4f, 14, 7.5f, 0.38f, 2.6f, 14.0f, 165, 180, 150);
            }
        }
    }
}

static void player_step_anim(float dt);

static void player_step_50hz(float move, bool jumpHeld, bool jumpPressed, bool dashPressed, bool slashPressed, bool slashHeld, bool skillPressed, bool abilityPressed, bool upHeld, bool downHeld) {
    // Official 3-phase Hornet pickup animation (Collect Normal 1/2/3 or Collect Stand 1/2/3)
    if (g_pickupIdx >= 0) {
        if (P.dying || P.invulnT > 1.15f) {
            g_pickupIdx = -1; g_pickupPhase = 0; g_pickupT = 0.0f;
            play_anim("Idle", true);
        } else {
            P.vx = 0;
            if (!P.onGround) {
                P.vy -= SS_GRAVITY * FIXED_DT;
                float ny = P.y + P.vy * FIXED_DT;
                if (room_solid(&R, (int)floorf(P.x), (int)floorf(ny))) { P.vy = 0; P.onGround = true; }
                else P.y = ny;
            } else {
                P.vy = 0;
            }
            player_step_anim(FIXED_DT);
            g_pickupT -= FIXED_DT;
            if (g_pickupPhase == 1 && g_pickupT <= 0.0f) {
                int pi = g_pickupIdx;
                if (pi >= 0 && pi < R.npickups && !R.pickups[pi].collected) {
                    R.pickups[pi].collected = true;
                    pickup_mark_collected(R.id, R.pickups[pi].kind, R.pickups[pi].x, R.pickups[pi].y);
                    unlock_pickup_kind(R.pickups[pi].kind);
                    spawn_wave_fx(P.x, P.y + (g_pickupAnim ? 1.0f : 0.35f), 1.5f);
                    ss_audio_sfx("bind");
                    burst_parts(R.pickups[pi].x, R.pickups[pi].y + 0.5f, 18, 6.0f, 0.50f, 2.8f, -2.0f, 255, 250, 235);
#ifdef __HOST__
                    HMET.pickupsCollected++;
#endif
                }
                g_pickupPhase = 2; g_pickupT = 0.42f;
                play_anim(g_pickupAnim ? "Collect Stand 2" : "Collect Normal 2", false);
            } else if (g_pickupPhase == 2 && g_pickupT <= 0.0f) {
                g_pickupPhase = 3; g_pickupT = 0.32f;
                play_anim(g_pickupAnim ? "Collect Stand 3" : "Collect Normal 3", false);
            } else if (g_pickupPhase == 3 && g_pickupT <= 0.0f) {
                g_pickupIdx = -1; g_pickupPhase = 0;
                play_anim("Idle", true);
            }
            return;
        }
    }
    float speedMul = CRESTS[g_crest].speedMul * ((g_specialCharms & (1u << 3)) ? 1.15f : 1.0f);
    float jumpMul = CRESTS[g_crest].jumpMul;
    float dashCdMul = CRESTS[g_crest].dashCdMul;
    int maxAirJumps = (P.hasDoubleJump ? 1 : 0) + CRESTS[g_crest].extraJumps;
    bool canFloat = P.hasBrolly;
    bool canDash  = P.hasDash;
    for (int i = 0; i < NUM_TOOLS; i++) {
        if (!TOOLS[i].equipped) continue;
        speedMul += TOOLS[i].speedAdd; jumpMul += TOOLS[i].jumpAdd;
        dashCdMul *= TOOLS[i].dashCdMul; maxAirJumps += TOOLS[i].extraJumps;
        canFloat |= TOOLS[i].floatCloak;
        if (i == 2) canDash = true;
    }
    P.maxHp = PD_INIT_MAX_HEALTH + P.bonusMaxHp + (TOOLS[3].equipped ? 2 : 0);
    if (P.hp > P.maxHp) P.hp = P.maxHp;

    /* Quickening / Sprint (official 11.5 u/s after holding run >= 0.35s) */
    if (P.hasSprint && (P.onGround || P.coyoteT > 0.0f) && fabsf(move) > 0.5f && P.dashT <= 0) {
        P.sprintT += FIXED_DT;
        if (P.sprintT >= 0.35f && ((int)(g_uiClock * 16.0f) & 3) == 0)
            vfx_spawn("sprint_wind", 1, P.x - P.facing * 0.9f, P.y + 0.85f, 0.22f, 0.58f, 0.95f, P.facing < 0, true);
    } else {
        P.sprintT = 0.0f;
    }
    float baseRun = (P.hasSprint && P.sprintT >= 0.35f) ? SS_QUICKENING_RUN_SPEED : SS_RUN_SPEED;
    if (P.inWater) speedMul *= 0.72f * CRESTS[g_crest].waterSpeedMul;
    if (g_weakT > 0.0f) { speedMul *= 0.46f; jumpMul *= 0.58f; }
    P.effRun = baseRun * speedMul;
    P.effJump = SS_JUMP_SPEED * jumpMul;
    P.effDashCd = SS_DASH_COOLDOWN * dashCdMul;

    if (P.dashCd > 0) P.dashCd -= FIXED_DT;
    if (P.slashT > 0) P.slashT -= FIXED_DT;
    if (P.turnT > 0) P.turnT -= FIXED_DT;
    if (P.landT > 0) P.landT -= FIXED_DT;
    if (P.invulnT > 0) P.invulnT -= FIXED_DT;
    if (P.recoilT > 0) P.recoilT -= FIXED_DT;
    if (P.wallClingCd > 0) P.wallClingCd -= FIXED_DT;
    if (P.needolinT > 0) P.needolinT -= FIXED_DT;
    if (P.dashQueue > 0) P.dashQueue--;
    if (dashPressed) P.dashQueue = SS_DASH_QUEUE_STEPS;
    if (P.jumpQueue > 0) P.jumpQueue--;
    if (jumpPressed) P.jumpQueue = 5; // exact hk3ds JUMP_QUEUE_STEPS = 5!

    if (P.dying) {
        P.vx = 0; P.vy = 0;
        P.deathT -= FIXED_DT;
        if (P.deathT <= 0) {
#ifdef __HOST__
            HMET.deaths++;
#endif
            if (g_steelSoul) {
                /* Authentic Steel Soul Permadeath: wipe save slot and return to Title Screen */
                save_delete_slot(g_saveSlot);
                g_steelSoul = false;
                g_mode = GM_TITLE;
                snprintf(g_shopMsg, sizeof g_shopMsg, "%s", (g_lang == LANG_ZH) ? "钢铁之魂陨落 · 存档已碎裂" : "Steel Soul Lost · Save Shattered");
                g_shopMsgT = 4.0f;
                return;
            }
            // Authentic Silksong Death Silk Cocoon: drop Rosaries into a floating Silk Cocoon at death spot!
            g_cocoonActive = true;
            snprintf(g_cocoonRoom, sizeof g_cocoonRoom, "%s", R.id);
            g_cocoonX = P.x;
            g_cocoonY = P.y + 1.4f;
            g_cocoonRosaries = P.rosaries;
            P.rosaries = 0;
            // Respawn at the LAST RESTED BENCH playing official Respawn Wake, THEN save cleanly (never save hp=0!)
            enter_room(g_benchRoom, g_benchX, g_benchY, false);
            player_reset(g_benchX, g_benchY);
            save_bench_store(NULL, 0, 0);
            play_anim("Respawn Wake", true);
            g_fadeT = 0.35f;
        }
        return;
    }

    if (P.bindCd > 0) P.bindCd -= FIXED_DT;
    if (P.bindT > 0) {
        P.vx = 0; P.vy = 0;
        P.bindT -= FIXED_DT;
        // Swirling inward white silk threads during Bind charge animation
        if (((int)(P.bindT * 50.0f) & 1) == 0) {
            float ang = g_uiClock * 11.0f + frand01() * 3.14f;
            float r = 1.6f + frand01() * 1.4f;
            float px = P.x + cosf(ang) * r, py = P.y + 1.0f + sinf(ang) * r;
            spawn_part(px, py, (P.x - px) * 5.2f, (P.y + 1.0f - py) * 5.2f, 0.24f, 2.5f, 0.0f, 255, 253, 245, 245, false);
        }
        if (P.bindT <= 0) {
            P.bindT = 0;
            P.hp += 3; // Authentic Silksong Bind: heals 3 masks in one burst for 9 Silk!
            if (P.hp > P.maxHp) P.hp = P.maxHp;
            P.silk = (P.silk >= PD_INIT_BIND_SILK_COST) ? (P.silk - PD_INIT_BIND_SILK_COST) : 0;
            P.bindCd = 1.20f; // Post-Bind cooldown so healing cannot be spammed!
            play_anim("BindBurst Ground", true);
            burst_parts(P.x, P.y + 1.0f, 18, 7.5f, 0.38f, 3.0f, -2.0f, 255, 254, 248);
            vfx_spawn("pblast_", 4, P.x, P.y + 1.0f, 0.45f, 0.50f, 1.35f, false, true);
            ss_audio_sfx("bind");
#ifdef __HOST__
            HMET.binds++;
#endif
        }
        return;
    }

    if (P.hardLanding) {
        P.vx = 0;
        if (P.landT <= 0) P.hardLanding = false;
        return;
    }

    if (move != 0 && P.dashT <= 0) {
        int nf = (move > 0) ? 1 : -1;
        if (nf != P.facing) {
            P.facing = nf;
            if (P.onGround && P.slashT <= 0) { P.turnT = 0.14f; play_anim("Turn", true); }
        }
    }

    if (canDash && P.dashQueue > 0 && P.dashCd <= 0 && P.dashT <= 0) {
        P.dashQueue = 0;
        P.dashT = P.onGround ? SS_DASH_TIME : SS_AIR_DASH_TIME;
        P.dashCd = P.effDashCd;
        P.jumping = false; P.turnT = 0;
        P.vx = P.facing * SS_DASH_SPEED;
        P.vy = 0;
        play_anim("Dash", true);
        vfx_spawn("dash_", 3, P.x, P.y + 0.9f, 0.24f, 0.72f, 1.12f, P.facing < 0, true);
        vfx_spawn("dust_puff", 1, P.x, P.y + 0.2f, 0.30f, 0.55f, 1.05f, false, false);
        ss_audio_sfx("dash");
        if (g_hornetVoiceCd <= 0.0f && ((g_hornetVoiceIdx & 3) == 0)) hornet_battle_cry(false);
#ifdef __HOST__
        HMET.dashes++;
#endif
    }

    /* Silk Skill cast (KEY_X) */
    if (skillPressed && P.dashT <= 0 && P.harpoonT <= 0 && P.silkDashT <= 0) {
        cast_silk_skill();
    }

    /* Core Special Abilities (KEY_L): UP+L = Silk Soar (SuperJump), DOWN+L = Needolin, L = Clawline (HarpoonDash) */
    if (abilityPressed && P.dashT <= 0 && P.harpoonT <= 0 && P.silkDashT <= 0) {
        if (upHeld && P.hasSuperJump && P.onGround) {
            P.vy = 28.0f; P.onGround = false; P.jumping = false;
            play_anim("Airborne", true);
            vfx_spawn("wings_", 4, P.x, P.y + 0.6f, 0.38f, 0.90f, 1.45f, false, true);
            vfx_spawn("sjump_", 3, P.x, P.y + 1.0f, 0.42f, 0.85f, 1.55f, false, true);
            ss_audio_sfx("jump");
            hornet_battle_cry(true);
            burst_parts(P.x, P.y + 0.2f, 16, 7.0f, 0.40f, 2.8f, 4.0f, 255, 250, 240);
#ifdef __HOST__
            HMET.superJumps++;
#endif
        } else if (downHeld && P.hasNeedolin && P.onGround) {
            P.needolinT = 0.60f;
            ss_audio_sfx("needolin");
            vfx_spawn("dream_", 4, P.x, P.y + 1.0f, 0.50f, 0.80f, 1.45f, false, true);
            vfx_spawn("rping_", 3, P.x, P.y + 1.1f, 0.45f, 0.70f, 1.35f, false, true);
            vfx_spawn("dream_wisp", 1, P.x, P.y + 1.5f, 0.65f, 0.60f, 1.10f, false, true);
            burst_parts(P.x, P.y + 1.2f, 14, 4.0f, 0.55f, 2.5f, -3.0f, 245, 235, 255);
#ifdef __HOST__
            HMET.needolinPlays++;
#endif
        } else if (P.hasHarpoonDash) {
            P.harpoonT = 0.16f;
            P.swingId++;
            P.vx = P.facing * 30.0f; P.vy = 0.0f;
            play_anim("Dash", true);
            vfx_spawn("flash_", 3, P.x + P.facing * 1.2f, P.y + 1.0f, 0.24f, 0.80f, 1.25f, P.facing < 0, true);
            ss_audio_sfx("dash");
            hornet_battle_cry(true);
#ifdef __HOST__
            HMET.harpoonDashes++;
#endif
        }
    }

    /* Needle Strike (Charge Slash): hold Y >= 0.55s and release */
    bool triggerChargeRelease = false;
    if (P.hasChargeSlash) {
        if (slashHeld) {
            P.chargeT += FIXED_DT;
            if (P.chargeT >= 0.55f && !g_chgRdyPlayed) {
                g_chgRdyPlayed = true;
                ss_audio_sfx("sfx_chg_rdy");
            }
        } else {
            if (P.prevSlashHeld && P.chargeT >= 0.55f) triggerChargeRelease = true;
            P.chargeT = 0.0f;
            g_chgRdyPlayed = false;
        }
    } else {
        P.chargeT = 0.0f;
        g_chgRdyPlayed = false;
    }
    P.prevSlashHeld = slashHeld;

    if ((slashPressed || triggerChargeRelease) && P.slashT <= 0) {
        P.slashT = CRESTS[g_crest].slashDur * (P.fleaBrewT > 0.0f ? 0.72f : 1.0f); P.turnT = 0; P.swingId++;
        P.nextSlashCharged = triggerChargeRelease;
        if (upHeld) play_anim("UpSlash", true);
        else if (downHeld && !P.onGround) play_anim("DownSpike", true);
        else play_anim((P.swingId & 1) ? "Slash" : "SlashAlt", true);
        ss_audio_sfx(triggerChargeRelease ? "sfx_chg_atk" : "slash");
        if (triggerChargeRelease) hornet_battle_cry(true);
        else if ((P.swingId % 3) == 0) hornet_battle_cry(false);
#ifdef __HOST__
        HMET.slashes++;
        if (triggerChargeRelease) HMET.chargeSlashes++;
#endif
        // Cut real grass props within needle reach (respects UpSlash / DownSpike direction)!
        float sx = (upHeld || (downHeld && !P.onGround)) ? P.x : (P.x + P.facing * 1.6f);
        float sy = upHeld ? (P.y + 2.2f) : ((downHeld && !P.onGround) ? (P.y - 1.2f) : (P.y + 0.9f));
        for (int i = 0; i < R.ngrass; i++) {
            if (!R.grass[i].cut && fabsf(R.grass[i].x - sx) < 2.2f && fabsf(R.grass[i].y - sy) < 2.0f) {
                R.grass[i].cut = true;
                burst_parts(R.grass[i].x, R.grass[i].y + 0.5f, 8, 5.5f, 0.42f, 2.4f, 14.0f, 115, 210, 95);
            }
        }
        // Down-slash Spike Pogo Bounce!
        if (downHeld && !P.onGround) {
            float dpx = P.x, dpy = P.y - 0.8f;
            for (int i = 0; i < R.nhazards; i++) {
                HazardBox *hz = &R.hazards[i];
                if (hz->kind == 0 && dpx >= hz->x0 - 0.6f && dpx <= hz->x1 + 0.6f && dpy >= hz->y0 - 0.4f && dpy <= hz->y1 + 1.0f) {
                    P.vy = 17.5f;
                    P.airJumps = maxAirJumps;
                    P.jumping = false;
                    ss_audio_sfx("sfx_parry");
                    burst_parts(dpx, hz->y1 + 0.1f, 10, 6.0f, 0.25f, 2.2f, 10.0f, 255, 252, 235);
                    break;
                }
            }
        }
        // Slash interactive mechanisms: Chests (0), Levers (1), Lost Flea cages (4)
        for (int i = 0; i < R.nmechs; i++) {
            MechObj *m = &R.mechs[i];
            if (m->triggered || (m->kind != 0 && m->kind != 1 && m->kind != 4)) continue;
            if (fabsf(m->x - sx) < 2.6f && fabsf(m->y - sy) < 2.6f) {
                char mk[32]; snprintf(mk, sizeof mk, "mech_%d", m->kind);
                m->hp--;
                ss_audio_sfx("hit");
                burst_parts(m->x, m->y + 0.5f, 10, 5.5f, 0.35f, 2.4f, 8.0f, 255, 235, 165);
                if (m->hp <= 0) {
                    m->triggered = true;
                    pickup_mark_collected(R.id, mk, m->x, m->y);
                    if (m->kind == 0) {
                        spawn_wave_fx(m->x, m->y + 0.5f, 1.6f);
                        for (int k = 0; k < 7; k++) {
                            float vx = (k - 3) * 2.4f + (frand01() - 0.5f) * 1.2f;
                            spawn_drop_val(0, m->x, m->y + 0.5f, vx, 9.5f + (k & 1) * 3.0f, 5);
                        }
                        ss_audio_sfx("sfx_chest");
                        show_col_msg("chest_opened",
                            (g_lang == LANG_ZH) ? "开启宝箱" : (g_lang == LANG_ES ? "Cofre abierto" : "Chest Opened"),
                            "+35");
                        snprintf(g_shopMsg, sizeof g_shopMsg, "%s", (g_lang == LANG_ZH) ? "开启宝箱！+35 念珠" : (g_lang == LANG_ES ? "¡Cofre abierto! +35 rosarios" : "Chest opened! +35 Rosaries"));
                        g_shopMsgT = 2.0f;
                    } else if (m->kind == 1) {
                        int bestB = -1; float bestD = 1e9f;
                        for (int bi = 0; bi < R.nbarriers; bi++) {
                            if (!R.barriers[bi].broken) {
                                float bcx = (R.barriers[bi].x0 + R.barriers[bi].x1) * 0.5f;
                                float bcy = (R.barriers[bi].y0 + R.barriers[bi].y1) * 0.5f;
                                float d = fabsf(bcx - m->x) + fabsf(bcy - m->y);
                                if (d < bestD) { bestD = d; bestB = bi; }
                            }
                        }
                        if (bestB >= 0) R.barriers[bestB].broken = true;
                        ss_audio_sfx("sfx_lever");
                        snprintf(g_shopMsg, sizeof g_shopMsg, "%s", (g_lang == LANG_ZH) ? "机关已触发！" : (g_lang == LANG_ES ? "¡Palanca activada!" : "Lever activated!"));
                        g_shopMsgT = 2.2f;
                    } else if (m->kind == 4) {
                        g_fleasRescued++;
                        spawn_flea_fly(m->x, m->y + 0.4f);
                        spawn_wave_fx(m->x, m->y + 0.4f, 1.4f);
                        for (int k = 0; k < 5; k++)
                            spawn_drop_val(0, m->x, m->y + 0.4f, (k - 2) * 2.8f, 8.5f + (k & 1) * 2.5f, 5);
                        ss_audio_sfx("v_flea_0");
                        char fsub[48]; snprintf(fsub, sizeof fsub, "%d · +25", g_fleasRescued);
                        show_col_msg("flea_0",
                            (g_lang == LANG_ZH) ? "解救了迷路跳蚤" : (g_lang == LANG_ES ? "Pulga rescatada" : "Lost Flea Rescued"),
                            fsub);
                    }
                }
                break;
            }
        }
        // Knock down hanging moss_berry with needle slash -> spawns physical bouncing DROP_MOSSBERRY!
        for (int i = 0; i < R.npickups; i++) {
            if (!R.pickups[i].collected && !strcmp(R.pickups[i].kind, "moss_berry") &&
                ((fabsf(R.pickups[i].x - sx) < 2.8f && fabsf(R.pickups[i].y - sy) < 3.0f) ||
                 (fabsf(R.pickups[i].x - P.x) < 2.0f && fabsf(R.pickups[i].y - (P.y + 1.0f)) < 2.4f))) {
                R.pickups[i].collected = true;
                pickup_mark_collected(R.id, R.pickups[i].kind, R.pickups[i].x, R.pickups[i].y);
                spawn_drop_val(5, R.pickups[i].x, R.pickups[i].y, (frand01() - 0.5f) * 3.0f, 5.5f, 1);
                ss_audio_sfx("hit");
                burst_parts(R.pickups[i].x, R.pickups[i].y + 0.2f, 14, 6.0f, 0.45f, 2.6f, 8.0f, 145, 235, 110);
            }
        }
    }

    if (P.silkDashT > 0) {
        P.silkDashT -= FIXED_DT;
        P.vx = P.facing * 36.0f;
        P.vy = 0;
    } else if (P.harpoonT > 0) {
        P.harpoonT -= FIXED_DT;
        P.vx = P.facing * 30.0f;
        P.vy = 0;
    } else if (P.dashT > 0) {
        P.dashT -= FIXED_DT;
        P.vx = P.facing * SS_DASH_SPEED;
        P.vy = 0;
    } else if (P.recoilT > 0) {
        P.vx = P.recoilVx;
        P.vy -= SS_GRAVITY * FIXED_DT;
    } else {
        P.vx = move * P.effRun * (P.fleaBrewT > 0.0f ? 1.30f : 1.0f);
        if (P.onGround) { P.coyoteT = 0.10f; P.airJumps = maxAirJumps; P.fallTime = 0; }
        else if (P.coyoteT > 0) P.coyoteT -= FIXED_DT;

        // Drop through a one-way platform when holding DOWN + pressing Jump (B)
        if (P.onGround && downHeld && (jumpPressed || P.jumpQueue > 0)) {
            for (int i = 0; i < R.nplats; i++) {
                OneWayPlat *pl = &R.plats[i];
                if (P.x + 0.35f > pl->x0 && P.x - 0.35f < pl->x1 && fabsf(P.y - pl->y) < 0.28f) {
                    P.dropThruT = 0.24f;
                    P.y -= 0.18f;
                    P.onGround = false;
                    P.jumping = false;
                    P.jumpQueue = 0;
                    P.coyoteT = 0;
                    P.vy = -2.0f;
                    break;
                }
            }
        }

        if (P.jumpQueue > 0) {
            if (P.coyoteT > 0) {
                P.jumping = true; P.jumpSteps = 0; P.jumpQueue = 0;
                P.vy = P.effJump; P.onGround = false; P.coyoteT = 0;
                ss_audio_sfx("jump");
#ifdef __HOST__
                HMET.jumps++;
#endif
            } else if (P.hasWalljump && P.onWall && P.wallClingCd <= 0) {
                P.jumping = true; P.jumpSteps = 0; P.jumpQueue = 0;
                P.vy = P.effJump * 0.94f;
                P.vx = -P.wallDir * SS_WJ_KICKOFF * 0.55f;
                P.facing = -P.wallDir;
                P.onWall = false; P.wallClingCd = SS_WALLCLING_CD;
                ss_audio_sfx("sfx_wjump");
#ifdef __HOST__
                HMET.jumps++;
#endif
            } else if (P.airJumps > 0 && jumpPressed) {
                P.jumping = true; P.jumpSteps = 0; P.jumpQueue = 0;
                P.vy = P.effJump * 0.90f; P.airJumps--;
                if (spr_anim(&S_HORNET, "Double Jump") >= 0) play_anim("Double Jump", true);
                vfx_spawn("wings_", 4, P.x, P.y + 0.8f, 0.34f, 0.78f, 1.22f, P.facing < 0, true);
                ss_audio_sfx("jump");
#ifdef __HOST__
                HMET.jumps++;
#endif
            }
        }

        if (P.jumping) {
            P.jumpSteps++;
            if (P.jumpSteps <= SS_JUMP_STEPS && (jumpHeld || P.jumpSteps <= SS_JUMP_STEPS_MIN)) {
                P.vy = P.effJump;
            } else {
                P.jumping = false;
                if (!jumpHeld && P.vy > SS_MIN_JUMP_SPEED) P.vy = SS_MIN_JUMP_SPEED;
            }
        } else {
            float grav = (fabsf(P.vy) < 2.2f) ? (SS_GRAVITY * SS_AIR_HANG_GRAVITY * 3.0f) : SS_GRAVITY;
            P.vy -= grav * FIXED_DT;
        }

        bool nowFloat = (canFloat && jumpHeld && P.vy < SS_FLOAT_SPEED);
        if (nowFloat) {
            P.vy = SS_FLOAT_SPEED;
            if (!g_wasFloating) ss_audio_sfx("sfx_cloak");
        }
        g_wasFloating = nowFloat;
        if (P.onGround && fabsf(P.vx) > 2.2f && P.dashT <= 0) {
            g_stepCd -= FIXED_DT;
            if (g_stepCd <= 0.0f) {
                g_stepCd = 0.27f;
                int aid = room_region_id(R.id);
                const char *st = (aid == 0 || aid == 2 || aid == 6 || aid == 14) ? "sfx_step_moss"
                               : (aid == 1 || aid == 3 || aid == 12)             ? "sfx_step_bone"
                               : (aid == 7 || aid == 5)                          ? "sfx_step_bell"
                                                                                 : "sfx_step_met";
                ss_audio_sfx(st);
            }
        } else {
            g_stepCd = 0.08f;
        }
        if (P.onWall && P.vy < SS_WALLSLIDE_MAX) P.vy = SS_WALLSLIDE_MAX;
        if (P.vy < -SS_MAX_FALL) P.vy = -SS_MAX_FALL;
        if (!P.onGround && P.vy < -6.0f) P.fallTime += FIXED_DT;
    }

    if (P.dropThruT > 0) P.dropThruT -= FIXED_DT;

    // Slashing world Silk Spools / Cocoons (+3 Silk), Breakable Vine/Wall Barriers, & Interactive Small Room Props!
    for (int i = 0; i < R.nbarriers; i++) {
        if (R.barriers[i].flashT > 0) { R.barriers[i].flashT -= FIXED_DT; if (R.barriers[i].flashT < 0) R.barriers[i].flashT = 0; }
    }
    for (int i = 0; i < R.nprops; i++) {
        if (R.props[i].flashT > 0) { R.props[i].flashT -= FIXED_DT; if (R.props[i].flashT < 0) R.props[i].flashT = 0; }
    }
    if (P.slashT > 0.02f) {
        bool isDownSl = (P.stateName && !strcmp(P.stateName, "DownSpike"));
        for (int i = 0; i < R.nprops; i++) {
            RoomProp *pr = &R.props[i];
            if (pr->broken || pr->kind == 5 || pr->lastSwing == P.swingId) continue;
            float dx = pr->x - P.x, dy = pr->y - (P.y + 0.9f);
            bool hitP = isDownSl ? (fabsf(dx) < 2.1f && dy < 0.8f && dy > -3.6f)
                                 : (dx * P.facing > -0.5f && dx * P.facing < 3.5f && fabsf(dy) < 2.2f);
            if (!hitP) continue;
            pr->lastSwing = P.swingId;
            pr->flashT = 0.16f;
            ss_audio_sfx("hit");
            if (pr->kind == 3) {
                /* Pogo Bouncer / Bud: bounce Hornet high and refresh air jump & dash! */
                if (isDownSl) {
                    P.vy = 22.0f; P.jumping = false;
                    P.airJumps = (P.hasDoubleJump ? 1 : 0) + CRESTS[g_crest].extraJumps;
                    P.dashCd = 0.05f;
                }
                burst_parts(pr->x, pr->y, 12, 6.0f, 0.35f, 2.6f, 6.0f, 255, 240, 200);
            } else if (pr->kind == 4) {
                /* Lantern / Lamp Bug: warm golden spark burst without breaking */
                burst_parts(pr->x, pr->y, 10, 5.0f, 0.40f, 2.4f, -3.0f, 255, 225, 130);
            } else {
                pr->hp--;
                if (pr->kind == 0) {
                    /* Rosary String / Shrine */
                    for (int k = 0; k < 3; k++) spawn_drop(0, pr->x, pr->y + 0.4f, (k - 1) * 3.5f, 7.5f);
                    burst_parts(pr->x, pr->y, 12, 6.5f, 0.36f, 2.6f, 10.0f, 255, 125, 110);
                } else if (pr->kind == 1) {
                    /* Shell Shard Fossil — flings bouncing shards & leaves broken base! */
                    for (int k = 0; k < 3; k++) spawn_drop_val(4, pr->x, pr->y + 0.3f, (k - 1) * 3.2f, 7.8f + (k & 1) * 2.0f, 1);
                    burst_parts(pr->x, pr->y, 12, 6.5f, 0.36f, 2.6f, 12.0f, 225, 232, 245);
                } else {
                    /* Breakable Pot / Bell Pile / Moss Ball */
                    P.shards += 1; g_currencyT = 2.0f;
                    burst_parts(pr->x, pr->y, 12, 6.0f, 0.35f, 2.6f, 12.0f, 155, 205, 115);
                }
                if (pr->hp <= 0) {
                    pr->broken = true;
                    if (pr->kind == 0 || pr->kind == 1)
                        pickup_mark_collected(R.id, pr->kind == 0 ? "prop_rosary" : "prop_fossil", pr->x, pr->y);
                }
            }
        }
        for (int i = 0; i < R.nspools; i++) {
            SilkSpool *sp = &R.spools[i];
            if (!sp->broken && fabsf(sp->x - P.x) < 3.6f && fabsf(sp->y - (P.y + 0.9f)) < 2.6f) {
                sp->broken = true;
                pickup_mark_collected(R.id, "silk_spool", sp->x, sp->y);
                P.silk += 3;
                if (P.silk > P.silkMax) P.silk = P.silkMax;
                ss_audio_sfx("hit");
                burst_parts(sp->x, sp->y, 16, 6.5f, 0.42f, 2.8f, 4.0f, 255, 252, 244);
#ifdef __HOST__
                HMET.spoolsBroken++;
#endif
            }
        }
        // Slashing your Death Silk Cocoon shatters it, refills Silk to full, and restores ALL lost Rosaries!
        if (g_cocoonActive && !strcmp(g_cocoonRoom, R.id) &&
            fabsf(g_cocoonX - P.x) < 3.8f && fabsf(g_cocoonY - (P.y + 0.9f)) < 3.0f) {
            g_cocoonActive = false;
            P.silk = P.silkMax;
            P.rosaries += g_cocoonRosaries;
            g_cocoonRosaries = 0;
            g_currencyT = 3.5f;
            g_shakeT = 0.16f;
            ss_audio_sfx("bind");
            burst_parts(g_cocoonX, g_cocoonY, 24, 8.5f, 0.50f, 3.2f, -2.0f, 255, 254, 246);
            snprintf(g_shopMsg, sizeof g_shopMsg, "取回灵丝茧！恢复全部念珠与灵丝");
            g_shopMsgT = 2.6f;
        }
        float sx0 = upHeld || (downHeld && !P.onGround) ? (P.x - 1.8f) : (P.x + (P.facing > 0 ? -0.4f : -3.4f));
        float sx1 = upHeld || (downHeld && !P.onGround) ? (P.x + 1.8f) : (P.x + (P.facing > 0 ?  3.4f :  0.4f));
        float sy0 = upHeld ? (P.y + 0.4f) : ((downHeld && !P.onGround) ? (P.y - 2.6f) : (P.y - 0.3f));
        float sy1 = upHeld ? (P.y + 3.8f) : ((downHeld && !P.onGround) ? (P.y + 0.8f) : (P.y + 2.5f));
        for (int i = 0; i < R.nbarriers; i++) {
            Barrier *b = &R.barriers[i];
            if (b->broken || b->lastSwing == P.swingId) continue;
            if (sx1 > b->x0 && sx0 < b->x1 && sy1 > b->y0 && sy0 < b->y1) {
                b->lastSwing = P.swingId;
                b->hp--;
                b->flashT = 0.14f;
                g_shakeT = 0.09f;
                ss_audio_sfx(b->hp <= 0 ? "sfx_e_boom" : "sfx_clang");
                float bx = (b->x0 + b->x1) * 0.5f, by = fminf(fmaxf(P.y + 1.0f, b->y0 + 0.5f), b->y1 - 0.5f);
                if (b->kind == 0) burst_parts(bx, by, b->hp <= 0 ? 22 : 10, 7.5f, 0.45f, 3.0f, 12.0f, 115, 195, 75);
                else              burst_parts(bx, by, b->hp <= 0 ? 22 : 10, 7.5f, 0.45f, 3.0f, 14.0f, 210, 205, 195);
                if (b->hp <= 0) {
                    b->broken = true;
                    pickup_mark_collected(R.id, "barrier", (b->x0 + b->x1) * 0.5f, (b->y0 + b->y1) * 0.5f);
                    g_shakeT = 0.16f;
                }
            }
        }
    }

    // Direct jump-touch collect for moss_berry (cuts vine -> spawns drop) & spool/heart fragments!
    for (int i = 0; i < R.npickups; i++) {
        if (R.pickups[i].collected) continue;
        if (!strcmp(R.pickups[i].kind, "moss_berry") &&
            fabsf(P.x - R.pickups[i].x) < 1.3f && fabsf((P.y + 1.0f) - R.pickups[i].y) < 1.5f) {
            R.pickups[i].collected = true;
            pickup_mark_collected(R.id, R.pickups[i].kind, R.pickups[i].x, R.pickups[i].y);
            spawn_drop_val(5, R.pickups[i].x, R.pickups[i].y, 0.0f, 4.5f, 1);
            ss_audio_sfx("hit");
            burst_parts(R.pickups[i].x, R.pickups[i].y + 0.2f, 12, 5.5f, 0.42f, 2.5f, 6.0f, 145, 235, 110);
        } else if ((!strcmp(R.pickups[i].kind, "spool_fragment") || !strcmp(R.pickups[i].kind, "mask_shard")) &&
            fabsf(P.x - R.pickups[i].x) < 1.35f && fabsf((P.y + 1.0f) - R.pickups[i].y) < 1.6f) {
            R.pickups[i].collected = true;
            pickup_mark_collected(R.id, R.pickups[i].kind, R.pickups[i].x, R.pickups[i].y);
            unlock_pickup_kind(R.pickups[i].kind);
            spawn_wave_fx(R.pickups[i].x, R.pickups[i].y, 1.8f);
            ss_audio_sfx("bind");
            burst_parts(R.pickups[i].x, R.pickups[i].y + 0.3f, 20, 7.0f, 0.52f, 2.8f, -2.0f, 255, 250, 235);
#ifdef __HOST__
            HMET.pickupsCollected++;
#endif
        }
    }

    // Ladder / Climbable / Lift shaft latch & climbing (UP/DOWN climbs, LEFT/RIGHT steps off, B jumps off!)
    int nearLadder = -1;
    for (int i = 0; i < R.nladders; i++) {
        LadderBox *lb = &R.ladders[i];
        if (fabsf(P.x - lb->x) < 1.35f && P.y >= lb->y0 - 0.6f && P.y <= lb->y1 + 1.1f) {
            nearLadder = i;
            break;
        }
    }
    if (!P.onLadder && nearLadder >= 0 &&
        ((upHeld && P.y <= R.ladders[nearLadder].y1 + 0.35f) ||
         (downHeld && P.y > R.ladders[nearLadder].y0 + 0.45f))) {
        P.onLadder = true;
        P.jumping = false; P.onGround = false; P.onWall = false;
        P.vx = 0; P.vy = 0;
#ifdef __HOST__
        HMET.ladderClimbs++;
#endif
    }
    if (P.onLadder) {
        if (nearLadder < 0) {
            P.onLadder = false;
        } else {
            LadderBox *lb = &R.ladders[nearLadder];
            bool isLift = (lb->y1 - lb->y0) > 15.0f;
            float spd = isLift ? 14.0f : 8.5f;
            if (fabsf(move) > 0.1f) {
                float lx = P.x + move * 4.5f * FIXED_DT;
                if (!hit_box(lx, P.y + 0.80f, 0.32f, 0.72f)) P.x = lx;
                P.facing = (move > 0) ? 1 : -1;
                if (fabsf(P.x - lb->x) > 1.35f) P.onLadder = false;
            } else {
                P.x += (lb->x - P.x) * 0.28f;
            }
            float climbV = upHeld ? spd : (downHeld ? -spd : 0.0f);
            P.vx = move * 4.5f;
            P.vy = climbV;
            if (jumpPressed) {
                P.onLadder = false;
                P.jumping = true; P.jumpSteps = 0; P.jumpQueue = 0;
                P.vy = P.effJump;
                ss_audio_sfx("jump");
            } else if (P.onLadder) {
                float ny = P.y + P.vy * FIXED_DT;
                if (ny >= lb->y1) {
                    P.y = lb->y1 + 0.05f; P.onLadder = false; P.vy = 0;
                } else if (ny <= lb->y0) {
                    P.y = lb->y0; P.onLadder = false; P.vy = 0;
                } else if (!hit_box(P.x, ny + 0.80f, 0.30f, 0.76f)) {
                    P.y = ny;
                } else if (P.vy < 0.0f) {
                    P.onLadder = false; P.onGround = true; P.vy = 0;
                }
                P.fallTime = 0;
                check_room_gates();
                return;
            }
        }
    }

    const float hw = 0.35f, hh = 0.80f;
    bool wasGround = P.onGround;
    float prevY = P.y;

    float nx = P.x + P.vx * FIXED_DT;
    if (g_arenaLocked) {
        if (nx < g_arenaMinX + 0.55f) { nx = g_arenaMinX + 0.55f; P.vx = 0; }
        if (nx > g_arenaMaxX - 0.55f) { nx = g_arenaMaxX - 0.55f; P.vx = 0; }
    }
    if (!hit_box(nx, P.y + hh, hw, hh - 0.05f)) {
        P.x = nx;
        if (P.wallStickT > 0) P.wallStickT -= FIXED_DT;
        else P.onWall = false;
    } else {
        if (!P.onGround && P.hasWalljump && move != 0 && P.wallClingCd <= 0) {
            P.onWall = true; P.wallDir = P.vx > 0 ? 1 : -1;
            P.wallStickT = SS_WALLSLIDE_STICK;
        }
        P.vx = 0;
    }

    float ny = P.y + P.vy * FIXED_DT;
    bool landedOneWay = false;
    if (P.vy <= 0.0f && P.dropThruT <= 0.0f) {
        float bestY = -1e9f;
        for (int i = 0; i < R.nplats; i++) {
            OneWayPlat *pl = &R.plats[i];
            if (P.x + hw > pl->x0 && P.x - hw < pl->x1 &&
                prevY >= pl->y - 0.20f && ny <= pl->y + 0.06f && pl->y > bestY) {
                bestY = pl->y;
                landedOneWay = true;
            }
        }
        if (landedOneWay) {
            P.y = bestY;
            P.vy = 0;
            P.onGround = true;
            P.jumping = false;
            if (!wasGround) {
                ss_audio_sfx("land");
                burst_parts(P.x, P.y + 0.1f, 6, 3.8f, 0.24f, 2.2f, 8.0f, 195, 210, 185);
#ifdef __HOST__
                HMET.platLandings++;
#endif
            }
            P.fallTime = 0;
        }
    }

    if (!landedOneWay) {
    if (!hit_box(P.x, ny + hh, hw - 0.03f, hh)) {
        P.y = ny; P.onGround = false;
    } else {
        if (P.vy < 0) {
            float snapY = floorf(ny) + 1.0f;
            if (!hit_box(P.x, snapY + hh, hw - 0.03f, hh)) {
                P.y = snapY;
            } else {
                P.y = floorf(P.y);
                while (hit_box(P.x, P.y + hh, hw - 0.03f, hh) && P.y < R.h - 2) P.y += 0.05f;
            }
            P.onGround = true; P.jumping = false;
            if (!wasGround) {
                ss_audio_sfx("land");
                burst_parts(P.x, P.y + 0.1f, 7, 4.0f, 0.28f, 2.4f, 8.0f, 195, 210, 185);
                if (P.fallTime >= SS_BIG_FALL_TIME) {
                    P.hardLanding = true; P.landT = SS_HARD_LAND_TIME;
                    play_anim("HardLand", true);
                    vfx_spawn("dust_puff", 1, P.x, P.y + 0.15f, 0.34f, 0.75f, 1.35f, false, false);
                } else if (P.vy < -16.0f) {
                    P.landT = 0.14f; play_anim("Land", true);
                }
            }
            P.fallTime = 0;
        } else if (P.vy > 0) {
            P.jumping = false;
        }
        P.vy = 0;
    }
    }

    // Real Surface Water swimming buoyancy (submerged waist-deep with ripples & authentic Surface Swim anim!)
    bool wasInWater = P.inWater;
    P.inWater = false;
    for (int i = 0; i < R.nwaters; i++) {
        WaterBox *wb = &R.waters[i];
        if (P.x >= wb->x0 && P.x <= wb->x1 && P.y >= wb->y0 - 0.5f && P.y <= wb->y1 - 0.15f) {
            P.inWater = true;
            if (!wasInWater) {
                vfx_spawn("water_splash", 1, P.x, wb->y1 + 0.15f, 0.36f, 0.65f, 1.20f, false, false);
                ss_audio_sfx("sfx_swim");
            }
            P.inWater = true;
            if (P.vy <= 0.5f) {
                float targetY = wb->y1 - 0.85f + sinf(g_uiClock * 4.5f) * 0.04f;
                if (targetY < wb->y0 + 0.2f) targetY = wb->y0 + 0.2f;
                P.y = targetY;
                P.vy = 0.0f;
                P.onGround = true;
                P.fallTime = 0.0f;
                if (fabsf(P.vx) > 0.8f && ((int)(g_uiClock * 18.0f) & 3) == 0)
                    burst_parts(P.x - P.facing * 0.35f, wb->y1 + 0.05f, 1, 2.8f, 0.26f, 1.8f, 10.0f, 165, 235, 215);
#ifdef __HOST__
                HMET.waterTouches++;
                if (fabsf(P.vx) > HMET.maxWaterVx) HMET.maxWaterVx = fabsf(P.vx);
#endif
            }
            break;
        }
    }

#ifdef __HOST__
    if (P.x < HMET.minX) HMET.minX = P.x;
    if (P.x > HMET.maxX) HMET.maxX = P.x;
    if (P.y < HMET.minY) HMET.minY = P.y;
    if (P.y > HMET.maxY) HMET.maxY = P.y;
    if (fabsf(P.vx) > HMET.maxVx) HMET.maxVx = fabsf(P.vx);
    if (P.vy > HMET.maxVy) HMET.maxVy = P.vy;
    if (P.vy < HMET.minVy) HMET.minVy = P.vy;
#endif

    if (P.x < 0.4f) P.x = 0.4f;
    if (P.x > R.w - 0.4f) P.x = R.w - 0.4f;
    if (P.fleaBrewT > 0.0f) {
        P.fleaBrewT -= FIXED_DT;
        if (P.fleaBrewT < 0.0f) P.fleaBrewT = 0.0f;
    }
    // Thermal Updrafts (lift Hornet when Float Cloak is open)
    for (int i = 0; i < R.nupdrafts; i++) {
        UpdraftBox *ud = &R.updrafts[i];
        if (P.x >= ud->x0 && P.x <= ud->x1 && P.y >= ud->y0 && P.y <= ud->y1) {
            if (P.hasBrolly && jumpHeld) {
                P.vy += 46.0f * FIXED_DT;
                if (P.vy > 13.5f) P.vy = 13.5f;
                P.onGround = false;
            }
            break;
        }
    }
    // Terrain Hazards damage & smooth safe-ledge respawn
    bool inHazard = false;
    for (int i = 0; i < R.nhazards; i++) {
        HazardBox *hz = &R.hazards[i];
        if (P.x + 0.30f > hz->x0 && P.x - 0.30f < hz->x1 && P.y + 0.75f > hz->y0 && P.y < hz->y1 + 0.35f) {
            inHazard = true;
            if (P.invulnT <= 0.0f && !P.dying) {
                bool magmaWard = (hz->kind != 0) && ((g_specialCharms & (1u << 2)) != 0);
                if (!magmaWard) P.hp -= 1;
                if (g_specialCharms & (1u << 0)) {
                    P.silk += 1; if (P.silk > P.silkMax) P.silk = P.silkMax;
                }
                if (!magmaWard && g_courierHp > 0) {
                    g_courierHp--;
                    if (g_courierHp <= 0) {
                        g_questsAccepted &= ~(1u << 9);
                        trigger_quest_banner(3, (g_lang == LANG_ZH) ? "易碎包裹已损毁！" : "Parcel Destroyed!",
                                             (g_lang == LANG_ZH) ? "可返回钟心镇祈愿墙重新接取" : "Re-accept at Bellhart Wish Wall");
                    }
                }
                ss_audio_sfx(magmaWard ? "sfx_clang" : (hz->kind ? "sfx_lava" : "hurt"));
                if (!magmaWard) hornet_hurt_cry();
                burst_parts(P.x, P.y + 0.6f, 12, 6.0f, 0.35f, 2.5f, 8.0f, hz->kind ? 255 : 230, hz->kind ? 120 : 230, hz->kind ? 40 : 240);
                if (P.hp <= 0) {
                    P.hp = 0; P.dying = true; P.deathT = 0.85f;
                    P.x = g_safeX; P.y = g_safeY;
                    P.vx = 0; P.vy = 0;
                    ss_audio_sfx("hero_die");
                } else {
                    P.x = g_safeX; P.y = g_safeY + 0.2f; P.vx = 0; P.vy = 0; P.invulnT = 1.1f;
                }
            }
            break;
        }
    }
    if (P.onGround && !inHazard && !P.inWater) {
        g_safeX = P.x; g_safeY = P.y;
    }
    if (P.y < 1) player_reset(g_safeX, g_safeY);
    check_room_gates();
}

static void player_step_anim(float dt) {
    if (P.curAnim >= 0) {
        const Anim *an = &S_HORNET.anims[P.curAnim];
        if (an->count <= 1) P.animFrame = 0;
        else if (an->wrap == 3) {
            P.animT += dt * an->fps * P.animDir;
            if (P.animT >= (float)(an->count - 1)) { P.animT = (float)(an->count - 1); P.animDir = -1; }
            else if (P.animT <= 0.0f) { P.animT = 0.0f; P.animDir = 1; }
            P.animFrame = (int)(P.animT + 0.5f);
        } else if (an->wrap == 2) {
            P.animT += dt * an->fps;
            if (P.animT >= (float)(an->count - 1)) P.animT = (float)(an->count - 1);
            P.animFrame = (int)P.animT;
        } else if (an->wrap == 1) {
            P.animT += dt * an->fps;
            float ls = (an->loopStart < an->count) ? (float)an->loopStart : 0.0f;
            float len = (float)an->count - ls;
            if (P.animT >= (float)an->count && len > 0.0f)
                P.animT = ls + fmodf(P.animT - (float)an->count, len);
            P.animFrame = (int)P.animT;
        } else {
            P.animT += dt * an->fps;
            P.animT = fmodf(P.animT, (float)an->count);
            P.animFrame = (int)P.animT;
        }
        if (P.animFrame < 0) P.animFrame = 0;
        if (P.animFrame >= an->count) P.animFrame = an->count - 1;
    }
}

static void player_update_anim(float dt, bool upHeld, bool downHeld) {
    if (P.dying) play_anim("Death", false);
    else if (P.bindT > 0) play_anim((!strcmp(R.id, "tut_01") && g_tutStep <= 1) ? "Bind First" : "BindCharge Ground", false);
    else if (P.dashT > 0) play_anim("Dash", false);
    else if (P.hardLanding) play_anim("HardLand", false);
    else if (P.slashT > 0) { /* keep slash */ }
    else if (P.onLadder) { play_anim("Wall Slide", false); if (fabsf(P.vy) < 0.5f) dt = 0.0f; }
    else if (P.inWater) {
        if (fabsf(P.vx) > 0.5f) {
            if (spr_anim(&S_HORNET, "Surface IdleToSwim") >= 0) play_anim("Surface IdleToSwim", false);
            else if (spr_anim(&S_HORNET, "Swim Dash") >= 0) play_anim("Swim Dash", false);
            else play_anim("Run", false);
        } else {
            if (spr_anim(&S_HORNET, "Surface Idle") >= 0) play_anim("Surface Idle", false);
            else play_anim("Idle", false);
        }
    }
    else if (P.turnT > 0 && P.onGround) play_anim("Turn", false);
    else if (P.landT > 0 && P.onGround && fabsf(P.vx) < 0.5f) play_anim("Land", false);
    else if (!P.onGround) {
        if (P.onWall) play_anim("Wall Slide", false);
        else if (P.vy < -3.0f && spr_anim(&S_HORNET, "Fall") >= 0) play_anim("Fall", false);
        else play_anim("Airborne", false);
    }
    else if (P.sitting && P.onGround) play_anim("LookDown", false);
    else if (fabsf(P.vx) > 0.5f) play_anim("Run", false);
    else if (upHeld) play_anim("LookUp", false);
    else if (downHeld) play_anim("LookDown", false);
    else if (P.hp <= 3 && !strcmp(R.id, "tut_01") && g_tutStep == 0) play_anim("Idle Hurt", false);
    else play_anim("Idle", false);

    player_step_anim(dt);

    /* Authentic Look Up / Look Down smooth camera pan when standing still */
    static float s_lookHoldT = 0.0f;
    static float s_lookPanY  = 0.0f;
    float targetPanY = 0.0f;
    if (P.onGround && fabsf(P.vx) < 0.25f && !P.sitting && !D.open && !g_menuOpen && !g_shopOpen && !g_wishWallOpen && !g_bellhomeDeskOpen && (upHeld || downHeld)) {
        s_lookHoldT += dt;
        if (s_lookHoldT > 0.28f) targetPanY = upHeld ? 4.2f : -4.2f;
    } else {
        s_lookHoldT = 0.0f;
    }
    s_lookPanY += (targetPanY - s_lookPanY) * (1.0f - expf(-7.5f * dt));

    float tcx = (g_bossIntroT > 0.0f) ? (P.x * 0.45f + g_bossFocusX * 0.55f) : (P.x + P.facing * 1.6f);
    float tcy = (g_bossIntroT > 0.0f) ? (P.y * 0.45f + g_bossFocusY * 0.55f) : (P.y + 2.0f + s_lookPanY);
    float hwv = (TOP_W / 2.0f) / PPU, hhv = (TOP_H / 2.0f) / PPU;
    float lx0 = 0, ly0 = 0, lx1 = (float)R.w, ly1 = (float)R.h;
    for (int i = 0; i < R.nlocks; i++) {
        CamLock *c = &R.locks[i];
        if (P.x >= c->x0 && P.x <= c->x1 && P.y >= c->y0 && P.y <= c->y1) {
            if (c->x1 - c->x0 >= hwv * 2) { lx0 = c->x0; lx1 = c->x1; }
            if (c->y1 - c->y0 >= hhv * 2) { ly0 = c->y0; ly1 = c->y1; }
            break;
        }
    }
    if (tcx < lx0 + hwv) tcx = lx0 + hwv;
    if (tcx > lx1 - hwv) tcx = lx1 - hwv;
    if (tcy < ly0 + hhv) tcy = ly0 + hhv;
    if (tcy > ly1 - hhv) tcy = ly1 - hhv;
    camx += (tcx - camx) * (1.0f - expf(-8.0f * dt));
    camy += (tcy - camy) * (1.0f - expf(-8.0f * dt));
}

static void ui_draw_sc_z(const char *name, float cx, float cy, float sc, float z) {
    int fi = spr_named(&S_UI, name);
    if (fi < 0) return;
    const Frame *f = &S_UI.frames[fi];
    C2D_DrawImageAt(f->img, floorf(cx + f->ox * sc), floorf(cy + f->oy * sc), z, NULL, sc, sc);
}

static void ui_draw_sc_z_flip(const char *name, float cx, float cy, float sc, float z, bool flipX) {
    if (!flipX) { ui_draw_sc_z(name, cx, cy, sc, z); return; }
    int fi = spr_named(&S_UI, name);
    if (fi < 0) return;
    const Frame *f = &S_UI.frames[fi];
    Tex3DS_SubTexture ms = f->sub;
    float tl = ms.left; ms.left = ms.right; ms.right = tl;
    C2D_Image mi = { f->img.tex, &ms };
    C2D_DrawImageAt(mi, floorf(cx - (f->ox + f->w) * sc), floorf(cy + f->oy * sc), z, NULL, sc, sc);
}

static void ui_draw_sc(const char *name, float cx, float cy, float sc) {
    ui_draw_sc_z(name, cx, cy, sc, 0.7f);
}

static void hud_silk_draw(const char *name, float cx, float cy, float sc) {
    int fi = spr_named(&S_HUDSILK, name);
    if (fi < 0) return;
    const Frame *f = &S_HUDSILK.frames[fi];
    C2D_DrawImageAt(f->img, floorf(cx + f->ox * sc), floorf(cy + f->oy * sc), 0.72f, NULL, sc, sc);
}

static void cocoon_draw(const char *name, float cx, float cy, float sc) {
    int fi = spr_named(&S_COCOON, name);
    if (fi < 0) return;
    const Frame *f = &S_COCOON.frames[fi];
    C2D_DrawImageAt(f->img, floorf(cx + f->ox * sc), floorf(cy + f->oy * sc), 0.56f, NULL, sc, sc);
}

static void extra_draw(const char *name, float cx, float cy, float sc, float z) {
    int fi = spr_named(&S_EXTRA, name);
    if (fi < 0) return;
    const Frame *f = &S_EXTRA.frames[fi];
    C2D_DrawImageAt(f->img, floorf(cx + f->ox * sc), floorf(cy + f->oy * sc), z, NULL, sc, sc);
}

static void extra_draw_xy_tint(const char *name, float cx, float cy, float sx, float sy, float z, u32 color, float blend) {
    int fi = spr_named(&S_EXTRA, name);
    if (fi < 0) return;
    const Frame *f = &S_EXTRA.frames[fi];
    C2D_ImageTint tint;
    C2D_PlainImageTint(&tint, color, blend);
    C2D_DrawImageAt(f->img, floorf(cx + f->ox * sx), floorf(cy + f->oy * sy), z, &tint, sx, sy);
}

static void collect_draw_idx(int fi, float cx, float cy, float sc, float z) {
    if (fi < 0 || fi >= S_COLLECT.nframes) return;
    const Frame *f = &S_COLLECT.frames[fi];
    C2D_DrawImageAt(f->img, floorf(cx + f->ox * sc), floorf(cy + f->oy * sc), z, NULL, sc, sc);
}

static void draw_shiny_fx(float sx, float sy, float phase, float sc) {
    static const char *const SHINY_NAMES[8] = {
        "shiny_0", "shiny_1", "shiny_2", "shiny_3",
        "shiny_4", "shiny_5", "shiny_6", "shiny_7"
    };
    float cyc = fmodf(g_uiClock * 1.4f + phase, 2.2f);
    if (cyc >= 0.8f) return;
    int idx = (int)(cyc * 10.0f) & 7;
    int fi = spr_named(&S_COLLECT, SHINY_NAMES[idx]);
    if (fi < 0) return;
    collect_draw_idx(fi, sx, sy, sc, 0.56f);
}

static void hud_silk_update(float dt) {
    if (g_silkPrevHud < 0) {
        g_silkPrevHud = P.silk;
        g_bindOrbT = (P.silk >= PD_INIT_BIND_SILK_COST) ? 1.0f : 0.0f;
    } else if (P.silk != g_silkPrevHud) {
        int a = g_silkPrevHud, b = P.silk;
        if (b > a) {
            for (int u = a; u < b && u < 18; u++) { g_silkChunkAnim[u] = 1; g_silkChunkT[u] = 0.0f; }
        } else {
            for (int u = b; u < a && u < 18; u++) { g_silkChunkAnim[u] = -1; g_silkChunkT[u] = 0.0f; }
        }
        g_silkPrevHud = P.silk;
    }
    for (int u = 0; u < 18; u++) {
        if (g_silkChunkAnim[u] != 0) {
            g_silkChunkT[u] += dt * 24.0f;
            float maxF = (g_silkChunkAnim[u] > 0) ? 6.0f : 5.0f;
            if (g_silkChunkT[u] >= maxF) { g_silkChunkAnim[u] = 0; g_silkChunkT[u] = 0.0f; }
        }
    }
    bool ready = (P.silk >= PD_INIT_BIND_SILK_COST);
    if (ready && g_bindOrbT < 1.0f) { g_bindOrbT += dt * 4.5f; if (g_bindOrbT > 1.0f) g_bindOrbT = 1.0f; }
    else if (!ready && g_bindOrbT > 0.0f) { g_bindOrbT -= dt * 5.0f; if (g_bindOrbT < 0.0f) g_bindOrbT = 0.0f; }
}

static void enemy_norm_key(const char *raw, char *out, size_t outSz) {
    if (!out || outSz == 0) return;
    out[0] = 0;
    if (!raw || !*raw) return;
    char tmp[64];
    size_t len = strlen(raw);
    if (len >= sizeof tmp) len = sizeof tmp - 1;
    memcpy(tmp, raw, len); tmp[len] = 0;
    /* Strip trailing _(digits) or _digits */
    if (len > 3 && tmp[len - 1] == ')') {
        size_t p = len - 2;
        while (p > 0 && tmp[p] >= '0' && tmp[p] <= '9') p--;
        if (p > 0 && tmp[p] == '(' && tmp[p - 1] == '_') { tmp[p - 1] = 0; len = p - 1; }
    }
    if (len > 2) {
        size_t p = len - 1;
        while (p > 0 && tmp[p] >= '0' && tmp[p] <= '9') p--;
        if (p > 0 && p < len - 1 && tmp[p] == '_') { tmp[p] = 0; len = p; }
    }
    /* Lowercase, replace non-alnum with '_', collapse/strip '_' */
    size_t wi = 0;
    bool prevUnd = true;
    for (size_t i = 0; i < len && wi + 1 < outSz && wi < 31; i++) {
        unsigned char c = (unsigned char)tmp[i];
        if (c >= 'A' && c <= 'Z') c = (unsigned char)(c - 'A' + 'a');
        if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) {
            out[wi++] = (char)c;
            prevUnd = false;
        } else if (!prevUnd) {
            out[wi++] = '_';
            prevUnd = true;
        }
    }
    while (wi > 0 && out[wi - 1] == '_') wi--;
    out[wi] = 0;
    /* Map generic PC prefab/child GO names & boss aliases to their exact enemies_world.spr keys */
    if (!strcmp(out, "splinter_queen"))      snprintf(out, outSz, "%s", "flower_queen_boss");
    else if (!strcmp(out, "control"))        snprintf(out, outSz, "%s", "shellwood_wasp");
    else if (!strcmp(out, "enemy"))          snprintf(out, outSz, "%s", "flower_drifter");
}

static void draw_enemy(const Enemy *e, float cx, float cy) {
    if (e->life == ES_GONE) return;
    float sx = (e->x - cx) * PPU + TOP_W / 2.0f;
    float sy = (cy - e->y) * PPU + TOP_H / 2.0f;
    C2D_ImageTint tint;
    const C2D_ImageTint *useTint = NULL;
    if (e->flashT > 0) {
        C2D_PlainImageTint(&tint, C2D_Color32(255, 255, 255, 255), 0.85f);
        useTint = &tint;
    } else if (e->life == ES_DEAD_LAND && e->timer < 1.0f) {
        u8 al = (u8)(e->timer * 255.0f);
        C2D_PlainImageTint(&tint, C2D_Color32(255, 255, 255, al), 0.0f);
        useTint = &tint;
    }
    /* Only the 3 tutorial species have full multi-frame animations in S_ENEMY;
       all other enemies use their authentic 1:1 sprite from S_ENEMY_WORLD! */
    bool isAnimFly  = (strstr(e->name, "MossBone_Fly")     || strstr(e->name, "Mossbone_Fly"));
    bool isAnimCrw  = (strstr(e->name, "MossBone_Crawler") || strstr(e->name, "Mossbone_Crawler"));
    bool isAnimBoss = (e->kind == EK_BOSS && (strstr(e->name, "Mossbone_Mother") || strstr(e->name, "MossBone_Mother")));
    if (!isAnimFly && !isAnimCrw && !isAnimBoss && S_ENEMY_WORLD.nnames > 0) {
        char key[36];
        enemy_norm_key(e->name, key, sizeof key);
        int wfi = -1;
        int wai = key[0] ? spr_anim(&S_ENEMY_WORLD, key) : -1;
        if (wai < 0 && key[0]) {
            size_t bestLen = 0;
            for (int i = 0; i < S_ENEMY_WORLD.nanims; i++) {
                const char *nm = S_ENEMY_WORLD.anims[i].name;
                size_t nl = strlen(nm);
                if (nl >= 4 && strncmp(key, nm, nl) == 0 && (key[nl] == 0 || key[nl] == '_') && nl > bestLen) {
                    bestLen = nl;
                    wai = i;
                }
            }
        }
        if (wai >= 0) {
            const Anim *wan = &S_ENEMY_WORLD.anims[wai];
            int fidx = 0;
            if (wan->count > 1 && e->life == ES_ALIVE) {
                float fps = wan->fps * (e->aggro ? 1.25f : 1.0f);
                if (e->kind == EK_CRAWLER && fabsf(e->vx) < 0.2f) fps *= 0.45f;
                fidx = ((int)(e->animT * fps)) % wan->count;
            }
            wfi = S_ENEMY_WORLD.animFrames[wan->first + fidx];
        } else {
            wfi = key[0] ? spr_named(&S_ENEMY_WORLD, key) : -1;
            if (wfi < 0 && key[0]) {
                size_t bestLen = 0;
                for (int i = 0; i < S_ENEMY_WORLD.nnames; i++) {
                    const char *nm = S_ENEMY_WORLD.names[i];
                    size_t nl = strlen(nm);
                    if (nl >= 4 && strncmp(key, nm, nl) == 0 && (key[nl] == 0 || key[nl] == '_') && nl > bestLen) {
                        bestLen = nl;
                        wfi = S_ENEMY_WORLD.nameFrame[i];
                    }
                }
            }
        }
        bool isDead = (e->life == ES_DYING_AIR || e->life == ES_DEAD_LAND);
        bool usedDeathSpr = false;
        if (isDead && key[0]) {
            char dkey[36];
            snprintf(dkey, sizeof dkey, "d:%.29s", key);
            int dai = spr_anim(&S_ENEMY_WORLD, dkey);
            if (dai < 0) {
                size_t bestLen = 0;
                for (int i = 0; i < S_ENEMY_WORLD.nanims; i++) {
                    const char *nm = S_ENEMY_WORLD.anims[i].name;
                    if (nm[0] != 'd' || nm[1] != ':') continue;
                    size_t nl = strlen(nm + 2);
                    if (nl >= 4 && strncmp(key, nm + 2, nl) == 0 && (key[nl] == 0 || key[nl] == '_') && nl > bestLen) {
                        bestLen = nl;
                        dai = i;
                    }
                }
            }
            if (dai >= 0) {
                const Anim *dan = &S_ENEMY_WORLD.anims[dai];
                int dfi = (e->life == ES_DEAD_LAND)
                    ? S_ENEMY_WORLD.animFrames[dan->first + dan->count - 1]
                    : S_ENEMY_WORLD.animFrames[dan->first];
                wfi = dfi;
                usedDeathSpr = true;
            }
        }
        if (wfi >= 0) {
            const Frame *ef = &S_ENEMY_WORLD.frames[wfi];
            float drawY = sy;
            if (e->kind == EK_CRAWLER || (e->kind == EK_BOSS && boss_is_grounded(e)) || (usedDeathSpr && e->life == ES_DEAD_LAND)) {
                drawY = sy + 9.5f - (float)ef->h * 0.5f;
            } else if (e->life == ES_ALIVE && e->kind == EK_FLY) {
                drawY = sy + sinf(e->animT * 6.0f) * 1.8f;
            }
            bool deadFlip = isDead && !usedDeathSpr;
            const C2D_ImageTint *dTint = useTint;
            C2D_ImageTint corpseTint;
            if (isDead && e->flashT <= 0) {
                u8 al = (e->life == ES_DEAD_LAND && e->timer < 1.0f) ? (u8)(e->timer * 255.0f) : (usedDeathSpr ? 245 : 235);
                if (usedDeathSpr) C2D_PlainImageTint(&corpseTint, C2D_Color32(215, 210, 220, al), 0.12f);
                else              C2D_PlainImageTint(&corpseTint, C2D_Color32(155, 145, 165, al), 0.35f);
                dTint = &corpseTint;
            }
            spr_draw_tinted_flip(&S_ENEMY_WORLD, wfi, sx, drawY, 0.5f, e->facing < 0, deadFlip, dTint);
            if (e->flashT > 0.08f) extra_draw("hit_white", sx, drawY - 4.0f, 0.72f, 0.62f);
            return;
        }
    }
    const char *aname = NULL;
    if (e->kind == EK_FLY) {
        if (e->life == ES_DYING_AIR) aname = "fly_die_a";
        else if (e->life == ES_DEAD_LAND) aname = "fly_die_l";
        else aname = e->aggro ? "fly_chase" : "fly_idle";
    } else if (e->kind == EK_CRAWLER) {
        if (e->life == ES_DYING_AIR) aname = "crw_die_a";
        else if (e->life == ES_DEAD_LAND) aname = "crw_die_l";
        else aname = (e->turnT > 0) ? "crw_turn" : "crw_walk";
    } else {
        if (e->life == ES_BOSS_DYING || e->state == 5) aname = "boss_stun";
        else if (e->state == 4) aname = "boss_roar";
        else if (e->state == 1) aname = "boss_antic";
        else if (e->state == 2) aname = "boss_charge";
        else aname = "boss_idle";
    }
    int ai = spr_anim(&S_ENEMY, aname);
    if (ai < 0) return;
    const Anim *an = &S_ENEMY.anims[ai];
    int fidx = 0;
    if (an->count > 1) {
        float t = e->animT * an->fps;
        if (an->wrap == 2) {
            fidx = (int)t;
            if (fidx >= an->count) fidx = an->count - 1;
        } else {
            fidx = ((int)t) % an->count;
        }
    }
    int fi = S_ENEMY.animFrames[an->first + fidx];
    spr_draw_tinted(&S_ENEMY, fi, sx, sy, e->facing < 0, useTint);
    if (e->flashT > 0.08f) extra_draw("hit_white", sx, sy - 4.0f, 0.72f, 0.62f);
    if (e->kind == EK_BOSS && e->state == 5) {
        set_additive(true);
        vfx_draw("stun_loop", sx, sy - 18.0f, 0.62f + 0.08f * sinf(g_uiClock * 10.0f), 0.63f, false, 235);
        set_additive(false);
    }
}

static void draw_waters(float cx, float cy) {
    /* Authentic translucent Silksong SurfaceWaterRegion rendering (covers all 239 real water pools!) */
    for (int i = 0; i < R.nwaters; i++) {
        const WaterBox *wb = &R.waters[i];
        float sx0 = (wb->x0 - cx) * PPU + TOP_W / 2.0f;
        float sx1 = (wb->x1 - cx) * PPU + TOP_W / 2.0f;
        float syTop = (cy - wb->y1) * PPU + TOP_H / 2.0f;
        float syBot = (cy - wb->y0) * PPU + TOP_H / 2.0f;
        if (sx1 <= 0 || sx0 >= TOP_W || syBot <= 0 || syTop >= TOP_H) continue;
        float cx0 = sx0 < 0 ? 0 : sx0;
        float cx1 = sx1 > TOP_W ? TOP_W : sx1;
        float cy0 = syTop < 0 ? 0 : syTop;
        float cy1 = syBot > TOP_H ? TOP_H : syBot;
        float w = cx1 - cx0, h = cy1 - cy0;
        if (w <= 0 || h <= 0) continue;

        /* Biome-tinted translucent water body (deep emerald in Moss/Tut, sea-teal in Bay DLC) */
        bool isBay = !strncmp(R.id, "bay_", 4);
        u32 topC = isBay ? C2D_Color32(34, 118, 138, 120) : C2D_Color32(36, 126, 88, 115);
        u32 botC = isBay ? C2D_Color32(8,  34,  52,  210) : C2D_Color32(8,  38,  28, 205);
        C2D_DrawRectangle(cx0, cy0, 0.56f, w, h, topC, topC, botC, botC);

        /* Luminous animated waterline meniscus & subtle surface reflection */
        if (syTop >= -2 && syTop <= TOP_H + 2) {
            u32 surfC = isBay ? C2D_Color32(165, 235, 250, 175) : C2D_Color32(170, 245, 198, 165);
            u32 glowC = isBay ? C2D_Color32(85,  195, 225, 65)  : C2D_Color32(95,  210, 145, 65);
            C2D_DrawRectSolid(cx0, floorf(syTop), 0.57f, w, 1.5f, surfC);
            C2D_DrawRectangle(cx0, floorf(syTop) + 1.5f, 0.565f, w, fminf(10.0f, h), glowC, glowC, C2D_Color32(0,0,0,0), C2D_Color32(0,0,0,0));
            /* Gentle animated surface shimmer bands */
            set_additive(true);
            for (int k = 0; k < 6; k++) {
                float phase = g_uiClock * (0.9f + (k & 1) * 0.4f) + k * 1.7f;
                float rx = cx0 + fmodf((k * 73.0f + sinf(phase) * 18.0f + w), w);
                float rw = 16.0f + (k % 3) * 10.0f;
                if (rx + rw > cx1) rw = cx1 - rx;
                if (rw > 2.0f) {
                    C2D_DrawRectSolid(floorf(rx), floorf(syTop) + 1.0f + (k % 3) * 3.0f, 0.575f, rw, 1.0f,
                                      C2D_Color32(140, 225, 185, (u8)(55 + 30 * sinf(phase * 1.5f))));
                }
            }
            set_additive(false);
        }
    }
}

static void draw_drops(float cx, float cy) {
    for (int i = 0; i < MAX_DROPS; i++) {
        Drop *d = &g_drops[i];
        if (!d->active) continue;
        float sx = (d->x - cx) * PPU + TOP_W / 2.0f;
        float sy = (cy - d->y) * PPU + TOP_H / 2.0f;
        if (d->kind == 0) {
            int fi = spr_named(&S_COLLECT, "world_rosary");
            if (fi >= 0) collect_draw_idx(fi, sx, sy, 0.85f, 0.55f);
            else ui_draw_sc("inv_rosary", sx, sy, 0.55f);
        } else if (d->kind == 4) {
            int fi = spr_named(&S_COLLECT, "world_shard");
            if (fi >= 0) collect_draw_idx(fi, sx, sy, 0.90f, 0.55f);
            else ui_draw_sc("inv_shard", sx, sy, 0.55f);
        } else if (d->kind == 5) {
            int fi = spr_named(&S_COLLECT, "moss_berry");
            if (fi >= 0) collect_draw_idx(fi, sx, sy, 0.85f, 0.56f);
            draw_shiny_fx(sx, sy - 2.0f, i * 0.6f, 0.72f);
        } else {
            char cn[24];
            snprintf(cn, sizeof cn, "boss_chunk_%d", d->kind - 1);
            int fi = spr_named(&S_ENEMY, cn);
            if (fi >= 0) spr_draw(&S_ENEMY, fi, sx, sy, (i & 1) != 0);
        }
    }
    // Expanding WhiteWave_01 pickup burst rings
    int fw = spr_named(&S_COLLECT, "white_wave");
    if (fw >= 0) {
        const Frame *wf = &S_COLLECT.frames[fw];
        for (int i = 0; i < MAX_WAVES; i++) {
            WaveFX *w = &g_waves[i];
            if (!w->active) continue;
            float p = w->t / w->dur;
            float sc = 0.25f + p * w->maxSc;
            float wx = (w->x - cx) * PPU + TOP_W / 2.0f;
            float wy = (cy - w->y) * PPU + TOP_H / 2.0f;
            u8 al = (u8)((1.0f - p) * 210.0f);
            C2D_ImageTint tint;
            C2D_PlainImageTint(&tint, C2D_Color32(255, 252, 240, al), 0.0f);
            tint.corners[0].blend = tint.corners[1].blend = tint.corners[2].blend = tint.corners[3].blend = (1.0f - p);
            C2D_DrawImageAt(wf->img, floorf(wx + wf->ox * sc), floorf(wy + wf->oy * sc), 0.58f, &tint, sc, sc);
        }
    }
    // Rescued Lost Flea fly-away animation
    for (int i = 0; i < MAX_FLEAS_FLY; i++) {
        FlyingFlea *ff = &g_flyFleas[i];
        if (!ff->active) continue;
        static const char *const FFLY[3] = { "flea_fly0", "flea_fly1", "flea_fly2" };
        int fi = spr_named(&S_COLLECT, FFLY[((int)(ff->t * 10.0f)) % 3]);
        if (fi >= 0) {
            float fx = (ff->x - cx) * PPU + TOP_W / 2.0f;
            float fy = (cy - ff->y) * PPU + TOP_H / 2.0f;
            collect_draw_idx(fi, fx, fy, 0.90f, 0.58f);
        }
    }
}

static void draw_pause_overlay(void) {
    u8 bgA = (g_mode == GM_TITLE) ? 215 : 178;
    C2D_DrawRectSolid(0, 0, 0.86f, TOP_W, TOP_H, C2D_Color32(5, 4, 8, bgA));
    ui_draw_sc_z("inv_bg_glow", TOP_W / 2.0f, TOP_H / 2.0f, 1.45f, 0.87f);

    static const char *FS_ZH[5] = { "85% 小", "100% 默认", "115% 中大", "130% 大", "145% 特大" };
    static const char *FS_EN[5] = { "85% Small", "100% Normal", "115% Med-Large", "130% Large", "145% X-Large" };
    static const char *FS_ES[5] = { "85% Pequeño", "100% Normal", "115% Mediano", "130% Grande", "145% Muy grande" };
    const char *fsLabel = (g_lang == LANG_ZH) ? FS_ZH[g_fontSizeIdx] : (g_lang == LANG_ES ? FS_ES[g_fontSizeIdx] : FS_EN[g_fontSizeIdx]);

    if (g_pausePage == 0) {
        /* Authentic minimalist Hollow Knight: Silksong pause menu */
        extra_draw("spool_fleur", TOP_W / 2.0f, 45.0f, 0.68f, 0.88f);
        ui_draw_sc_z("inv_divider", TOP_W / 2.0f, 68.0f, 1.55f, 0.88f);

        const char *c0 = ss_tr("MainMenu", "PAUSE_CONTINUE");
        const char *c1 = ss_tr("MainMenu", "PAUSE_OPTIONS");
        const char *c2 = ss_tr("MainMenu", "PAUSE_MAIN");
        if (!c0 || !c0[0]) c0 = (g_lang == LANG_ZH) ? "继续" : (g_lang == LANG_ES ? "Continuar" : "Continue");
        if (!c1 || !c1[0]) c1 = (g_lang == LANG_ZH) ? "选项" : (g_lang == LANG_ES ? "Opciones" : "Options");
        if (!c2 || !c2[0]) c2 = (g_lang == LANG_ZH) ? "退出至菜单" : (g_lang == LANG_ES ? "Salir al menú" : "Quit to Menu");
        const char *rows[3] = { c0, c1, c2 };

        for (int i = 0; i < 3; i++) {
            float y = 86.0f + i * 28.0f;
            bool sel = (i == g_pauseSel);
            if (sel) {
                float p = 0.56f + 0.05f * sinf(g_uiClock * 6.5f);
                float drift = 2.0f * sinf(g_uiClock * 4.5f);
                ui_draw_sc_z("inv_cursor", TOP_W / 2.0f - 68.0f - drift, y + 8.0f, p, 0.89f);
                ui_draw_sc_z_flip("inv_cursor", TOP_W / 2.0f + 68.0f + drift, y + 8.0f, p, 0.89f, true);
            }
            zh_draw_centered(rows[i], TOP_W / 2.0f, y, sel ? 0.56f : 0.50f,
                             sel ? C2D_Color32(255, 252, 244, 255) : C2D_Color32(182, 176, 184, 215));
        }

        ui_draw_sc_z("inv_divider", TOP_W / 2.0f, 174.0f, 1.55f, 0.88f);
        const char *ft = (g_lang == LANG_ZH) ? "A 确认 · B/START 继续"
                       : (g_lang == LANG_ES ? "A OK · B/START Continuar" : "A Confirm · B/START Resume");
        zh_draw_centered(ft, TOP_W / 2.0f, TOP_H - 26.0f, 0.36f, C2D_Color32(205, 196, 200, 205));
    } else if (g_pausePage == 1) {
        /* Options / Settings */
        const char *title = ss_tr("MainMenu", "MAIN_OPTIONS");
        if (!title || !title[0]) title = (g_lang == LANG_ZH) ? "选项" : (g_lang == LANG_ES ? "Opciones" : "Options");
        zh_draw_centered(title, TOP_W / 2.0f, 16.0f, 0.62f, C2D_Color32(255, 246, 232, 255));
        ui_draw_sc_z("inv_divider", TOP_W / 2.0f, 40.0f, 1.65f, 0.88f);

        char langRow[80], fontRow[80];
        if (g_lang == LANG_ZH) {
            snprintf(langRow, sizeof langRow, "语言：◀ %s ▶", ss_lang_name(g_lang));
            snprintf(fontRow, sizeof fontRow, "字号：◀ %s ▶", fsLabel);
        } else if (g_lang == LANG_ES) {
            snprintf(langRow, sizeof langRow, "Idioma: ◀ %s ▶", ss_lang_name(g_lang));
            snprintf(fontRow, sizeof fontRow, "Fuente: ◀ %s ▶", fsLabel);
        } else {
            snprintf(langRow, sizeof langRow, "Language: ◀ %s ▶", ss_lang_name(g_lang));
            snprintf(fontRow, sizeof fontRow, "Font Size: ◀ %s ▶", fsLabel);
        }
        const char *rows[5];
        rows[0] = langRow;
        rows[1] = fontRow;
        rows[2] = (g_lang == LANG_ZH) ? "键位设置" : (g_lang == LANG_ES ? "Controles" : "Key Bindings");
        rows[3] = (g_lang == LANG_ZH) ? "章节选择" : (g_lang == LANG_ES ? "Capítulos" : "Chapters");
        rows[4] = (g_lang == LANG_ZH) ? "返回"     : (g_lang == LANG_ES ? "Volver"    : "Back");

        for (int i = 0; i < 5; i++) {
            float y = 56.0f + i * 28.0f;
            bool sel = (i == g_optSel);
            if (sel) {
                float p = 0.56f + 0.05f * sinf(g_uiClock * 6.5f);
                ui_draw_sc_z("inv_cursor", 68.0f, y + 8.0f, p, 0.89f);
                ui_draw_sc_z_flip("inv_cursor", TOP_W - 68.0f, y + 8.0f, p, 0.89f, true);
            }
            zh_draw_centered(rows[i], TOP_W / 2.0f, y, sel ? 0.50f : 0.46f,
                             sel ? C2D_Color32(255, 252, 244, 255) : C2D_Color32(188, 182, 192, 218));
        }
        ui_draw_sc_z("inv_divider", TOP_W / 2.0f, TOP_H - 30.0f, 1.65f, 0.88f);
        const char *ft = (g_lang == LANG_ZH) ? "↑/↓ 选择 · ◀/▶ 调整 · A 确认 · B 返回"
                       : (g_lang == LANG_ES ? "↑/↓ Elegir · ◀/▶ Ajustar · A OK · B Volver" : "↑/↓ Select · ◀/▶ Adjust · A OK · B Back");
        zh_draw_centered(ft, TOP_W / 2.0f, TOP_H - 24.0f, 0.36f, C2D_Color32(205, 196, 200, 210));
    } else {
        /* Key Bindings */
        const char *title = (g_lang == LANG_ZH) ? "键位设置" : (g_lang == LANG_ES ? "Controles" : "Key Bindings");
        zh_draw_centered(title, TOP_W / 2.0f, 10.0f, 0.58f, C2D_Color32(255, 246, 232, 255));
        ui_draw_sc_z("inv_divider", TOP_W / 2.0f, 34.0f, 1.65f, 0.88f);

        static const char *ACT_ZH[ACT_COUNT] = { "跳跃", "攻击 / 蓄力", "缚丝回血", "冲刺 / 疾跑", "灵丝技", "特殊能力", "红工具" };
        static const char *ACT_EN[ACT_COUNT] = { "Jump", "Attack / Charge", "Bind (Heal)", "Dash / Sprint", "Silk Skill", "Ability", "Red Tool" };
        static const char *ACT_ES[ACT_COUNT] = { "Saltar", "Atacar / Cargar", "Atar (Curar)", "Impulso", "Habilidad", "Especial", "Herramienta" };

        for (int i = 0; i < ACT_COUNT + 1; i++) {
            float y = 42.0f + i * 21.0f;
            bool sel = (i == g_bindSel);
            if (sel) {
                C2D_DrawRectSolid(42.0f, y - 1.0f, 0.875f, TOP_W - 84.0f, 18.0f,
                                  (g_rebindWait && i < ACT_COUNT) ? C2D_Color32(145, 72, 24, 185) : C2D_Color32(95, 24, 34, 145));
                float p = 0.52f + 0.05f * sinf(g_uiClock * 7.0f);
                ui_draw_sc_z("inv_cursor", 54.0f, y + 8.0f, p, 0.89f);
            }
            if (i < ACT_COUNT) {
                const char *an = (g_lang == LANG_ZH) ? ACT_ZH[i] : (g_lang == LANG_ES ? ACT_ES[i] : ACT_EN[i]);
                zh_draw(an, 72.0f, y + 1.0f, 0.42f, sel ? C2D_Color32(255, 250, 240, 255) : C2D_Color32(200, 194, 205, 225));
                char kb[32];
                if (g_rebindWait && sel) snprintf(kb, sizeof kb, "[ ... ]");
                else snprintf(kb, sizeof kb, "◀  [%s]  ▶", key_btn_name(g_binds[i]));
                zh_draw(kb, TOP_W - 142.0f, y + 1.0f, 0.42f,
                        (g_rebindWait && sel) ? C2D_Color32(255, 220, 120, 255) : (sel ? C2D_Color32(255, 244, 205, 255) : C2D_Color32(220, 212, 196, 225)));
            } else {
                const char *rst = (g_lang == LANG_ZH) ? "恢复默认键位" : (g_lang == LANG_ES ? "Restablecer controles" : "Reset to Defaults");
                zh_draw_centered(rst, TOP_W / 2.0f, y + 1.0f, 0.42f, sel ? C2D_Color32(255, 232, 190, 255) : C2D_Color32(195, 185, 185, 220));
            }
        }
        ui_draw_sc_z("inv_divider", TOP_W / 2.0f, TOP_H - 28.0f, 1.65f, 0.88f);
        const char *ft = g_rebindWait
            ? ((g_lang == LANG_ZH) ? "请按下新按键 (START 取消 · 冲突自动互换)" : (g_lang == LANG_ES ? "Pulsa tecla nueva (START cancelar)" : "Press new button (START cancel · auto-swap)"))
            : ((g_lang == LANG_ZH) ? "A 录入 · ◀/▶ 切换 · B 返回 (自动互换冲突键)" : (g_lang == LANG_ES ? "A Asignar · ◀/▶ Cambiar · B Volver" : "A Rebind · ◀/▶ Cycle · B Back (auto-swap)"));
        zh_draw_centered(ft, TOP_W / 2.0f, TOP_H - 22.0f, 0.34f, C2D_Color32(205, 196, 200, 210));
    }
}

static void draw_top(void) {
    float cx = camx, cy = camy;
    if (g_shakeT > 0) {
        cx += sinf(g_uiClock * 90.0f) * 0.35f;
        cy += cosf(g_uiClock * 110.0f) * 0.25f;
    }

    draw_room_backdrop(cx);
    room_draw_layers(&R, cx, cy, false);
    // Real mid-ground props: RestBenches and Cuttable Grass (opening cage is already baked in tut_01.lyr!)
    int fBench = spr_named(&S_PROPS, "bench");
    for (int i = 0; i < R.nbenches; i++) {
        float bx = (R.benches[i].x - cx) * PPU + TOP_W / 2.0f;
        float by = (cy - R.benches[i].y) * PPU + TOP_H / 2.0f;
        if (fBench >= 0) spr_draw(&S_PROPS, fBench, bx, by, false);
        if (fabsf(P.x - R.benches[i].x) < 2.2f && fabsf(P.y - R.benches[i].y) < 2.5f && !D.open) {
            const char *bh = (g_lang == LANG_ZH) ? "↑ 休息存档" : (g_lang == LANG_ES ? "↑ Descansar" : "↑ Rest");
            zh_draw_centered(bh, bx, by - 28.0f, 0.48f, C2D_Color32(255, 248, 220, 255));
        }
    }
    int fGrass = spr_named(&S_PROPS, "grass");
    if (fGrass >= 0) {
        for (int i = 0; i < R.ngrass; i++) {
            if (R.grass[i].cut) continue;
            float gx = (R.grass[i].x - cx) * PPU + TOP_W / 2.0f;
            float gy = (cy - R.grass[i].y) * PPU + TOP_H / 2.0f;
            if (gx < -20 || gx > TOP_W + 20 || gy < -20 || gy > TOP_H + 20) continue;
            spr_draw(&S_PROPS, fGrass, gx, gy, (i & 1) != 0);
        }
    }
    for (int i = 0; i < g_nEnemies; i++) draw_enemy(&g_enemies[i], cx, cy);
    // Draw uncollected ability/crest pickups & world collectibles dynamically (vanish immediately when collected!)
    for (int i = 0; i < R.npickups; i++) {
        if (R.pickups[i].collected) continue;
        const char *pk = R.pickups[i].kind;
        bool isAbility = (!strncmp(pk, "has", 3) || !strncmp(pk, "skill_", 6));
        bool isBerry = !strcmp(pk, "moss_berry");
        bool isSpool = !strcmp(pk, "spool_fragment");
        bool isHeart = !strcmp(pk, "mask_shard");
        float px = (R.pickups[i].x - cx) * PPU + TOP_W / 2.0f;
        float py = (cy - R.pickups[i].y) * PPU + TOP_H / 2.0f + sinf(g_uiClock * 3.5f + i) * ((isAbility || isSpool || isHeart) ? 2.5f : 1.0f);
        if (px < -32 || px > TOP_W + 32 || py < -32 || py > TOP_H + 32) continue;
        int fww = spr_named(&S_COLLECT, "white_wave");
        if (isAbility) {
            if (fww >= 0) collect_draw_idx(fww, px, py, 0.45f + 0.12f * sinf(g_uiClock * 3.0f + i), 0.52f);
            hud_silk_draw("bind_orb_5", px, py, 0.52f + 0.05f * sinf(g_uiClock * 5.0f));
            draw_shiny_fx(px, py, i * 0.50f, 1.0f);
        } else if (isBerry) {
            int cfi = spr_named(&S_COLLECT, "moss_berry");
            if (cfi >= 0) collect_draw_idx(cfi, px, py, 0.90f, 0.54f);
            draw_shiny_fx(px, py - 2.0f, i * 0.73f, 0.70f);
        } else if (isSpool) {
            if (fww >= 0) collect_draw_idx(fww, px, py, 0.48f + 0.10f * sinf(g_uiClock * 3.5f + i), 0.52f);
            int cfi = spr_named(&S_COLLECT, "world_spool");
            if (cfi >= 0) collect_draw_idx(cfi, px, py, 0.90f, 0.54f);
            draw_shiny_fx(px, py, i * 0.65f, 0.85f);
        } else if (isHeart) {
            if (fww >= 0) collect_draw_idx(fww, px, py, 0.46f + 0.10f * sinf(g_uiClock * 3.5f + i), 0.52f);
            int cfi = spr_named(&S_COLLECT, "world_heart");
            if (cfi >= 0) collect_draw_idx(cfi, px, py, 0.90f, 0.54f);
            draw_shiny_fx(px, py, i * 0.65f, 0.85f);
        } else {
            if (fww >= 0) collect_draw_idx(fww, px, py, 0.36f + 0.08f * sinf(g_uiClock * 3.2f + i), 0.52f);
            int cfi = spr_named(&S_COLLECT, "shiny_idle");
            if (cfi >= 0) collect_draw_idx(cfi, px, py, 0.75f + 0.08f * sinf(g_uiClock * 4.0f + i), 0.54f);
            draw_shiny_fx(px, py, i * 0.73f, 0.90f);
        }
        if (fabsf(P.x - R.pickups[i].x) < 2.6f && fabsf((P.y + 1.0f) - R.pickups[i].y) < 2.8f && !D.open && !g_pauseOpen) {
            char berryHint[64];
            if (isBerry) {
                const char *ak = key_btn_name(g_binds[ACT_ATTACK]);
                if (g_lang == LANG_ZH)      snprintf(berryHint, sizeof berryHint, "%s 砍落 / ↑ 拾取苔莓", ak);
                else if (g_lang == LANG_ES) snprintf(berryHint, sizeof berryHint, "%s/↑ Baya de musgo", ak);
                else                        snprintf(berryHint, sizeof berryHint, "%s/↑ Mossberry", ak);
            }
            const char *ph =
                isBerry ? berryHint
                : !strcmp(pk, "spool_fragment") ? ((g_lang == LANG_ZH) ? "↑ 拾取线轴碎片" : (g_lang == LANG_ES ? "↑ Fragmento de carrete" : "↑ Spool Fragment"))
                : !strcmp(pk, "mask_shard")     ? ((g_lang == LANG_ZH) ? "↑ 拾取面具碎片" : (g_lang == LANG_ES ? "↑ Fragmento de máscara" : "↑ Mask Shard"))
                : !strcmp(pk, "needle_upgrade") ? ((g_lang == LANG_ZH) ? "↑ 强化骨针" : (g_lang == LANG_ES ? "↑ Mejorar aguja" : "↑ Upgrade Needle"))
                : !strcmp(pk, "memory_locket")  ? ((g_lang == LANG_ZH) ? "↑ 拾取记忆挂坠" : (g_lang == LANG_ES ? "↑ Medallón de memoria" : "↑ Memory Locket"))
                : !strcmp(pk, "craftmetal")     ? ((g_lang == LANG_ZH) ? "↑ 拾取工艺金属" : (g_lang == LANG_ES ? "↑ Metal artesanal" : "↑ Craftmetal"))
                : !strcmp(pk, "simple_key")     ? ((g_lang == LANG_ZH) ? "↑ 拾取简单钥匙" : (g_lang == LANG_ES ? "↑ Llave simple" : "↑ Simple Key"))
                : !strcmp(pk, "rosary_bundle")  ? ((g_lang == LANG_ZH) ? "↑ 拾取念珠串" : (g_lang == LANG_ES ? "↑ Sarta de rosarios" : "↑ Rosary Bundle"))
                : !strcmp(pk, "shard_bundle")   ? ((g_lang == LANG_ZH) ? "↑ 拾取碎片包" : (g_lang == LANG_ES ? "↑ Paquete de fragmentos" : "↑ Shard Bundle"))
                : !strcmp(pk, "relic")          ? ((g_lang == LANG_ZH) ? "↑ 拾取遗物" : (g_lang == LANG_ES ? "↑ Reliquia" : "↑ Relic"))
                : ((g_lang == LANG_ZH) ? "↑ 习得能力" : (g_lang == LANG_ES ? "↑ Obtener" : "↑ Acquire"));
            zh_draw_centered(ph, px, py - 24.0f, 0.46f, C2D_Color32(255, 248, 225, 255));
        }
    }
    // Draw interactive Mechanisms (Chest closed/opened, Lever, Toll Machine, Wishboard, Lost Flea)
    for (int i = 0; i < R.nmechs; i++) {
        MechObj *m = &R.mechs[i];
        if (m->triggered && m->kind != 3 && m->kind != 0) continue;
        float mx = (m->x - cx) * PPU + TOP_W / 2.0f;
        float my = (cy - m->y - 0.3f) * PPU + TOP_H / 2.0f;
        if (mx < -40 || mx > TOP_W + 40 || my < -40 || my > TOP_H + 40) continue;
        if (m->kind == 0) {
            int cfi = spr_named(&S_COLLECT, m->triggered ? "chest_opened" : "chest_closed");
            if (cfi >= 0) collect_draw_idx(cfi, mx, my, 0.90f, 0.51f);
            if (!m->triggered) draw_shiny_fx(mx, my - 4.0f, i * 0.91f, 0.75f);
        } else if (m->kind == 4) {
            float bob = sinf(g_uiClock * 5.0f + i) * 2.0f;
            int ffi = spr_named(&S_COLLECT, "flea_0");
            if (ffi >= 0) collect_draw_idx(ffi, mx, my + bob, 0.90f, 0.53f);
            draw_shiny_fx(mx, my - 3.0f, i * 0.91f, 0.70f);
        } else {
            draw_shiny_fx(mx, my, i * 0.91f, 0.80f);
        }
        if (!m->triggered || m->kind == 3) {
            if (fabsf(P.x - m->x) < 2.8f && fabsf(P.y - m->y) < 3.0f && !D.open && !g_shopOpen && !g_bellwayOpen && !g_pauseOpen) {
                const char *ak = key_btn_name(g_binds[ACT_ATTACK]);
                char mhBuf[64];
                const char *mh = mhBuf;
                if (m->kind == 0) {
                    if (g_lang == LANG_ZH)      snprintf(mhBuf, sizeof mhBuf, "%s 砍开宝箱", ak);
                    else if (g_lang == LANG_ES) snprintf(mhBuf, sizeof mhBuf, "%s Abrir cofre", ak);
                    else                        snprintf(mhBuf, sizeof mhBuf, "%s Open Chest", ak);
                } else if (m->kind == 1) {
                    if (g_lang == LANG_ZH)      snprintf(mhBuf, sizeof mhBuf, "%s 扳动拉杆", ak);
                    else if (g_lang == LANG_ES) snprintf(mhBuf, sizeof mhBuf, "%s Palanca", ak);
                    else                        snprintf(mhBuf, sizeof mhBuf, "%s Pull Lever", ak);
                } else if (m->kind == 2) {
                    mh = (g_lang == LANG_ZH) ? "↑ 投币机 (30念珠)" : (g_lang == LANG_ES ? "↑ Peaje (30)" : "↑ Toll (30)");
                } else if (m->kind == 3) {
                    mh = (g_lang == LANG_ZH) ? "↑ 许愿板" : (g_lang == LANG_ES ? "↑ Tablón" : "↑ Wishboard");
                } else {
                    if (g_lang == LANG_ZH)      snprintf(mhBuf, sizeof mhBuf, "%s 解救跳蚤", ak);
                    else if (g_lang == LANG_ES) snprintf(mhBuf, sizeof mhBuf, "%s Rescatar pulga", ak);
                    else                        snprintf(mhBuf, sizeof mhBuf, "%s Rescue Flea", ak);
                }
                zh_draw_centered(mh, mx, my - 24.0f, 0.46f, C2D_Color32(255, 248, 225, 255));
            }
        }
    }
    // Draw active Silk Skill projectiles (Silkspear / Pale Nails)
    for (int i = 0; i < MAX_PROJ; i++) {
        if (!g_proj[i].active) continue;
        float px = (g_proj[i].x - cx) * PPU + TOP_W / 2.0f;
        float py = (cy - g_proj[i].y) * PPU + TOP_H / 2.0f;
        ui_draw_sc("inv_needle", px, py, g_proj[i].kind == 0 ? 0.70f : 0.45f);
    }
    // Draw interactive small room props (Rosary strings, Shell Shard fossils, Breakables, Pogo Bouncers, Lanterns, Lore Tablets)
    for (int i = 0; i < R.nprops; i++) {
        RoomProp *pr = &R.props[i];
        if (pr->broken && pr->kind != 1) continue;
        float sx = (pr->x - cx) * PPU + TOP_W / 2.0f;
        float sy = (cy - pr->y) * PPU + TOP_H / 2.0f;
        if (sx < -32 || sx > TOP_W + 32 || sy < -32 || sy > TOP_H + 32) continue;
        C2D_ImageTint ptint;
        const C2D_ImageTint *usePt = NULL;
        if (pr->flashT > 0.0f) { C2D_PlainImageTint(&ptint, C2D_Color32(255, 255, 255, 255), 0.85f); usePt = &ptint; }
        if (pr->kind == 0) {
            int rf = spr_named(&S_COLLECT, "world_rosary");
            if (rf >= 0) {
                const Frame *f0 = &S_COLLECT.frames[rf];
                float rsc = 0.85f;
                C2D_DrawImageAt(f0->img, floorf(sx + f0->ox * rsc), floorf(sy - 6.0f + f0->oy * rsc), 0.51f, usePt, rsc, rsc);
                C2D_DrawImageAt(f0->img, floorf(sx + f0->ox * 0.92f), floorf(sy + f0->oy * 0.92f), 0.51f, usePt, 0.92f, 0.92f);
                C2D_DrawImageAt(f0->img, floorf(sx + f0->ox * 0.80f), floorf(sy + 6.0f + f0->oy * 0.80f), 0.51f, usePt, 0.80f, 0.80f);
            } else {
                ui_draw_sc("inv_rosary", sx, sy - 6.0f, 0.58f);
                ui_draw_sc("inv_rosary", sx, sy,        0.64f);
                ui_draw_sc("inv_rosary", sx, sy + 6.0f, 0.54f);
            }
        } else if (pr->kind == 1) {
            int ff = spr_named(&S_COLLECT, pr->broken ? "fossil_broken" : "fossil_intact");
            if (ff >= 0) {
                const Frame *f1 = &S_COLLECT.frames[ff];
                C2D_DrawImageAt(f1->img, floorf(sx + f1->ox * 0.80f), floorf(sy + f1->oy * 0.80f), 0.51f, usePt, 0.80f, 0.80f);
            } else if (!pr->broken) {
                ui_draw_sc("inv_shard", sx - 3.0f, sy,        0.72f);
                ui_draw_sc("inv_shard", sx + 4.0f, sy - 3.0f, 0.60f);
            }
        } else if (pr->kind == 2) {
            // Breakable prop artwork is baked in the room layer; add only subtle hit flash when struck
            if (pr->flashT > 0) draw_glow(sx, sy, 0.52f, 0.45f, 255, 245, 210, 140);
        } else if (pr->kind == 3) {
            // Pogo bouncer artwork is baked in the room layer; add subtle pulsing pogo glint (no UI icon!)
            u8 ga = (u8)(68 + 28 * sinf(g_uiClock * 4.5f + i) + (pr->flashT > 0 ? 95 : 0));
            draw_glow(sx, sy, 0.52f, 0.36f, 255, 246, 210, ga);
        } else if (pr->kind == 4) {
            u8 ga = (u8)(88 + 26 * sinf(g_uiClock * 3.5f + i) + (pr->flashT > 0 ? 75 : 0));
            draw_glow(sx, sy, 0.50f, 0.55f, 255, 222, 138, ga);
        } else if (pr->kind == 5) {
            // Lore tablet artwork is baked in the room layer; add soft parchment shimmer + inspect prompt
            draw_glow(sx, sy - 4.0f, 0.50f, 0.42f, 240, 236, 210, (u8)(55 + 22 * sinf(g_uiClock * 2.5f + i)));
            if (fabsf(P.x - pr->x) < 2.6f && fabsf(P.y - pr->y) < 2.8f && !D.open && !g_shopOpen) {
                const char *lh = (g_lang == LANG_ZH) ? "↑ 阅读" : (g_lang == LANG_ES ? "↑ Leer" : "↑ Inspect");
                zh_draw_centered(lh, sx, sy - 24.0f, 0.46f, C2D_Color32(255, 248, 225, 255));
            }
        }
    }
    // Draw Death Silk Cocoon if active in this room (100% authentic Silksong white woven Silk Cocoon!)
    if (g_cocoonActive && !strcmp(g_cocoonRoom, R.id)) {
        float bob = sinf(g_uiClock * 3.2f) * 3.5f;
        float sx = (g_cocoonX - cx) * PPU + TOP_W / 2.0f;
        float sy = (cy - g_cocoonY) * PPU + TOP_H / 2.0f + bob;
        if (sx >= -32 && sx <= TOP_W + 32 && sy >= -48 && sy <= TOP_H + 48) {
            draw_glow(sx, sy, 0.52f, 0.68f + 0.10f * sinf(g_uiClock * 4.5f), 255, 253, 245, 145);
            cocoon_draw(g_cocoonRosaries > 0 ? "silk_cocoon_rosary" : "silk_cocoon", sx, sy, 0.95f);
        }
    }
    // Render active Boss Arena Battle Gates & falling Stalactite Rocks
    if (g_arenaLocked) {
        float gxL = (g_arenaMinX - cx) * PPU + TOP_W / 2.0f;
        float gxR = (g_arenaMaxX - cx) * PPU + TOP_W / 2.0f;
        float gyB = (cy - g_arenaFloorY) * PPU + TOP_H / 2.0f;
        float gh = 96.0f;
        if (gxL > -24 && gxL < TOP_W + 24) {
            C2D_DrawRectSolid(floorf(gxL - 4), floorf(gyB - gh), 0.58f, 8, gh, C2D_Color32(55, 68, 52, 235));
            C2D_DrawRectSolid(floorf(gxL - 2), floorf(gyB - gh), 0.59f, 4, gh, C2D_Color32(145, 175, 130, 210));
        }
        if (gxR > -24 && gxR < TOP_W + 24) {
            C2D_DrawRectSolid(floorf(gxR - 4), floorf(gyB - gh), 0.58f, 8, gh, C2D_Color32(55, 68, 52, 235));
            C2D_DrawRectSolid(floorf(gxR - 2), floorf(gyB - gh), 0.59f, 4, gh, C2D_Color32(145, 175, 130, 210));
        }
    }
    for (int i = 0; i < MAX_BOSS_ROCKS; i++) {
        BossRock *rk = &g_bossRocks[i];
        if (!rk->active) continue;
        float rx = (rk->x - cx) * PPU + TOP_W / 2.0f;
        float ry = (cy - rk->y) * PPU + TOP_H / 2.0f;
        if (rx < -24 || rx > TOP_W + 24 || ry < -24 || ry > TOP_H + 24) continue;
        if (rk->anticT > 0) draw_glow(rx, ry, 0.58f, 0.45f, 235, 248, 210, 150);
        else {
            int fi = spr_named(&S_ENEMY, "boss_chunk_0");
            if (fi >= 0) spr_draw(&S_ENEMY, fi, rx, ry, (i & 1) != 0);
            else C2D_DrawRectSolid(floorf(rx - 5), floorf(ry - 6), 0.59f, 10, 12, C2D_Color32(125, 145, 115, 255));
        }
    }
    for (int i = 0; i < MAX_ESHOTS; i++) {
        EnemyShot *s = &g_eshots[i];
        if (!s->active) continue;
        float sx = (s->x - cx) * PPU + TOP_W / 2.0f;
        float sy = (cy - s->y) * PPU + TOP_H / 2.0f;
        if (sx < -16 || sx > TOP_W + 16 || sy < -16 || sy > TOP_H + 16) continue;
        draw_glow(sx, sy, 0.60f, 0.28f, 255, 190, 110, 210);
        C2D_DrawRectSolid(floorf(sx - 3), floorf(sy - 3), 0.61f, 6, 6, C2D_Color32(255, 235, 180, 255));
    }
    // World Silk Buds / Spools: artwork is already baked into the room layer; add only subtle luminous silk shimmer
    for (int i = 0; i < R.nspools; i++) {
        if (R.spools[i].broken) continue;
        float sx = (R.spools[i].x - cx) * PPU + TOP_W / 2.0f;
        float sy = (cy - R.spools[i].y) * PPU + TOP_H / 2.0f;
        if (sx < -24 || sx > TOP_W + 24 || sy < -32 || sy > TOP_H + 32) continue;
        draw_glow(sx, sy, 0.52f, 0.34f, 255, 253, 245, (u8)(62 + 24 * sinf(g_uiClock * 4.0f + i)));
    }
    // Draw UP-to-Enter prompt for interactable background doorways ("door*") with real interior labels
    if (!g_arenaLocked && !D.open && !g_shopOpen && !g_wishWallOpen && !g_bellhomeDeskOpen) {
        for (int i = 0; i < R.ngates; i++) {
            Gate *g = &R.gates[i];
            if (!g->target[0] || strncmp(g->name, "door", 4) != 0) continue;
            if (P.x >= g->x0 - 1.2f && P.x <= g->x1 + 1.2f && P.y >= g->y0 - 1.0f && P.y <= g->y1 + 1.5f) {
                char tgt[48], ent[40];
                resolve_gate_full(R.id, g->name, g->target, g->entry, tgt, sizeof tgt, ent, sizeof ent);
                float dxp = ((g->x0 + g->x1) * 0.5f - cx) * PPU + TOP_W / 2.0f;
                float dyp = (cy - (g->y1 + 0.8f)) * PPU + TOP_H / 2.0f;
                const char *dh = (g_lang == LANG_ZH) ? "↑ 进入" : (g_lang == LANG_ES ? "↑ Entrar" : "↑ Enter");
                if (!strcmp(tgt, "belltown_room_spare"))      dh = (g_lang == LANG_ZH) ? "↑ 进入：大黄蜂钟居" : "↑ Enter: Bellhome";
                else if (!strcmp(tgt, "belltown_room_pinsmith")) dh = (g_lang == LANG_ZH) ? "↑ 进入：针匠工坊" : "↑ Enter: Pinsmith";
                else if (!strcmp(tgt, "belltown_room_relic")) dh = (g_lang == LANG_ZH) ? "↑ 进入：遗物小屋" : "↑ Enter: Relic Seeker";
                else if (!strcmp(tgt, "belltown_basement"))   dh = (g_lang == LANG_ZH) ? "↑ 进入：钟心地下室" : "↑ Enter: Basement";
                else if (!strcmp(tgt, "bay_shop"))            dh = (g_lang == LANG_ZH) ? "↑ 进入：海湾商店" : "↑ Enter: Bay Shop";
                else if (!strcmp(tgt, "bay_house"))           dh = (g_lang == LANG_ZH) ? "↑ 进入：盐沫小屋" : "↑ Enter: Bay House";
                else if (!strcmp(tgt, "room_forge"))          dh = (g_lang == LANG_ZH) ? "↑ 进入：熔炉工坊" : "↑ Enter: Deep Forge";
                zh_draw_centered(dh, dxp, dyp, 0.48f, C2D_Color32(255, 248, 225, 255));
                break;
            }
        }
    }
    // Draw Authentic Wish Walls (bonetown / belltown / song_enclave)
    for (int wb = 0; wb < NUM_WISH_BOARDS; wb++) {
        if (strcmp(WISH_BOARDS[wb].room, R.id) != 0) continue;
        float wx = (WISH_BOARDS[wb].x - cx) * PPU + TOP_W / 2.0f;
        float wy = (cy - WISH_BOARDS[wb].y - 1.6f) * PPU + TOP_H / 2.0f;
        if (wx > -40.0f && wx < TOP_W + 40.0f) {
            bool hasReady = false;
            for (int qi = 0; qi < NUM_QUESTS; qi++) {
                if (wishwall_shows_quest(wb, qi) && quest_can_turn_in(qi)) { hasReady = true; break; }
            }
            float pulse = 0.55f + 0.20f * sinf(g_uiClock * 4.5f);
            draw_glow(wx, wy, 0.55f, 0.42f * pulse, hasReady ? 255 : 230, hasReady ? 225 : 195, hasReady ? 120 : 145, hasReady ? 175 : 115);
            ui_draw_sc_z("map_pin", wx, wy - 6.0f, 0.65f, 0.61f);
            if (!D.open && !g_shopOpen && !g_wishWallOpen && !g_bellhomeDeskOpen && !g_menuOpen && g_questBannerT <= 0.0f && fabsf(P.x - WISH_BOARDS[wb].x) < 2.8f && fabsf(P.y - WISH_BOARDS[wb].y) < 3.0f) {
                const char *wh = hasReady
                    ? ((g_lang == LANG_ZH) ? "↑ 祈愿墙 (可交付!)" : "↑ Wish Wall (Ready!)")
                    : ((g_lang == LANG_ZH) ? "↑ 查看祈愿墙" : "↑ Inspect Wish Wall");
                zh_draw_centered(wh, wx, wy - 22.0f, 0.46f, hasReady ? C2D_Color32(255, 240, 150, 255) : C2D_Color32(255, 248, 225, 255));
            }
        }
    }
    // Draw Ventrica Tube terminals (Fast Travel.txt)
    for (int ti = 0; ti < NUM_TUBES; ti++) {
        if (strcmp(TUBES[ti].room, R.id) != 0) continue;
        float tx = (TUBES[ti].x - cx) * PPU + TOP_W / 2.0f;
        float ty = (cy - TUBES[ti].y - 1.4f) * PPU + TOP_H / 2.0f;
        if (tx > -36.0f && tx < TOP_W + 36.0f) {
            draw_glow(tx, ty, 0.54f, 0.42f, 245, 205, 115, 130);
            ui_draw_sc_z("tool_ring", tx, ty, 0.60f, 0.61f);
            if (!D.open && !g_shopOpen && !g_tubeOpen && !g_subOpen && !g_menuOpen && g_questBannerT <= 0.0f && fabsf(P.x - TUBES[ti].x) < 2.8f && fabsf(P.y - TUBES[ti].y) < 3.5f) {
                zh_draw_centered((g_lang == LANG_ZH) ? "↑ 搭乘圣脉枢管" : "↑ Ventrica Tube", tx, ty - 22.0f, 0.46f, C2D_Color32(255, 236, 165, 255));
            }
        }
    }
    // Draw Bay Submersible docks (Fast Travel.txt)
    for (int si = 0; si < NUM_SUBS; si++) {
        if (strcmp(SUBS[si].room, R.id) != 0) continue;
        float sxp = (SUBS[si].x - cx) * PPU + TOP_W / 2.0f;
        float syp = (cy - SUBS[si].y - 1.4f) * PPU + TOP_H / 2.0f;
        if (sxp > -36.0f && sxp < TOP_W + 36.0f) {
            draw_glow(sxp, syp, 0.54f, 0.44f, 110, 215, 245, 135);
            ui_draw_sc_z("tool_compass", sxp, syp, 0.64f, 0.61f);
            if (!D.open && !g_shopOpen && !g_tubeOpen && !g_subOpen && !g_menuOpen && g_questBannerT <= 0.0f && fabsf(P.x - SUBS[si].x) < 3.0f && fabsf(P.y - SUBS[si].y) < 3.5f) {
                zh_draw_centered((g_lang == LANG_ZH) ? "↑ 搭乘海湾潜艇" : "↑ Bay Submersible", sxp, syp - 22.0f, 0.46f, C2D_Color32(175, 242, 255, 255));
            }
        }
    }
    // Deep Docks Diving Bell <-> Abyss console
    if (!strcmp(R.id, "room_diving_bell") || !strcmp(R.id, "abyss_01")) {
        float bx = !strcmp(R.id, "room_diving_bell") ? 28.5f : 22.0f;
        float by = 6.0f;
        float dxp = (bx - cx) * PPU + TOP_W / 2.0f;
        float dyp = (cy - by - 1.6f) * PPU + TOP_H / 2.0f;
        draw_glow(dxp, dyp, 0.54f, 0.48f, 255, 160, 85, 145);
        ui_draw_sc_z("inv_spell_core", dxp, dyp, 0.56f, 0.61f);
        if (!D.open && !g_shopOpen && !g_menuOpen && g_questBannerT <= 0.0f && fabsf(P.x - bx) < 2.8f && fabsf(P.y - by) < 3.5f) {
            const char *dh = !strcmp(R.id, "room_diving_bell")
                ? ((g_lang == LANG_ZH) ? "↑ 启动潜钟下潜深渊" : "↑ Descend to Abyss")
                : ((g_lang == LANG_ZH) ? "↑ 乘潜钟返回深坞" : "↑ Ascend to Deep Docks");
            zh_draw_centered(dh, dxp, dyp - 22.0f, 0.46f, C2D_Color32(255, 224, 155, 255));
        }
    }
    // Sprintmaster Timed Race markers inside sprintmaster_cave
    if (!strcmp(R.id, "sprintmaster_cave")) {
        float stx = (49.6f - cx) * PPU + TOP_W / 2.0f, sty = (cy - 8.6f) * PPU + TOP_H / 2.0f;
        float fnx = (185.0f - cx) * PPU + TOP_W / 2.0f, fny = (cy - 7.6f) * PPU + TOP_H / 2.0f;
        if (stx > -32 && stx < TOP_W + 32) {
            draw_glow(stx, sty, 0.54f, 0.45f, 255, 210, 95, 150);
            if (!g_raceActive && fabsf(P.x - 49.6f) < 3.2f)
                zh_draw_centered((g_lang == LANG_ZH) ? "↑ 开启纺络竞速 (20秒冲刺至终点!)" : "↑ Start Sprintmaster Race (20s!)", stx, sty - 22.0f, 0.44f, C2D_Color32(255, 238, 145, 255));
        }
        if (fnx > -32 && fnx < TOP_W + 32) {
            draw_glow(fnx, fny, 0.55f, 0.65f, 120, 255, 165, 195);
            zh_draw_centered((g_lang == LANG_ZH) ? "★ 终点 ★" : "★ FINISH ★", fnx, fny - 20.0f, 0.48f, C2D_Color32(165, 255, 185, 255));
        }
    }
    // Draw Hornet's Bellhome (belltown_room_spare) interactive furniture & lacquer decor
    if (!strcmp(R.id, "belltown_room_spare")) {
        if (g_bellhomeMask & (1u << 4)) {
            /* Crimson-Gold Bellhome Lacquer accents */
            float lx = (24.0f - cx) * PPU + TOP_W / 2.0f;
            float ly = (cy - 10.5f) * PPU + TOP_H / 2.0f;
            draw_glow(lx, ly, 0.50f, 1.45f, 220, 75, 85, 68);
        }
        /* Bed (x=18.5), Spa (x=22.0), Materium Desk (x=24.6), Gramophone (x=28.2) */
        struct { float x; bool active; const char *icon; const char *zh, *en; } BH[4] = {
            { 18.5f, true,                         "inv_mask",       "↑ 钟居床铺 · 休息存档", "↑ Bellhome Bed · Rest" },
            { 22.0f, (g_bellhomeMask & (1u<<3))!=0,"tool_brew",      "温泉浴桶 (回复灵丝中)", "Bellhome Spa (Silk+)" },
            { 24.6f, true,                         "inv_backboard",  "↑ 陈列桌 · 遗物与收藏", "↑ Materium & Relic Desk" },
            { 28.2f, (g_bellhomeMask & (1u<<2))!=0,"inv_spell_core", "↑ 留声机 · 切换乐曲",   "↑ Gramophone · Play OST" },
        };
        for (int bi = 0; bi < 4; bi++) {
            if (!BH[bi].active) continue;
            float bx = (BH[bi].x - cx) * PPU + TOP_W / 2.0f;
            float by = (cy - 6.0f - 1.2f) * PPU + TOP_H / 2.0f;
            if (bx < -32.0f || bx > TOP_W + 32.0f) continue;
            draw_glow(bx, by, 0.54f, 0.36f, bi == 1 ? 150 : 255, bi == 1 ? 235 : 220, bi == 1 ? 255 : 160, 105);
            ui_draw_sc_z(BH[bi].icon, bx, by, 0.54f, 0.61f);
            if (!D.open && !g_shopOpen && !g_wishWallOpen && !g_bellhomeDeskOpen && fabsf(P.x - BH[bi].x) < 2.0f) {
                zh_draw_centered((g_lang == LANG_ZH) ? BH[bi].zh : BH[bi].en, bx, by - 22.0f, 0.44f, C2D_Color32(255, 246, 212, 255));
            }
        }
    }
    // Draw real Ladder / Lift shaft sprites + climbable prompt when nearby
    {
        int fLad = spr_named(&S_PROPS, "ladder");
        int fLift = spr_named(&S_PROPS, "lift");
        for (int i = 0; i < R.nladders; i++) {
            LadderBox *lb = &R.ladders[i];
            float lx = (lb->x - cx) * PPU + TOP_W / 2.0f;
            float syTop = (cy - lb->y1) * PPU + TOP_H / 2.0f;
            float syBot = (cy - lb->y0) * PPU + TOP_H / 2.0f;
            if (lx > -48.0f && lx < TOP_W + 48.0f && syBot > -48.0f && syTop < TOP_H + 48.0f) {
                if (fLad >= 0) {
                    const Frame *lf = &S_PROPS.frames[fLad];
                    float stepH = (float)(lf->h > 8 ? lf->h : 48);
                    for (float py = syTop; py < syBot; py += stepH) {
                        float rem = syBot - py;
                        float sySc = (rem < stepH) ? (rem / stepH) : 1.0f;
                        C2D_DrawImageAt(lf->img, floorf(lx - lf->w * 0.5f), floorf(py), 0.48f, NULL, 1.0f, sySc);
                    }
                }
                if ((lb->y1 - lb->y0) > 15.0f && fLift >= 0) {
                    const Frame *pf = &S_PROPS.frames[fLift];
                    float pyPlat = (P.onLadder && fabsf(P.x - lb->x) < 1.5f) ? ((cy - P.y) * PPU + TOP_H / 2.0f) : syBot;
                    C2D_DrawImageAt(pf->img, floorf(lx - pf->w * 0.5f), floorf(pyPlat - pf->h * 0.35f), 0.49f, NULL, 1.0f, 1.0f);
                }
            }
            if (fabsf(P.x - lb->x) < 2.2f && P.y >= lb->y0 - 1.5f && P.y <= lb->y1 + 1.5f && !P.onLadder && !D.open && !g_shopOpen && !g_pauseOpen) {
                float ly = (cy - (P.y + 2.2f)) * PPU + TOP_H / 2.0f;
                const char *lh = ((lb->y1 - lb->y0) > 15.0f)
                    ? ((g_lang == LANG_ZH) ? "↑/↓ 升降梯" : (g_lang == LANG_ES ? "↑/↓ Ascensor" : "↑/↓ Lift"))
                    : ((g_lang == LANG_ZH) ? "↑/↓ 攀爬" : (g_lang == LANG_ES ? "↑/↓ Escalar" : "↑/↓ Climb"));
                zh_draw_centered(lh, lx, ly, 0.46f, C2D_Color32(255, 248, 225, 255));
            }
        }
    }
    // Draw interactive NPCs & Merchants (16 real Silksong NPCs with idle/talk/walk actions & facing!)
    for (int i = 0; i < NUM_NPCS; i++) {
        if (!npc_is_visible(i)) continue;
        const NpcState *st = &g_npcState[i];
        float nx = (st->x - cx) * PPU + TOP_W / 2.0f;
        float groundY = (cy - NPCS[i].y) * PPU + TOP_H / 2.0f;
        float ny = (cy - NPCS[i].y - 1.0f) * PPU + TOP_H / 2.0f;
        bool talking = (D.open || g_shopOpen) && (g_activeNpcIdx == i);
        bool walking = !talking && fabsf(st->vx) > 0.1f;
        int sid = (int)NPCS[i].spriteId;
        char nkey[24];
        if (talking)      snprintf(nkey, sizeof nkey, "npc_%d_t%d", sid, ((int)(st->animT * 5.0f)) & 1);
        else if (walking) snprintf(nkey, sizeof nkey, "npc_%d_w%d", sid, ((int)(st->animT * 6.0f)) & 1);
        else              snprintf(nkey, sizeof nkey, "npc_%d_i%d", sid, ((int)(st->animT * 4.0f)) & 3);
        int nfi = spr_named(&S_NPCS, nkey);
        if (nfi < 0) { snprintf(nkey, sizeof nkey, "npc_%d_i0", sid); nfi = spr_named(&S_NPCS, nkey); }
        if (nfi >= 0) {
            // Sprites are normalized facing right; flipX when facing left
            spr_draw_z(&S_NPCS, nfi, nx, groundY + 2.0f, 0.61f, st->facing < 0);
            if (NPCS[i].isShop) ui_draw_sc_z("inv_rosary", nx, groundY - 48.0f, 0.56f, 0.62f);
        } else if (NPCS[i].isShop) {
            ui_draw_sc("inv_backboard", nx, ny - 2.0f, 0.46f);
            ui_draw_sc("inv_rosary",    nx, ny - 2.0f, 0.92f);
        } else {
            ui_draw_sc("map_pin", nx, ny, 0.85f);
        }
        if (fabsf(P.x - st->x) < 3.0f && fabsf(P.y - NPCS[i].y) < 3.2f &&
            !D.open && !g_shopOpen && !g_wishWallOpen && !g_menuOpen && !g_bellhomeDeskOpen && !g_tubeOpen && !g_subOpen && !g_pauseOpen && g_questBannerT <= 0.0f) {
            const char *hint = NPCS[i].isShop
                ? ((g_lang == LANG_ZH) ? "↑ 对话 · [X] 商店" : (g_lang == LANG_ES ? "↑ Hablar · [X] Tienda" : "↑ Talk · [X] Shop"))
                : ((g_lang == LANG_ZH) ? "↑ 对话" : (g_lang == LANG_ES ? "↑ Hablar" : "↑ Talk"));
            zh_draw_centered(hint, nx, groundY - 58.0f, 0.46f, C2D_Color32(255, 248, 225, 255));
        }
    }
    draw_drops(cx, cy);

    if (P.curAnim >= 0 && !(P.invulnT > 0 && ((int)(g_uiClock * 20.0f) & 1))) {
        const Anim *an = &S_HORNET.anims[P.curAnim];
        int fi = S_HORNET.animFrames[an->first + P.animFrame];
        // Remap near-empty frames in knight.spr (Dash fi=9, HardLand fi=70) so Hornet never flickers invisible
        if (fi == 9) fi = 8;
        else if (fi == 70) fi = 69;
        float sx = (P.x - cx) * PPU + TOP_W / 2.0f;
        float sy = (cy - P.y - 1.56f) * PPU + TOP_H / 2.0f;
        bool poseFront = (g_wakeT > 0.0f || g_faintT > 0.0f ||
                          (P.stateName && (!strcmp(P.stateName, "Wake Up Ground") || !strcmp(P.stateName, "Death"))));
        float hz = poseFront ? 0.63f : 0.50f;
        draw_hero_light(sx, sy + 4.0f);
        spr_draw_z(&S_HORNET, fi, sx, sy, hz, P.facing > 0);
        // Official Bind silk cocoon & orbiting white silk threads while healing!
        if (P.bindT > 0.0f) {
            float prog = 1.0f - (P.bindT / 0.95f);
            if (prog < 0.0f) prog = 0.0f;
            if (prog > 1.0f) prog = 1.0f;
            draw_glow(sx, sy + 2.0f, 0.56f, 0.55f + 0.35f * prog, 255, 254, 248, (u8)(135 + 85 * prog));
            for (int k = 0; k < 4; k++) {
                float a = g_uiClock * 9.0f + k * 1.5708f;
                float r = 16.0f * (1.0f - prog * 0.65f);
                hud_silk_draw("silk_up_4", sx + cosf(a) * r, sy + 2.0f + sinf(a) * r * 0.7f, 0.50f);
            }
        }
        // Real Silksong slash arc effect sprite while slashing
        if (P.slashT > 0.02f) {
            const char *fxn = (P.stateName && !strcmp(P.stateName, "UpSlash")) ? "UpSlashEffect" :
                              (P.stateName && !strcmp(P.stateName, "DownSpike")) ? "DownSlashEffect" :
                              ((P.swingId & 1) ? "SlashEffect" : "SlashEffectAlt");
            int fxAnim = spr_anim(&S_HORNET, fxn);
            if (fxAnim >= 0) {
                const Anim *fa = &S_HORNET.anims[fxAnim];
                float t = 1.0f - (P.slashT / 0.18f);
                int ffi = (int)(t * fa->count);
                if (ffi < 0) ffi = 0;
                if (ffi >= fa->count) ffi = fa->count - 1;
                float fx = sx + P.facing * 20.0f;
                float fy = sy - (fxn[0] == 'U' ? 18.0f : (fxn[0] == 'D' ? -18.0f : 0.0f));
                spr_draw(&S_HORNET, S_HORNET.animFrames[fa->first + ffi], fx, fy, P.facing > 0);
            }
        }
    }
    draw_waters(cx, cy);
    room_draw_layers(&R, cx, cy, true);
    // Draw intact breakable vine walls / rock barriers using EXACT Unity-composited Moss Vine Cluster prefab!
    {
        int fVineFull = spr_named(&S_BARRIER, "vine_wall");
        int fVineDmg  = spr_named(&S_BARRIER, "vine_damaged");
        for (int i = 0; i < R.nbarriers; i++) {
            Barrier *b = &R.barriers[i];
            if (b->broken || fVineFull < 0) continue;
            int fi = (b->hp < b->maxHp && fVineDmg >= 0) ? fVineDmg : fVineFull;
            float bx = (b->x0 + b->x1) * 0.5f + 0.25f;
            float sx = (bx - cx) * PPU + TOP_W / 2.0f;
            if (sx < -60 || sx > TOP_W + 60) continue;
            float openLo = b->y1, openHi = b->y0;
            for (float gy = b->y0; gy <= b->y1; gy += 0.5f) {
                if (!room_solid(&R, (int)floorf(b->x1 + 0.5f), (int)floorf(gy))) {
                    if (gy < openLo) openLo = gy;
                    if (gy > openHi) openHi = gy;
                }
            }
            float midY = (openHi > openLo) ? ((openLo + openHi) * 0.5f) : ((b->y0 + b->y1) * 0.5f);
            float sy = (cy - midY) * PPU + TOP_H / 2.0f;
            C2D_ImageTint bt;
            const C2D_ImageTint *useBt = NULL;
            if (b->flashT > 0) { C2D_PlainImageTint(&bt, C2D_Color32(255, 255, 255, 255), 0.85f); useBt = &bt; }
            else if (b->kind == 1) { C2D_PlainImageTint(&bt, C2D_Color32(180, 175, 190, 255), 0.65f); useBt = &bt; }
            const Frame *vf = &S_BARRIER.frames[fi];
            float spanW = b->x1 - b->x0 + 1.2f;
            float spanH = (openHi > openLo) ? (openHi - openLo + 1.4f) : (b->y1 - b->y0);
            float scX = fmaxf(0.60f, (spanW * PPU) / (float)vf->w);
            float scY = fmaxf(0.55f, (spanH * PPU) / (float)vf->h);
            C2D_DrawImageAt(vf->img, floorf(sx - vf->w * scX * 0.5f), floorf(sy - vf->h * scY * 0.5f), 0.62f, useBt, scX, scY);
        }
    }
    draw_parts(cx, cy);
    draw_vfx(cx, cy);
    // Regional boss arena vertical battle gate bars (real sharedeffects gate sprites per biome!)
    if (g_arenaLocked) {
        const char *gSpr = "gate_bar";
        if (!strncmp(R.id, "tut_", 4) || !strncmp(R.id, "moss", 4)) gSpr = "gate_clover";
        else if (!strncmp(R.id, "shell", 5)) gSpr = "gate_shell";
        else if (!strncmp(R.id, "cog_", 4) || !strncmp(R.id, "song_", 5) || !strncmp(R.id, "library_", 8)) gSpr = "gate_cog";
        else if (!strncmp(R.id, "swamp", 5) || !strncmp(R.id, "dust", 4)) gSpr = "gate_swamp";
        else if (!strncmp(R.id, "coral", 5)) gSpr = "gate_coral";
        if (spr_named(&S_VFX, gSpr) < 0) gSpr = "gate_bar";
        for (int s = 0; s < 2; s++) {
            float gx = (s == 0 ? g_arenaMinX : g_arenaMaxX);
            float sx = (gx - cx) * PPU + TOP_W / 2.0f;
            if (sx < -40 || sx > TOP_W + 40) continue;
            for (int r = 0; r < 6; r++) {
                float sy = (cy - (g_arenaFloorY + 1.0f + r * 2.35f)) * PPU + TOP_H / 2.0f;
                vfx_draw(gSpr, sx, sy, 0.62f, 0.64f, s == 1, 250);
            }
        }
    }
    draw_room_filter();

    // Draw falling/planted Needle during tut_01 Tutorial Intro Cutscene
    if (g_wakeT > 0.0f && g_wakeT >= 1.6f && g_wakeT < 2.6f) {
        float t = fminf(1.0f, (g_wakeT - 1.6f) / 0.45f);
        float nx = ((P.x + 1.4f) - cx) * PPU + TOP_W / 2.0f;
        float ny = (cy - (P.y + 0.6f + (1.0f - t) * 10.0f)) * PPU + TOP_H / 2.0f;
        ui_draw_sc("inv_needle", nx, ny, 0.90f);
    }

    // Floating 100% Authentic Silksong HUD (matches official PC Silksong HUD 1:1!)
    float hdx = stereo_dx(1.18f);
    if (g_wakeT <= 0.0f) {
    int sMax = (P.silkMax > 0) ? P.silkMax : 9;
    bool bindReady = (P.silk >= PD_INIT_BIND_SILK_COST);

    // 1. Official Curved Metallic HUD Frame behind masks (HUD_frame_v020005 1) + Crest Spool Emblem + Bind Orb
    hud_silk_draw("hud_frame", 48.0f + hdx, 20.0f, 0.72f);
    char hcn[16];
    snprintf(hcn, sizeof hcn, "hud_crest_%d", g_crest % 5);
    int hfi = spr_named(&S_UI, hcn);
    if (hfi >= 0) {
        const Frame *hf = &S_UI.frames[hfi];
        C2D_ImageTint ct;
        const C2D_ImageTint *useCt = NULL;
        if (g_crest == 5) { C2D_PlainImageTint(&ct, C2D_Color32(255, 200, 120, 255), 0.45f); useCt = &ct; }
        else if (g_crest == 6) { C2D_PlainImageTint(&ct, C2D_Color32(210, 170, 255, 255), 0.45f); useCt = &ct; }
        else if (g_crest == 7) { C2D_PlainImageTint(&ct, C2D_Color32(120, 235, 225, 255), 0.45f); useCt = &ct; }
        C2D_DrawImageAt(hf->img, floorf(22 + hdx + hf->ox * 0.80f), floorf(20 + hf->oy * 0.80f), 0.72f, useCt, 0.80f, 0.80f);
    }
    if (g_bindOrbT > 0.02f) {
        int oi = (int)(g_bindOrbT * 5.0f);
        if (oi < 0) oi = 0;
        if (oi > 5) oi = 5;
        char obn[20];
        snprintf(obn, sizeof obn, "bind_orb_%d", oi);
        hud_silk_draw(obn, 22.0f + hdx, 20.0f, 0.56f);
    }

    // 2. Official Masks Row
    for (int i = 0; i < P.maxHp; i++) {
        const char *m = (i >= P.hp) ? "hud_mask_empty" : (i < 5 ? "inv_mask" : "hud_mask_blue");
        ui_draw_sc(m, 44 + i * 14 + hdx, 19, 0.86f);
    }

    // 3. Tightly-Wound Official Silksong Spool directly below left emblem (matches reference screenshot 1:1!)
    float spoolX = 18.0f + hdx;
    float spoolY = 36.0f;
    float chunkStep = 3.0f;
    // Left official spool base & cap (Hornet_Spool_0000_cap)
    hud_silk_draw("spool_base", spoolX + 6.0f, spoolY, 0.68f);
    hud_silk_draw("spool_cap", spoolX - 2.0f, spoolY, 0.72f);
    // Horizontal official spindle rod (Hornet_Spool_0002_rod) sized tightly to current sMax!
    int rfi = spr_named(&S_HUDSILK, "spool_rod");
    if (rfi >= 0) {
        const Frame *rf = &S_HUDSILK.frames[rfi];
        float needW = (float)sMax * chunkStep + (sMax > PD_INIT_BIND_SILK_COST ? 6.0f : 3.0f);
        float sx = needW / (float)(rf->w > 0 ? rf->w : 1);
        float sy = 0.72f;
        C2D_DrawImageAt(rf->img, floorf(spoolX), floorf(spoolY - rf->h * sy * 0.5f), 0.71f, NULL, sx, sy);
    }
    // Official Bind threshold notch at chunk #9 ONLY when upgraded beyond 9 (or subtle end-cap at 9)
    float notchX = spoolX + (float)PD_INIT_BIND_SILK_COST * chunkStep + 2.0f;
    if (sMax > PD_INIT_BIND_SILK_COST) {
        hud_silk_draw("spool_notch", notchX, spoolY, 0.68f);
        int extra = sMax - PD_INIT_BIND_SILK_COST;
        for (int e = 0; e < extra; e++) {
            float ex = notchX + 3.0f + e * chunkStep;
            hud_silk_draw("silk_ext_chunk", ex, spoolY, 0.38f);
        }
    }

    // 4. Official Tightly-Packed Silk Chunks winding seamlessly side-by-side (Up = 缠丝, Down = 消耗)
    for (int u = 0; u < sMax && u < 18; u++) {
        float cxp = spoolX + 2.5f + u * chunkStep + (u >= PD_INIT_BIND_SILK_COST ? 3.5f : 0.0f);
        if (g_silkChunkAnim[u] == 1) {
            int f = (int)g_silkChunkT[u];
            if (f < 0) f = 0;
            if (f > 5) f = 5;
            char sn[16]; snprintf(sn, sizeof sn, "silk_up_%d", f);
            hud_silk_draw(sn, cxp, spoolY, 0.58f);
        } else if (g_silkChunkAnim[u] == -1) {
            int f = (int)g_silkChunkT[u];
            if (f < 0) f = 0;
            if (f > 4) f = 4;
            char sn[16]; snprintf(sn, sizeof sn, "silk_dn_%d", f);
            hud_silk_draw(sn, cxp, spoolY, 0.58f);
        } else if (u < P.silk) {
            hud_silk_draw(bindReady ? "silk_up_4" : "silk_up_5", cxp, spoolY, 0.68f);
        }
    }

    // Rosaries & Shards auto-hide during exploration (shown on pickup, in SELECT menu, or in Shop)
    if ((g_currencyT > 0 && !g_wishWallOpen && !g_bellwayOpen && !g_tubeOpen && !g_subOpen && !g_bellhomeDeskOpen) || g_menuOpen || g_shopOpen) {
        char rbuf[16], sbuf[16];
        snprintf(rbuf, sizeof rbuf, "%d", P.rosaries);
        snprintf(sbuf, sizeof sbuf, "%d", P.shards);
        ui_draw_sc("inv_rosary", 44 + hdx, 50, 0.72f);
        zh_draw(rbuf, 56 + hdx, 42, 0.52f, C2D_Color32(255, 245, 235, 240));
        ui_draw_sc("inv_shard", 92 + hdx, 50, 0.72f);
        zh_draw(sbuf, 104 + hdx, 42, 0.52f, C2D_Color32(220, 225, 235, 235));
    }
    } /* end HUD visibility guard */

    // Official Area Entry Title Card (fades in smoothly when entering a new region!)
    if (g_areaBannerT > 0.0f && g_areaTitle[0] && g_wakeT <= 0.0f && !g_menuOpen && !g_shopOpen && !g_wishWallOpen && !g_bellhomeDeskOpen && g_questBannerT <= 0.0f && !D.open) {
        float a = 1.0f;
        if (g_areaBannerT > 2.9f) a = (3.4f - g_areaBannerT) / 0.5f;
        else if (g_areaBannerT < 0.7f) a = g_areaBannerT / 0.7f;
        if (a < 0.0f) a = 0.0f;
        if (a > 1.0f) a = 1.0f;
        u8 al = (u8)(a * 245.0f);
        ui_draw_sc("inv_divider", TOP_W / 2.0f + hdx, 44.0f, 1.15f);
        zh_draw_centered(g_areaTitle, TOP_W / 2.0f + hdx, 50.0f, 0.78f, C2D_Color32(255, 248, 236, al));
        ui_draw_sc("inv_divider", TOP_W / 2.0f + hdx, 74.0f, 1.15f);
    }

    // Authentic Silksong Boss Intro Name Title Card (NO HP bar, just like original Hollow Knight / Silksong!)
    if (g_bossTitleT > 0.0f && g_bossTitleName[0]) {
        float a = 1.0f;
        if (g_bossTitleT > 2.3f) a = (2.8f - g_bossTitleT) / 0.5f;
        else if (g_bossTitleT < 0.6f) a = g_bossTitleT / 0.6f;
        if (a < 0.0f) a = 0.0f;
        if (a > 1.0f) a = 1.0f;
        u8 al = (u8)(a * 250.0f);
        ui_draw_sc("inv_divider", TOP_W - 102.0f + hdx, TOP_H - 54.0f, 0.90f);
        zh_draw_centered(g_bossTitleName, TOP_W - 102.0f + hdx, TOP_H - 46.0f, 0.72f, C2D_Color32(255, 245, 232, al));
        ui_draw_sc("inv_divider", TOP_W - 102.0f + hdx, TOP_H - 22.0f, 0.90f);
    }

    // Steel Soul Mode golden badge + Sprintmaster Race live HUD timer
    if (g_steelSoul && !g_menuOpen && !g_shopOpen) {
        C2D_DrawRectSolid(8.0f, 44.0f, 0.72f, 64.0f, 14.0f, C2D_Color32(24, 20, 12, 195));
        C2D_DrawRectSolid(8.0f, 44.0f, 0.725f, 64.0f, 1.0f, C2D_Color32(238, 212, 140, 225));
        zh_draw_centered((g_lang == LANG_ZH) ? "钢铁之魂" : "STEEL SOUL", 40.0f, 45.0f, 0.30f, C2D_Color32(255, 232, 165, 255));
    }
    if (g_raceActive && !g_menuOpen && !g_shopOpen) {
        C2D_DrawRectSolid(TOP_W * 0.5f - 84.0f, 6.0f, 0.75f, 168.0f, 20.0f, C2D_Color32(22, 14, 18, 218));
        C2D_DrawRectSolid(TOP_W * 0.5f - 84.0f, 6.0f, 0.755f, 168.0f, 1.5f, C2D_Color32(255, 225, 125, 240));
        float remD = fmaxf(0.0f, 185.0f - P.x);
        char rcBuf[64];
        snprintf(rcBuf, sizeof rcBuf, (g_lang == LANG_ZH) ? "竞速 %.1fs  ·  距终点 %.0fm" : "RACE %.1fs · %.0fm", g_raceT, remD);
        zh_draw_centered(rcBuf, TOP_W * 0.5f, 9.0f, 0.38f, g_raceT < 5.0f ? C2D_Color32(255, 115, 115, 255) : C2D_Color32(255, 244, 168, 255));
    }

    // Courier Fragile Parcel Integrity HUD badge (top-right when carrying supplies!)
    if (g_courierHp > 0 && !g_menuOpen && !g_shopOpen && !g_wishWallOpen && !g_bellhomeDeskOpen) {
        C2D_DrawRectSolid(TOP_W - 96.0f, 6.0f, 0.72f, 88.0f, 18.0f, C2D_Color32(24, 14, 18, 205));
        C2D_DrawRectSolid(TOP_W - 96.0f, 6.0f, 0.725f, 88.0f, 1.0f, C2D_Color32(240, 198, 128, 210));
        char cStr[32];
        snprintf(cStr, sizeof cStr, (g_lang == LANG_ZH) ? "易碎包裹 %d/3" : "Parcel %d/3", g_courierHp);
        zh_draw_centered(cStr, TOP_W - 52.0f, 9.0f, 0.34f, g_courierHp == 1 ? C2D_Color32(255, 110, 110, 255) : C2D_Color32(255, 232, 165, 255));
    }

    // Authentic Team Cherry Silksong Floating Ornate Banner (New Objective / New Wish / Wish Granted / Achievement)
    if (g_questBannerT > 0.0f && g_questBannerTitle[0]) {
        const float DUR = 3.8f;
        float t = g_questBannerT;
        float elapsed = DUR - t;
        float a = (elapsed < 0.48f) ? (elapsed / 0.48f) : (t < 0.60f ? (t / 0.60f) : 1.0f);
        if (a < 0.0f) a = 0.0f;
        if (a > 1.0f) a = 1.0f;
        /* Smooth cubic ease-out for alpha & horizontal silk fleur unfurl */
        float ae = a * a * (3.0f - 2.0f * a);
        float u = (elapsed < 0.58f) ? (elapsed / 0.58f) : 1.0f;
        if (u < 0.0f) u = 0.0f;
        if (u > 1.0f) u = 1.0f;
        float invU = 1.0f - u;
        float unfurl = 0.22f + 0.78f * (1.0f - invU * invU * invU);

        bool isGoal = (g_questBannerKind == 0);
        bool isDone = (g_questBannerKind == 2);
        bool isWarn = (g_questBannerKind == 3);
        bool isAch  = (g_questBannerKind == 4);
        bool useGoalArt = (isGoal || isAch);

        u8 al = (u8)(ae * 250.0f);
        float cx = TOP_W * 0.5f;
        float cy = 84.0f - (1.0f - ae) * 6.0f;

        /* Soft feathered dark atmospheric vignette (NO hard rectangle borders!) */
        u8 mistA = (u8)(ae * (isDone ? 182.0f : 168.0f));
        u8 mR = isDone ? 14 : (isAch ? 8 : (isWarn ? 22 : 7));
        u8 mG = isDone ? 10 : (isAch ? 12 : (isWarn ? 6 : 6));
        u8 mB = isDone ? 7  : (isAch ? 18 : (isWarn ? 9 : 11));
        u32 mistMid  = C2D_Color32(mR, mG, mB, mistA);
        u32 mistZero = C2D_Color32(mR, mG, mB, 0);
        C2D_DrawRectangle(0.0f, cy - 64.0f, 0.860f, TOP_W, 32.0f, mistZero, mistZero, mistMid, mistMid);
        C2D_DrawRectSolid(0.0f, cy - 32.0f, 0.860f, TOP_W, 64.0f, mistMid);
        C2D_DrawRectangle(0.0f, cy + 32.0f, 0.860f, TOP_W, 32.0f, mistMid, mistMid, mistZero, mistZero);

        /* Luminous radial silk aura & official Silksong center crest watermark */
        u8 gR = isDone ? 255 : (isAch ? 150 : (isWarn ? 245 : (isGoal ? 250 : 236)));
        u8 gG = isDone ? 206 : (isAch ? 225 : (isWarn ? 105 : (isGoal ? 232 : 226)));
        u8 gB = isDone ? 112 : (isAch ? 255 : (isWarn ? 115 : (isGoal ? 196 : 210)));
        draw_glow(cx, cy - 2.0f, 0.864f, 1.55f * unfurl, gR, gG, gB, (u8)(ae * (isDone ? 96.0f : 62.0f)));
        float embPulse = 1.0f + 0.04f * sinf(g_uiClock * 3.6f);
        u8 embA = (u8)(ae * (isDone ? 88.0f : (isGoal ? 74.0f : 66.0f)));
        extra_draw_xy_tint(useGoalArt ? "goal_crest" : "wish_emblem", cx, cy - 2.0f,
                           1.12f * embPulse, 1.12f * embPulse, 0.868f,
                           C2D_Color32(gR, gG, gB, embA), useGoalArt ? 0.35f : 0.72f);

        /* Official Team Cherry ornate top & bottom filigree fleurs smoothly unfurling */
        u32 fleurCol = isAch  ? C2D_Color32(182, 240, 255, al)
                     : isDone ? C2D_Color32(255, 224, 140, al)
                     : isWarn ? C2D_Color32(255, 138, 138, al)
                     : isGoal ? C2D_Color32(252, 242, 220, al)
                              : C2D_Color32(244, 238, 228, al);
        float fTintBlend = (isDone || isAch || isWarn) ? 0.78f : 0.35f;
        extra_draw_xy_tint(useGoalArt ? "goal_fleur_top" : "wish_fleur_top",
                           cx, cy - 47.0f, 0.90f * unfurl, 0.76f, 0.876f, fleurCol, fTintBlend);
        extra_draw_xy_tint(useGoalArt ? "goal_fleur_bot" : "wish_fleur_bot",
                           cx, cy + 44.0f, 0.88f * unfurl, 0.74f, 0.876f, fleurCol, fTintBlend);

        /* Delicate hairline silk divider beneath the title */
        if (unfurl > 0.35f) {
            u32 lineC = C2D_Color32(gR, gG, gB, (u8)(ae * 135.0f));
            float lw = 112.0f * unfurl;
            C2D_DrawRectSolid(cx - lw, cy + 13.0f, 0.878f, lw * 2.0f, 1.0f, lineC);
        }

        /* 3-tier calligraphic typography with subtle drop shadow */
        const char *hdr = isAch  ? ((g_lang == LANG_ZH) ? "成  就  解  锁" : "ACHIEVEMENT UNLOCKED")
                        : isDone ? ((g_lang == LANG_ZH) ? "祈  愿  达  成" : "WISH GRANTED")
                        : isWarn ? ((g_lang == LANG_ZH) ? "祈  愿  变  动" : "WISH UPDATED")
                        : isGoal ? ((g_lang == LANG_ZH) ? "新  目  标"     : "NEW OBJECTIVE")
                                 : ((g_lang == LANG_ZH) ? "新  祈  愿"     : "WISH PROMISED");
        u32 titleCol = isDone ? C2D_Color32(255, 246, 214, al) : C2D_Color32(255, 252, 245, al);
        u32 subCol   = isDone ? C2D_Color32(246, 224, 162, (u8)(ae * 238.0f)) : C2D_Color32(226, 220, 208, (u8)(ae * 230.0f));
        zh_draw_centered(hdr, cx, cy - 30.0f, 0.35f, fleurCol);
        zh_draw_centered(g_questBannerTitle, cx, cy - 14.0f, 0.62f, titleCol);
        if (g_questBannerSub[0]) zh_draw_centered(g_questBannerSub, cx, cy + 18.0f, 0.33f, subCol);
    }

    // SELECT overlay: Authentic 5-tab Silksong Menu (Inventory / Crests / Wishes / Map / Journal)
    if (g_menuOpen) {
        C2D_DrawRectSolid(0, 0, 0.80f, TOP_W, TOP_H, C2D_Color32(6, 4, 9, 232));
        ui_draw_sc("inv_bg_glow", TOP_W / 2.0f, TOP_H / 2.0f, 1.48f);

        // Shared Top Tab Bar (L / R switch between 5 tabs)
        static const char *TAB_ICON[5] = { "tab_inv", "tab_crest", "tool_ring", "tab_map", "inv_spell_core" };
        static const char *TAB_ZH[5]   = { "物品", "纹章", "祈愿", "地图", "图鉴" };
        static const char *TAB_EN[5]   = { "Inventory", "Crests", "Wishes", "Map", "Journal" };
        static const char *TAB_ES[5]   = { "Inventario", "Emblemas", "Deseos", "Mapa", "Diario" };
        zh_draw("◀ L", 64.0f, 8.0f, 0.38f, C2D_Color32(195, 185, 188, 210));
        zh_draw("R ▶", TOP_W - 86.0f, 8.0f, 0.38f, C2D_Color32(195, 185, 188, 210));
        for (int t = 0; t < 5; t++) {
            float tx = TOP_W / 2.0f + (t - 2.0f) * 38.0f;
            bool act = (t == g_menuTab);
            float baseSc = (t == 4) ? (act ? 0.40f : 0.26f) : (t == 2 ? (act ? 0.62f : 0.42f) : (act ? 0.64f : 0.42f));
            ui_draw_sc_z(TAB_ICON[t], tx, 14.0f, baseSc, 0.85f);
            if (act) C2D_DrawRectSolid(tx - 14.0f, 26.0f, 0.86f, 28.0f, 1.5f, C2D_Color32(255, 244, 218, 240));
        }
        const char *tabName = (g_lang == LANG_ZH) ? TAB_ZH[g_menuTab] : (g_lang == LANG_ES ? TAB_ES[g_menuTab] : TAB_EN[g_menuTab]);
        zh_draw_centered(tabName, TOP_W / 2.0f, 28.0f, 0.36f, C2D_Color32(248, 236, 214, 235));
        ui_draw_sc_z("inv_divider", TOP_W / 2.0f, 40.0f, 1.80f, 0.84f);

        if (g_menuTab == 0) {
            /* ---------- TAB 0: INVENTORY (Items / Vitals / Silk Skills / Abilities) ---------- */
            C2D_DrawRectSolid(190.0f, 44.0f, 0.82f, 1.0f, 160.0f, C2D_Color32(170, 152, 140, 95));

            // Left Column: Needle, Vitals, Currencies & Cloak Abilities
            ui_draw_sc_z("inv_needle", 28.0f, 58.0f, 0.44f, 0.85f);
            char nBuf[48];
            if (g_lang == LANG_ZH)      snprintf(nBuf, sizeof nBuf, "织针 · 伤害 %d", P.nailDamage);
            else if (g_lang == LANG_ES) snprintf(nBuf, sizeof nBuf, "Aguja · Daño %d", P.nailDamage);
            else                        snprintf(nBuf, sizeof nBuf, "Needle · DMG %d", P.nailDamage);
            zh_draw(nBuf, 48.0f, 50.0f, 0.44f, C2D_Color32(255, 246, 232, 255));

            extra_draw("mask_upg", 28.0f, 80.0f, 0.24f, 0.85f);
            char hBuf[48];
            snprintf(hBuf, sizeof hBuf, "HP %d/%d  (%s %d/4)", P.hp, P.maxHp, (g_lang == LANG_ZH) ? "碎片" : "Shards", P.maskShards);
            zh_draw(hBuf, 48.0f, 73.0f, 0.38f, C2D_Color32(242, 234, 236, 240));

            ui_draw_sc_z("inv_spell_core", 28.0f, 100.0f, 0.34f, 0.85f);
            char sBuf[48];
            snprintf(sBuf, sizeof sBuf, "%s %d/%d  (%d/2)", (g_lang == LANG_ZH) ? "灵丝" : "Silk", P.silk, P.silkMax, P.spoolFragments);
            zh_draw(sBuf, 48.0f, 93.0f, 0.38f, C2D_Color32(236, 240, 255, 240));

            ui_draw_sc_z("inv_rosary", 28.0f, 121.0f, 0.48f, 0.85f);
            char cBuf[64]; snprintf(cBuf, sizeof cBuf, "%d", P.rosaries);
            zh_draw(cBuf, 46.0f, 114.0f, 0.42f, C2D_Color32(255, 224, 178, 250));
            ui_draw_sc_z("inv_shard", 114.0f, 121.0f, 0.48f, 0.85f);
            snprintf(cBuf, sizeof cBuf, "%d", P.shards);
            zh_draw(cBuf, 132.0f, 114.0f, 0.42f, C2D_Color32(220, 226, 238, 240));

            snprintf(cBuf, sizeof cBuf, (g_lang == LANG_ZH) ? "遗物:%d  工艺金:%d  秘油:%d" : "Rel:%d Metal:%d Oil:%d",
                     g_relicsHeld, g_craftmetal, g_paleOil);
            zh_draw(cBuf, 18.0f, 129.0f, 0.30f, C2D_Color32(232, 212, 168, 235));

            ui_draw_sc_z("inv_divider", 102.0f, 141.0f, 0.85f, 0.84f);
            ui_draw_sc_z("tool_cloak", 28.0f, 152.0f, 0.40f, 0.85f);
            zh_draw((g_lang == LANG_ZH) ? "已习得能力" : (g_lang == LANG_ES ? "Habilidades" : "Core Abilities"),
                    44.0f, 146.0f, 0.36f, C2D_Color32(248, 228, 198, 245));

            struct { bool has; const char *zh, *en; } AB[9] = {
                { P.hasDash,        "冲刺", "Dash" },
                { P.hasBrolly,      "滑翔", "Glide" },
                { P.hasWalljump,    "攀墙", "Cling" },
                { P.hasDoubleJump,  "二段", "D.Jump" },
                { P.hasChargeSlash, "蓄力", "Charge" },
                { P.hasSuperJump,   "腾跃", "S.Jump" },
                { P.hasHarpoonDash, "爪线", "Harpoon" },
                { P.hasNeedolin,    "琴音", "Needolin" },
                { P.hasQuill,       "羽笔", "Quill" },
            };
            for (int a = 0; a < 9; a++) {
                float ax = 18.0f + (a % 3) * 56.0f;
                float ay = 162.0f + (a / 3) * 14.0f;
                zh_draw((g_lang == LANG_ZH) ? AB[a].zh : AB[a].en, ax, ay, 0.34f,
                        AB[a].has ? C2D_Color32(255, 244, 212, 248) : C2D_Color32(98, 92, 108, 165));
            }

            // Right Column: 6 Silk Skills + 3 Key Collectibles (selectable 0..8)
            static const char *SK_ZH[6] = { "丝之矛", "丝线风暴", "十字缝合", "锐镖", "符文之怒", "苍白之钉" };
            static const char *SK_EN[6] = { "Silkspear", "Thread Storm", "Cross Stitch", "Sharpdart", "Rune Rage", "Pale Nails" };
            static const char *SK_DESC_ZH[9] = {
                "消耗灵丝发射高速贯穿丝矛", "围绕自身释放旋转丝线风暴", "摆出架势反击敌方攻击",
                "向前高速突刺并穿过敌人", "在敌周召唤爆发灵丝符文", "召唤自动追踪的苍白之钉",
                "收集自苔藓与隐秘处的珍果", "在纺络各地解救的迷途跳蚤", "已开启的钟道快速传送驿站"
            };
            static const char *SK_DESC_EN[9] = {
                "Hurl a piercing needle forward", "Unleash a whirling silk storm", "Parry and counter incoming hits",
                "Dart rapidly through enemies", "Detonate runes around enemies", "Summon homing pale silk nails",
                "Sweet berries found across Moss", "Lost fleas rescued in Pharloom", "Unlocked Bellway travel stations"
            };
            int bwc = 0; for (int bi = 0; bi < NUM_BELLWAYS; bi++) if (g_bellwayMask & (1u << bi)) bwc++;
            for (int r = 0; r < 9; r++) {
                float ry = 46.0f + r * 17.5f;
                bool sel = (r == g_invSel);
                if (sel) {
                    C2D_DrawRectSolid(196.0f, ry - 1.0f, 0.83f, 192.0f, 16.0f, C2D_Color32(92, 26, 36, 155));
                    ui_draw_sc_z("inv_cursor", 204.0f, ry + 7.0f, 0.42f, 0.86f);
                }
                char ln[64];
                u32 col = C2D_Color32(195, 188, 198, 220);
                if (r < 6) {
                    bool own = P.hasSilkSkill[r];
                    bool eq  = (own && P.activeSilkSkill == r);
                    const char *sn = (g_lang == LANG_ZH) ? SK_ZH[r] : SK_EN[r];
                    if (eq)       snprintf(ln, sizeof ln, "%s  [%s]", sn, (g_lang == LANG_ZH) ? "装备" : "EQ");
                    else if (own) snprintf(ln, sizeof ln, "%s", sn);
                    else          snprintf(ln, sizeof ln, "%s (%s)", sn, (g_lang == LANG_ZH) ? "未习得" : "Locked");
                    col = !own ? C2D_Color32(106, 100, 114, 170) : (eq ? C2D_Color32(255, 240, 178, 255) : C2D_Color32(236, 232, 240, 240));
                } else if (r == 6) {
                    snprintf(ln, sizeof ln, "%s: %d", (g_lang == LANG_ZH) ? "苔莓" : "Mossberries", g_mossBerries);
                    col = C2D_Color32(176, 236, 150, 245);
                } else if (r == 7) {
                    snprintf(ln, sizeof ln, "%s: %d", (g_lang == LANG_ZH) ? "获救跳蚤" : "Fleas Rescued", g_fleasRescued);
                    col = C2D_Color32(255, 218, 166, 245);
                } else {
                    snprintf(ln, sizeof ln, "%s: %d/%d", (g_lang == LANG_ZH) ? "钟道驿站" : "Bellways", bwc, NUM_BELLWAYS);
                    col = C2D_Color32(215, 228, 252, 245);
                }
                zh_draw(ln, 216.0f, ry + 1.0f, 0.37f, sel ? C2D_Color32(255, 252, 244, 255) : col);
            }
            ui_draw_sc_z("inv_divider", TOP_W / 2.0f, 206.0f, 1.80f, 0.84f);
            zh_draw_centered((g_lang == LANG_ZH) ? SK_DESC_ZH[g_invSel] : SK_DESC_EN[g_invSel], TOP_W / 2.0f, 210.0f, 0.35f, C2D_Color32(232, 220, 200, 235));
            zh_draw_centered((g_lang == LANG_ZH) ? "L/R 切换 · ↑/↓ 选择 · A 装备灵丝技 · B 关闭" : "L/R Tab · ↑/↓ Select · A Equip Skill · B Close",
                             TOP_W / 2.0f, 224.0f, 0.32f, C2D_Color32(180, 174, 182, 205));
        } else if (g_menuTab == 1) {
            /* ---------- TAB 1: CRESTS & TOOLS (Original Selector) ---------- */
            for (int c = 0; c < NUM_CRESTS; c++) {
                float cxp = 24.0f + c * 33.0f;
                float cyp = 62.0f;
                bool sel = (c == g_crest);
                if (sel) ui_draw_sc_z("inv_backboard", cxp, cyp, 0.54f, 0.84f);
                else     ui_draw_sc_z("tool_socket",   cxp, cyp, 0.58f, 0.84f);
                char cn[16]; snprintf(cn, sizeof cn, "crest_%d", c % 5);
                int cfi = spr_named(&S_UI, cn);
                if (cfi >= 0) {
                    const Frame *cf = &S_UI.frames[cfi];
                    float csc = sel ? 0.60f : 0.42f;
                    C2D_ImageTint ct;
                    const C2D_ImageTint *useCt = NULL;
                    if (c == 5) { C2D_PlainImageTint(&ct, C2D_Color32(255, 200, 120, 255), 0.45f); useCt = &ct; }
                    else if (c == 6) { C2D_PlainImageTint(&ct, C2D_Color32(210, 170, 255, 255), 0.45f); useCt = &ct; }
                    else if (c == 7) { C2D_PlainImageTint(&ct, C2D_Color32(120, 235, 225, 255), 0.45f); useCt = &ct; }
                    C2D_DrawImageAt(cf->img, floorf(cxp + cf->ox * csc), floorf(cyp + cf->oy * csc), 0.85f, useCt, csc, csc);
                }
                if (sel) {
                    float p = 0.52f + 0.06f * sinf(g_uiClock * 7.0f);
                    ui_draw_sc_z("inv_cursor", cxp, cyp + 22.0f, p, 0.86f);
                }
            }
            zh_draw(CRESTS[g_crest].name,  286, 44, 0.52f, C2D_Color32(255, 242, 230, 255));
            zh_draw(CRESTS[g_crest].bonus, 286, 62, 0.38f, C2D_Color32(235, 180, 165, 235));
            char sinfo[64];
            snprintf(sinfo, sizeof sinfo, "丝线: %d/%d  针伤: %d", P.silk, P.silkMax, P.nailDamage);
            zh_draw(sinfo, 286, 77, 0.38f, C2D_Color32(235, 238, 250, 240));
            ui_draw_sc_z("inv_divider", TOP_W / 2.0f, 98, 1.80f, 0.84f);

            static const char *TOOL_ICONS[NUM_TOOLS] = { "tool_dash", "tool_cloak", "tool_sling", "tool_mask", "tool_brew", "tool_compass" };
            for (int i = 0; i < NUM_TOOLS; i++) {
                float y = 104 + i * 19.5f;
                bool owned = tool_is_owned(i);
                if (i == g_toolSel) ui_draw_sc_z("inv_cursor", 24, y + 9, 0.72f, 0.86f);
                ui_draw_sc_z((owned && TOOLS[i].equipped) ? "tool_ring" : "tool_socket", 42, y + 9, 0.82f, 0.84f);
                if (owned) ui_draw_sc_z(TOOL_ICONS[i], 42, y + 9, TOOLS[i].equipped ? 0.74f : 0.58f, 0.85f);
                char line[144];
                if (owned) snprintf(line, sizeof line, "%s  ·  %s", TOOLS[i].name, TOOLS[i].desc);
                else snprintf(line, sizeof line, "%s  (%s)", TOOLS[i].name, (g_lang == LANG_ZH) ? "未获得" : (g_lang == LANG_ES ? "Bloqueado" : "Locked"));
                zh_draw(line, 62, y + 1, 0.48f,
                        !owned ? C2D_Color32(110, 105, 115, 175)
                               : (TOOLS[i].equipped ? C2D_Color32(255, 250, 245, 255) : C2D_Color32(175, 170, 180, 215)));
                ui_draw_sc_z((owned && TOOLS[i].equipped) ? "charm_cost" : "charm_cost_empty", TOP_W - 30, y + 9, 0.82f, 0.85f);
            }
            zh_draw_centered((g_lang == LANG_ZH) ? "L/R 切换 · ◀/▶ 纹章 · ↑/↓ 工具 · A 装卸 · B 关闭" : "L/R Tab · ◀/▶ Crest · ↑/↓ Tool · A Toggle · B Close",
                             TOP_W / 2.0f, 224.0f, 0.32f, C2D_Color32(180, 174, 182, 205));
        } else if (g_menuTab == 2) {
            /* ---------- TAB 2: WISHES & QUESTS (Authentic Quests.txt tracker!) ---------- */
            int startIdx = (g_questTabSel >= 6) ? (g_questTabSel - 5) : 0;
            if (startIdx + 6 > NUM_QUESTS) startIdx = NUM_QUESTS - 6;
            if (startIdx < 0) startIdx = 0;
            int doneCnt = 0, actCnt = 0;
            for (int qi = 0; qi < NUM_QUESTS; qi++) {
                if (g_questsCompleted & (1u << qi)) doneCnt++;
                else if (g_questsAccepted & (1u << qi)) actCnt++;
            }
            for (int row = 0; row < 6 && (startIdx + row) < NUM_QUESTS; row++) {
                int qi = startIdx + row;
                float ry = 44.0f + row * 21.0f;
                bool sel = (qi == g_questTabSel);
                bool done = (g_questsCompleted & (1u << qi)) != 0;
                bool acc  = (g_questsAccepted & (1u << qi)) != 0;
                bool rdy  = quest_can_turn_in(qi);
                if (sel) {
                    C2D_DrawRectSolid(16.0f, ry - 1.0f, 0.82f, TOP_W - 32.0f, 19.0f, C2D_Color32(84, 30, 42, 185));
                    C2D_DrawRectSolid(16.0f, ry - 1.0f, 0.825f, TOP_W - 32.0f, 1.0f, C2D_Color32(255, 236, 185, 220));
                    ui_draw_sc_z("inv_cursor", 24.0f, ry + 8.5f, 0.44f, 0.86f);
                }
                const char *tag = done ? ((g_lang == LANG_ZH) ? "[已达成]" : "[DONE]")
                                : rdy  ? ((g_lang == LANG_ZH) ? "[可交付]" : "[READY]")
                                : acc  ? ((g_lang == LANG_ZH) ? "[进行中]" : "[ACTIVE]")
                                       : ((g_lang == LANG_ZH) ? "[未承接]" : "[OPEN]");
                u32 tcol = done ? C2D_Color32(150, 225, 160, 235)
                         : rdy  ? C2D_Color32(255, 232, 128, 255)
                         : acc  ? C2D_Color32(246, 238, 225, 245)
                                : C2D_Color32(138, 132, 148, 190);
                zh_draw(tag, 34.0f, ry + 2.0f, 0.34f, tcol);
                zh_draw(quest_title(qi), 88.0f, ry + 2.0f, 0.38f, sel ? C2D_Color32(255, 252, 242, 255) : tcol);
                int cur = quest_progress(qi), goal = QUESTS[qi].goal;
                if (cur > goal) cur = goal;
                char pbuf[32];
                if (done) snprintf(pbuf, sizeof pbuf, "✓");
                else if (QUESTS[qi].kind == 8 && acc) snprintf(pbuf, sizeof pbuf, "♥%d/3", g_courierHp);
                else snprintf(pbuf, sizeof pbuf, "%d/%d", cur, goal);
                zh_draw(pbuf, TOP_W - 58.0f, ry + 2.0f, 0.35f, rdy ? C2D_Color32(255, 235, 135, 255) : C2D_Color32(210, 205, 215, 220));
            }
            ui_draw_sc_z("inv_divider", TOP_W / 2.0f, 173.0f, 1.80f, 0.84f);
            zh_draw_wrapped(quest_desc(g_questTabSel), 20.0f, 177.0f, TOP_W - 40.0f, 0.34f, 12.0f, C2D_Color32(236, 226, 205, 240));
            char qft[128];
            snprintf(qft, sizeof qft, (g_lang == LANG_ZH) ? "奖励: %s  |  进行中:%d 已达成:%d/%d" : "Reward: %s | Active:%d Done:%d/%d",
                     (g_lang == LANG_ZH) ? QUESTS[g_questTabSel].rewZh : QUESTS[g_questTabSel].rewEn, actCnt, doneCnt, NUM_QUESTS);
            zh_draw_centered(qft, TOP_W / 2.0f, 208.0f, 0.33f, C2D_Color32(255, 224, 152, 240));
            zh_draw_centered((g_lang == LANG_ZH) ? "L/R 切换 · ↑/↓ 浏览祈愿 · 前往城镇祈愿墙承接/交付 · B 关闭" : "L/R Tab · ↑/↓ Browse · Visit Town Wish Walls · B Close",
                             TOP_W / 2.0f, 224.0f, 0.31f, C2D_Color32(180, 174, 182, 205));
        } else if (g_menuTab == 3) {
            /* ---------- TAB 3: PHARLOOM WORLD MAP ---------- */
            typedef struct { int aid; float x, y; const char *zh, *en; u8 r, g, b; } MapReg;
            static const MapReg REGS[14] = {
                {  0,  76.0f, 166.0f, "苔穴",     "Moss Grotto",    82, 142,  68 },
                {  1, 134.0f, 152.0f, "骨底镇",   "Bone Bottom",   188, 164, 132 },
                {  2,  92.0f, 130.0f, "苔藓乡",   "Mosslands",      74, 158,  86 },
                {  3, 194.0f, 152.0f, "髓骨洞窟", "The Marrow",    186,  92,  76 },
                {  4, 260.0f, 162.0f, "深坞",     "Deep Docks",    214, 118,  52 },
                { 12, 250.0f, 132.0f, "猎手行军", "Hunter March",  182,  68,  68 },
                {  5, 224.0f, 108.0f, "灰沼",     "Greymoor",      114, 128, 144 },
                {  7, 172.0f, 108.0f, "钟心镇",   "Bellhart",      196, 178, 126 },
                {  6, 120.0f, 108.0f, "甲木林",   "Shellwood",      96, 148, 112 },
                {  9,  68.0f,  94.0f, "珊瑚峡谷", "Coral Gorge",   214, 112, 132 },
                {  8, 172.0f,  66.0f, "圣堡",     "The Citadel",   236, 214, 148 },
                { 14, 286.0f,  96.0f, "罪途",     "Sinner's Road", 136, 142,  82 },
                { 13,  84.0f,  62.0f, "费伊山",   "Mount Fay",     154, 198, 232 },
                { 11, 326.0f, 134.0f, "纺络海湾", "Pharloom Bay",   68, 142, 176 },
            };
            static const int EDGES[][2] = {
                {0,1},{1,2},{1,3},{3,4},{3,5},{3,7},{4,11},{5,7},{5,11},{7,8},{8,6},{8,9},{6,10},{9,10},{10,12},{10,11},{11,13}
            };
            int curAid = room_region_id(R.id);
            int benchAid = room_region_id(g_benchRoom);
            int cocAid = g_cocoonActive ? room_region_id(g_cocoonRoom) : -1;
            bool hasCompass = tool_is_owned(5) && TOOLS[5].equipped;
            bool curOwned = (g_mapsOwnedMask & (1u << curAid)) != 0;

            C2D_DrawRectSolid(16.0f, 44.0f, 0.81f, TOP_W - 32.0f, 160.0f, C2D_Color32(10, 9, 14, 190));
            for (int e = 0; e < (int)(sizeof(EDGES)/sizeof(EDGES[0])); e++) {
                int u = EDGES[e][0], v = EDGES[e][1];
                bool visU = ((g_mapsOwnedMask & (1u << REGS[u].aid)) != 0) || (REGS[u].aid == curAid);
                bool visV = ((g_mapsOwnedMask & (1u << REGS[v].aid)) != 0) || (REGS[v].aid == curAid);
                if (!visU || !visV) continue;
                float x0 = REGS[u].x + g_mapPanX, y0 = REGS[u].y + g_mapPanY;
                float x1 = REGS[v].x + g_mapPanX, y1 = REGS[v].y + g_mapPanY;
                float mx = (x0 + x1) * 0.5f;
                C2D_DrawRectSolid(fminf(x0, mx), y0 - 0.5f, 0.82f, fabsf(mx - x0) + 1.0f, 1.0f, C2D_Color32(128, 118, 112, 115));
                C2D_DrawRectSolid(mx - 0.5f, fminf(y0, y1), 0.82f, 1.0f, fabsf(y1 - y0) + 1.0f, C2D_Color32(128, 118, 112, 115));
                C2D_DrawRectSolid(fminf(mx, x1), y1 - 0.5f, 0.82f, fabsf(x1 - mx) + 1.0f, 1.0f, C2D_Color32(128, 118, 112, 115));
            }
            for (int i = 0; i < 14; i++) {
                bool owned = (g_mapsOwnedMask & (1u << REGS[i].aid)) != 0;
                bool isCur = (REGS[i].aid == curAid);
                if (!owned && !isCur) continue;
                float nx = REGS[i].x + g_mapPanX;
                float ny = REGS[i].y + g_mapPanY;
                if (nx < 24.0f || nx > TOP_W - 24.0f || ny < 48.0f || ny > 196.0f) continue;
                float bw = isCur ? 44.0f : 38.0f, bh = isCur ? 18.0f : 14.0f;
                u32 fill = (isCur && !owned) ? C2D_Color32(REGS[i].r / 3, REGS[i].g / 3, REGS[i].b / 3, 220)
                         : isCur ? C2D_Color32(REGS[i].r, REGS[i].g, REGS[i].b, 250)
                                 : C2D_Color32(REGS[i].r / 2, REGS[i].g / 2, REGS[i].b / 2, 242);
                C2D_DrawRectSolid(nx - bw * 0.5f, ny - bh * 0.5f, 0.83f, bw, bh, fill);
                if (isCur) {
                    C2D_DrawRectSolid(nx - bw * 0.5f, ny - bh * 0.5f, 0.835f, bw, 1.0f, C2D_Color32(255, 248, 226, 255));
                    if (hasCompass) {
                        float pulse = 0.60f + 0.10f * sinf(g_uiClock * 6.0f);
                        extra_draw("map_scarab", nx, ny - 13.0f, pulse, 0.87f);
                    }
                }
                if (g_hasSave && REGS[i].aid == benchAid) ui_draw_sc_z("map_pin", nx + bw * 0.5f - 4.0f, ny - bh * 0.5f, 0.44f, 0.86f);
                if (REGS[i].aid == cocAid)   C2D_DrawRectSolid(nx - bw * 0.5f + 2.0f, ny - bh * 0.5f - 4.0f, 0.87f, 6.0f, 6.0f, C2D_Color32(240, 245, 255, 245));
                zh_draw_centered((g_lang == LANG_ZH) ? REGS[i].zh : REGS[i].en, nx, ny - 5.0f, 0.28f,
                                 (isCur && owned) ? C2D_Color32(255, 252, 244, 255) : C2D_Color32(228, 220, 214, 225));
            }
            ui_draw_sc_z("inv_divider", TOP_W / 2.0f, 206.0f, 1.80f, 0.84f);
            char mInfo[224];
            snprintf(mInfo, sizeof mInfo, "%s%s · %s  |  %s: %s  |  %s: %d",
                     g_areaTitle[0] ? g_areaTitle : R.id,
                     curOwned ? "" : ((g_lang == LANG_ZH) ? " (未购图)" : " (No Map)"),
                     R.id,
                     (g_lang == LANG_ZH) ? "长椅" : "Bench", g_benchRoom,
                     (g_lang == LANG_ZH) ? "已探索" : "Explored", g_roomsVisited);
            zh_draw_centered(mInfo, TOP_W / 2.0f, 210.0f, 0.34f, C2D_Color32(240, 232, 216, 240));
            zh_draw_centered((g_lang == LANG_ZH) ? "L/R 切换 · 方向键平移地图 · A 复位 · B 关闭" : "L/R Tab · D-Pad Pan · A Reset · B Close",
                             TOP_W / 2.0f, 224.0f, 0.32f, C2D_Color32(180, 174, 182, 205));
        } else {
            /* ---------- TAB 3: HUNTER'S SPECIMEN BOARD (reelbugboard real art!) ---------- */
            static const char *SP_ZH[16] = {
                "深海飞虫", "海萤幼体", "沼泽水蛆", "苔壳幼虫", "骨原蠕虫", "岩刺海胆", "赤翼飞虫", "风筝虫",
                "甲壳游虫", "冰晶蝇", "巨型冰蝇", "海湾水母", "蓝血水母", "海马虫", "深湾蠕虫", "骨底爬虫"
            };
            static const char *SP_EN[16] = {
                "Baydeep Fly", "Sea Slug", "Muckbaby", "Pondbaby", "Bone Worm", "Bone Urchin", "Redwing", "Kite Bug",
                "Shardswimmer", "Iceflake", "Grand Flake", "Bay Jelly", "Lifeblood Jelly", "Seahorse", "Deep Worm", "Scuttler"
            };
            if (g_jrnModeLog) {
                /* Live Dynamic Hunter's Journal (Journal.txt real species kill counts!) */
                if (g_nJrnLog == 0) {
                    zh_draw_centered((g_lang == LANG_ZH) ? "尚未记录任何猎物 · 击败纺络生物即可登录图鉴" : "No foes logged yet · Defeat Pharloom creatures!",
                                     TOP_W / 2.0f, 110.0f, 0.40f, C2D_Color32(205, 198, 212, 225));
                } else {
                    int s0 = (g_jrnLogSel >= 6) ? (g_jrnLogSel - 5) : 0;
                    for (int row = 0; row < 6 && (s0 + row) < g_nJrnLog; row++) {
                        int idx = s0 + row;
                        float ry = 46.0f + row * 22.0f;
                        bool sel = (idx == g_jrnLogSel);
                        if (sel) C2D_DrawRectSolid(20.0f, ry - 1.0f, 0.82f, TOP_W - 40.0f, 19.0f, C2D_Color32(84, 28, 38, 195));
                        const char *dn = boss_display_name(g_jrnLog[idx].name, R.id);
                        char lbuf[96];
                        snprintf(lbuf, sizeof lbuf, "%s", dn);
                        zh_draw(lbuf, 34.0f, ry + 2.0f, 0.40f, sel ? C2D_Color32(255, 250, 238, 255) : C2D_Color32(218, 212, 222, 235));
                        snprintf(lbuf, sizeof lbuf, (g_lang == LANG_ZH) ? "击杀 %d" : "Kills %d", g_jrnLog[idx].kills);
                        zh_draw(lbuf, TOP_W - 88.0f, ry + 2.0f, 0.36f, C2D_Color32(255, 224, 152, 240));
                    }
                }
                ui_draw_sc_z("inv_divider", TOP_W / 2.0f, 194.0f, 1.80f, 0.84f);
                char jInfo[112];
                snprintf(jInfo, sizeof jInfo, (g_lang == LANG_ZH) ? "实测猎人日志 · 已收录 %d 种 · 累计击败 %d" : "Hunter's Journal · %d Species · %d Kills",
                         g_nJrnLog, g_totalKills);
                zh_draw_centered(jInfo, TOP_W / 2.0f, 200.0f, 0.36f, C2D_Color32(246, 236, 214, 245));
                zh_draw_centered((g_lang == LANG_ZH) ? "L/R 切换 · ↑/↓ 浏览 · [X] 切回标本板 · B 关闭" : "L/R Tab · ↑/↓ Browse · [X] Specimen Board · B Close",
                                 TOP_W / 2.0f, 222.0f, 0.32f, C2D_Color32(180, 174, 182, 205));
            } else {
            int page = g_jrnSel / 8;
            for (int k = 0; k < 8; k++) {
                int si = page * 8 + k;
                float cxp = 58.0f + (k % 4) * 94.0f;
                float cyp = 76.0f + (k / 4) * 66.0f;
                bool sel = (si == g_jrnSel);
                C2D_DrawRectSolid(cxp - 40.0f, cyp - 26.0f, 0.82f, 80.0f, 52.0f,
                                  sel ? C2D_Color32(84, 28, 38, 225) : C2D_Color32(22, 18, 26, 205));
                if (sel) {
                    C2D_DrawRectSolid(cxp - 40.0f, cyp - 26.0f, 0.83f, 80.0f, 1.5f, C2D_Color32(255, 240, 205, 255));
                    int fi_cur = spr_named(&S_JOURNAL, "tube_cur");
                    if (fi_cur >= 0) {
                        const Frame *cf = &S_JOURNAL.frames[fi_cur];
                        C2D_DrawImageAt(cf->img, floorf(cxp - 38.0f), floorf(cyp - 24.0f), 0.87f, NULL, 0.72f, 0.72f);
                    }
                }
                char sn[16]; snprintf(sn, sizeof sn, "spec_%d", si);
                int fi = spr_named(&S_JOURNAL, sn);
                if (fi >= 0) {
                    const Frame *sf = &S_JOURNAL.frames[fi];
                    float sc = fminf(70.0f / fmaxf(1.0f, (float)sf->w), 36.0f / fmaxf(1.0f, (float)sf->h));
                    C2D_DrawImageAt(sf->img, floorf(cxp + sf->ox * sc), floorf(cyp - 6.0f + sf->oy * sc), 0.85f, NULL, sc, sc);
                }
                zh_draw_centered((g_lang == LANG_ZH) ? SP_ZH[si] : SP_EN[si], cxp, cyp + 12.0f, 0.29f,
                                 sel ? C2D_Color32(255, 250, 240, 255) : C2D_Color32(205, 198, 196, 225));
            }
            ui_draw_sc_z("inv_divider", TOP_W / 2.0f, 194.0f, 1.80f, 0.84f);
            char jInfo[112];
            snprintf(jInfo, sizeof jInfo, "%s  ·  %d/16  |  %s: %d  |  %s: %d/2",
                     (g_lang == LANG_ZH) ? SP_ZH[g_jrnSel] : SP_EN[g_jrnSel], g_jrnSel + 1,
                     (g_lang == LANG_ZH) ? "已击败" : "Kills", g_totalKills,
                     (g_lang == LANG_ZH) ? "页" : "Page", page + 1);
            zh_draw_centered(jInfo, TOP_W / 2.0f, 200.0f, 0.36f, C2D_Color32(246, 236, 214, 245));
            zh_draw_centered((g_lang == LANG_ZH) ? "L/R 切换 · 方向键翻阅 · [X] 实测击杀录 · B 关闭" : "L/R Tab · D-Pad Browse · [X] Kill Log · B Close",
                             TOP_W / 2.0f, 222.0f, 0.32f, C2D_Color32(180, 174, 182, 205));
            }
        }
    }
    // Authentic Bellway Fast Travel Overlay (using real bellway_map & tube_map sprites!)
    if (g_bellwayOpen) {
        C2D_DrawRectSolid(0, 0, 0.87f, TOP_W, TOP_H, C2D_Color32(6, 4, 10, 228));
        ui_draw_sc_z("inv_bg_glow", TOP_W / 2.0f, TOP_H / 2.0f, 1.48f, 0.875f);
        zh_draw_centered((g_lang == LANG_ZH) ? "钟道快速传送" : (g_lang == LANG_ES ? "Viaje Rápido" : "Bellway Fast Travel"),
                         TOP_W / 2.0f, 14.0f, 0.62f, C2D_Color32(255, 242, 212, 255));
        ui_draw_sc_z("inv_divider", TOP_W / 2.0f, 38.0f, 1.72f, 0.88f);
        // Decorative real Bellway network map art on the right
        int bm1 = spr_named(&S_JOURNAL, "bw_map_song"), bm2 = spr_named(&S_JOURNAL, "bw_map_bell"), bm3 = spr_named(&S_JOURNAL, "bw_map_bone");
        if (bm1 >= 0) { const Frame *f = &S_JOURNAL.frames[bm1]; C2D_DrawImageAt(f->img, 266, 52, 0.88f, NULL, 0.85f, 0.85f); }
        if (bm2 >= 0) { const Frame *f = &S_JOURNAL.frames[bm2]; C2D_DrawImageAt(f->img, 266, 106, 0.88f, NULL, 0.85f, 0.85f); }
        if (bm3 >= 0) { const Frame *f = &S_JOURNAL.frames[bm3]; C2D_DrawImageAt(f->img, 266, 152, 0.88f, NULL, 0.85f, 0.85f); }
        float rowY = 48.0f;
        int shown = 0;
        for (int bi = 0; bi < NUM_BELLWAYS; bi++) {
            if (!(g_bellwayMask & (1u << bi))) continue;
            bool sel = (bi == g_bellwaySel);
            const char *bn = (g_lang == LANG_ZH) ? BELLWAYS[bi].zh : (g_lang == LANG_ES ? BELLWAYS[bi].es : BELLWAYS[bi].en);
            if (sel) {
                int gl = spr_named(&S_JOURNAL, "bw_glow");
                if (gl >= 0) { const Frame *gf = &S_JOURNAL.frames[gl]; C2D_DrawImageAt(gf->img, 36, floorf(rowY - 2), 0.885f, NULL, 1.45f, 0.90f); }
                else C2D_DrawRectSolid(38, rowY - 2, 0.885f, 200, 18, C2D_Color32(115, 38, 46, 220));
                int ic = spr_named(&S_JOURNAL, "bw_icon");
                if (ic >= 0) { const Frame *ifm = &S_JOURNAL.frames[ic]; C2D_DrawImageAt(ifm->img, 42, floorf(rowY - 1), 0.895f, NULL, 0.85f, 0.85f); }
            }
            zh_draw(bn, 66, rowY, 0.46f, sel ? C2D_Color32(255, 250, 232, 255) : C2D_Color32(205, 198, 190, 225));
            rowY += 20.0f;
            shown++;
        }
        if (shown == 0) zh_draw_centered("bellway_01", 136, 96, 0.54f, C2D_Color32(255, 240, 210, 255));
        ui_draw_sc_z("inv_divider", TOP_W / 2.0f, TOP_H - 30.0f, 1.72f, 0.88f);
        zh_draw_centered((g_lang == LANG_ZH) ? "↑/↓ 选择 · A 传送 · B 关闭" : (g_lang == LANG_ES ? "↑/↓ · A Viajar · B Cerrar" : "↑/↓ · A Travel · B Close"),
                         TOP_W / 2.0f, TOP_H - 22.0f, 0.36f, C2D_Color32(210, 200, 190, 225));
    }
    // Ventrica Tube Fast Travel Overlay (Fast Travel.txt)
    if (g_tubeOpen) {
        C2D_DrawRectSolid(0, 0, 0.86f, TOP_W, TOP_H, C2D_Color32(10, 8, 12, 238));
        ui_draw_sc_z("inv_bg_glow", TOP_W / 2.0f, TOP_H / 2.0f, 1.48f, 0.865f);
        const char *tt = ss_tr("Fast Travel", "TUBE_LIST_TITLE");
        if (!tt || !strcmp(tt, "TUBE_LIST_TITLE")) tt = (g_lang == LANG_ZH) ? "圣脉枢管" : "Ventrica Tubes";
        zh_draw_centered(tt, TOP_W / 2.0f, 14.0f, 0.60f, C2D_Color32(255, 236, 175, 255));
        ui_draw_sc_z("inv_divider", TOP_W / 2.0f, 36.0f, 1.72f, 0.87f);
        for (int i = 0; i < NUM_TUBES; i++) {
            float ry = 46.0f + i * 22.0f;
            bool unl = (g_tubeMask & (1u << i)) != 0;
            bool sel = (i == g_tubeSel);
            if (sel) C2D_DrawRectSolid(42.0f, ry - 2.0f, 0.87f, TOP_W - 84.0f, 19.0f, C2D_Color32(102, 54, 24, 210));
            const char *nm = ss_tr("Fast Travel", TUBES[i].trKey);
            if (!nm || !strcmp(nm, TUBES[i].trKey)) nm = (g_lang == LANG_ZH) ? TUBES[i].fbZh : TUBES[i].fbEn;
            char ln[64];
            snprintf(ln, sizeof ln, "%s%s", nm, unl ? "" : ((g_lang == LANG_ZH) ? " (未发现)" : " (Locked)"));
            zh_draw(ln, 64.0f, ry + 1.0f, 0.44f, !unl ? C2D_Color32(115, 110, 120, 180) : (sel ? C2D_Color32(255, 248, 218, 255) : C2D_Color32(222, 214, 198, 235)));
        }
        ui_draw_sc_z("inv_divider", TOP_W / 2.0f, TOP_H - 30.0f, 1.72f, 0.87f);
        zh_draw_centered((g_lang == LANG_ZH) ? "↑/↓ 选择枢管站 · A 发射传送 · B 关闭" : "↑/↓ Station · A Launch · B Close",
                         TOP_W / 2.0f, TOP_H - 22.0f, 0.36f, C2D_Color32(215, 204, 190, 225));
    }
    // Bay Submersible Travel Overlay (Fast Travel.txt)
    if (g_subOpen) {
        C2D_DrawRectSolid(0, 0, 0.86f, TOP_W, TOP_H, C2D_Color32(6, 12, 18, 238));
        ui_draw_sc_z("inv_bg_glow", TOP_W / 2.0f, TOP_H / 2.0f, 1.48f, 0.865f);
        const char *st = ss_tr("Fast Travel", "BAY_LIST_TITLE");
        if (!st || !strcmp(st, "BAY_LIST_TITLE")) st = (g_lang == LANG_ZH) ? "地下海潜艇" : "Bay Submersible";
        zh_draw_centered(st, TOP_W / 2.0f, 14.0f, 0.60f, C2D_Color32(165, 236, 255, 255));
        ui_draw_sc_z("inv_divider", TOP_W / 2.0f, 36.0f, 1.72f, 0.87f);
        for (int i = 0; i < NUM_SUBS; i++) {
            float ry = 48.0f + i * 24.0f;
            bool unl = (g_subMask & (1u << i)) != 0;
            bool sel = (i == g_subSel);
            if (sel) C2D_DrawRectSolid(42.0f, ry - 2.0f, 0.87f, TOP_W - 84.0f, 20.0f, C2D_Color32(22, 68, 92, 210));
            const char *nm = ss_tr("Fast Travel", SUBS[i].trKey);
            if (!nm || !strcmp(nm, SUBS[i].trKey)) nm = (g_lang == LANG_ZH) ? SUBS[i].fbZh : SUBS[i].fbEn;
            char ln[64];
            snprintf(ln, sizeof ln, "%s%s", nm, unl ? "" : ((g_lang == LANG_ZH) ? " (未发现)" : " (Locked)"));
            zh_draw(ln, 64.0f, ry + 1.0f, 0.45f, !unl ? C2D_Color32(105, 118, 128, 180) : (sel ? C2D_Color32(238, 252, 255, 255) : C2D_Color32(198, 222, 234, 235)));
        }
        ui_draw_sc_z("inv_divider", TOP_W / 2.0f, TOP_H - 30.0f, 1.72f, 0.87f);
        zh_draw_centered((g_lang == LANG_ZH) ? "↑/↓ 选择海域 · A 潜航出发 · B 关闭" : "↑/↓ Destination · A Dive · B Close",
                         TOP_W / 2.0f, TOP_H - 22.0f, 0.36f, C2D_Color32(195, 218, 230, 225));
    }
    // Authentic Town Wish Wall Overlay (bonetown / belltown / song_enclave)
    if (g_wishWallOpen) {
        C2D_DrawRectSolid(0, 0, 0.835f, TOP_W, TOP_H, C2D_Color32(6, 5, 10, 178));
        ui_draw_sc_z("inv_bg_glow", TOP_W * 0.5f, TOP_H * 0.5f, 1.48f, 0.838f);
        /* Official Team Cherry Quest_Board_backing panel body + top/bottom silk fleurs */
        extra_draw_xy_tint("quest_board_bg", TOP_W * 0.5f, 120.0f, 1.18f, 1.78f, 0.845f, C2D_Color32(255, 255, 255, 242), 0.0f);
        extra_draw_xy_tint("wish_fleur_top", TOP_W * 0.5f, 18.0f, 1.04f, 0.72f, 0.865f, C2D_Color32(255, 242, 212, 248), 0.35f);
        extra_draw_xy_tint("wish_fleur_bot", TOP_W * 0.5f, 227.0f, 1.02f, 0.68f, 0.865f, C2D_Color32(255, 242, 212, 248), 0.35f);
        const char *btitle = (g_lang == LANG_ZH) ? WISH_BOARDS[g_wishWallBoard].nameZh : WISH_BOARDS[g_wishWallBoard].nameEn;
        zh_draw_centered(btitle, TOP_W * 0.5f, 30.0f, 0.46f, C2D_Color32(255, 244, 214, 255));
        int row = 0;
        for (int qi = 0; qi < NUM_QUESTS; qi++) {
            if (!wishwall_shows_quest(g_wishWallBoard, qi)) continue;
            float ry = 49.0f + row * 21.0f;
            row++;
            bool sel = (qi == g_wishWallSel);
            bool done = (g_questsCompleted & (1u << qi)) != 0;
            bool acc  = (g_questsAccepted & (1u << qi)) != 0;
            bool rdy  = quest_can_turn_in(qi);
            if (sel) {
                C2D_DrawRectSolid(20.0f, ry - 1.0f, 0.85f, TOP_W - 40.0f, 19.0f, C2D_Color32(94, 34, 44, 200));
                C2D_DrawRectSolid(20.0f, ry - 1.0f, 0.855f, TOP_W - 40.0f, 1.0f, C2D_Color32(255, 232, 178, 225));
                C2D_DrawRectSolid(20.0f, ry + 17.0f, 0.855f, TOP_W - 40.0f, 1.0f, C2D_Color32(255, 232, 178, 120));
            }
            int qk = QUESTS[qi].kind;
            const char *qIcon = (qk == 2 || qk == 5 || qk == 9) ? "wish_ic_gather"
                              : (qk == 4 || qk == 7)            ? "wish_ic_hunt"
                              : (qk == 3 || qk == 6)            ? "wish_ic_donate"
                              : (qk == 8)                       ? "wish_ic_courier"
                                                                : "wish_ic_gather";
            u32 icCol = sel ? C2D_Color32(255, 240, 195, 255) : C2D_Color32(214, 202, 186, 210);
            extra_draw_xy_tint(qIcon, 36.0f, ry + 8.5f, 0.54f, 0.54f, 0.865f, icCol, sel ? 0.72f : 0.48f);
            const char *st = done ? ((g_lang == LANG_ZH) ? "已达成" : "DONE")
                           : rdy  ? ((g_lang == LANG_ZH) ? "可交付!" : "TURN IN!")
                           : acc  ? ((g_lang == LANG_ZH) ? "进行中" : "ACTIVE")
                                  : ((g_lang == LANG_ZH) ? "新祈愿" : "NEW");
            u32 scol = done ? C2D_Color32(142, 224, 152, 235)
                     : rdy  ? C2D_Color32(255, 232, 118, 255)
                     : acc  ? C2D_Color32(215, 212, 228, 235)
                            : C2D_Color32(255, 210, 155, 250);
            zh_draw(st, 52.0f, ry + 2.0f, 0.34f, scol);
            zh_draw(quest_title(qi), 104.0f, ry + 1.0f, 0.40f, sel ? C2D_Color32(255, 252, 240, 255) : C2D_Color32(220, 215, 222, 235));
            int cur = quest_progress(qi), goal = QUESTS[qi].goal;
            if (cur > goal) cur = goal;
            char pr[32];
            if (done) snprintf(pr, sizeof pr, "✓");
            else snprintf(pr, sizeof pr, "%d/%d", cur, goal);
            zh_draw(pr, TOP_W - 62.0f, ry + 2.0f, 0.36f, scol);
        }
        C2D_DrawRectSolid(34.0f, 157.0f, 0.86f, TOP_W - 68.0f, 1.0f, C2D_Color32(220, 205, 175, 130));
        {
            int sk = QUESTS[g_wishWallSel].kind;
            const char *sIcon = (sk == 2 || sk == 5 || sk == 9) ? "wish_ic_gather"
                              : (sk == 4 || sk == 7)            ? "wish_ic_hunt"
                              : (sk == 3 || sk == 6)            ? "wish_ic_donate"
                              : (sk == 8)                       ? "wish_ic_courier"
                                                                : "wish_ic_gather";
            draw_glow(44.0f, 176.0f, 0.861f, 0.48f, 255, 224, 156, 70);
            extra_draw_xy_tint(sIcon, 44.0f, 176.0f, 0.78f, 0.78f, 0.865f, C2D_Color32(255, 242, 202, 250), 0.72f);
        }
        {
            char descBuf[256];
            snprintf(descBuf, sizeof descBuf, "%s", quest_desc(g_wishWallSel));
            char *tag = strstr(descBuf, "<page>");
            if (!tag) tag = strstr(descBuf, "<hpage>");
            if (tag) *tag = 0;
            zh_draw_wrapped(descBuf, 68.0f, 162.0f, TOP_W - 96.0f, 0.33f, 11.2f, C2D_Color32(242, 234, 214, 245));
        }
        char rw[96];
        snprintf(rw, sizeof rw, (g_lang == LANG_ZH) ? "报酬：%s" : "Reward: %s",
                 (g_lang == LANG_ZH) ? QUESTS[g_wishWallSel].rewZh : QUESTS[g_wishWallSel].rewEn);
        zh_draw_centered(rw, TOP_W * 0.5f, 192.0f, 0.33f, C2D_Color32(255, 228, 152, 250));
        zh_draw_centered((g_lang == LANG_ZH) ? "↑/↓ 选择 · A 承接/交付祈愿 · B 离开" : "↑/↓ Select · A Accept/Turn In · B Leave",
                         TOP_W * 0.5f, 205.0f, 0.30f, C2D_Color32(205, 198, 210, 220));
    }
    // Hornet's Bellhome Materium & Relic Display Desk Overlay
    if (g_bellhomeDeskOpen) {
        C2D_DrawRectSolid(26.0f, 22.0f, 0.86f, TOP_W - 52.0f, TOP_H - 44.0f, C2D_Color32(12, 9, 16, 242));
        C2D_DrawRectSolid(26.0f, 22.0f, 0.865f, TOP_W - 52.0f, 2.0f, C2D_Color32(236, 204, 148, 235));
        C2D_DrawRectSolid(26.0f, TOP_H - 24.0f, 0.865f, TOP_W - 52.0f, 2.0f, C2D_Color32(236, 204, 148, 235));
        zh_draw_centered((g_lang == LANG_ZH) ? "大黄蜂钟居 · 遗物与收藏陈列桌" : "Hornet's Bellhome · Materium & Relics",
                         TOP_W / 2.0f, 30.0f, 0.48f, C2D_Color32(255, 242, 204, 255));
        ui_draw_sc_z("inv_divider", TOP_W / 2.0f, 52.0f, 1.50f, 0.87f);
        char bL[128];
        snprintf(bL, sizeof bL, (g_lang == LANG_ZH) ? "古老遗物：持有 %d 件 · 已在钟心镇鉴定 %d 件" : "Relics: %d Held · %d Appraised", g_relicsHeld, g_relicsSold);
        zh_draw(bL, 44.0f, 62.0f, 0.39f, C2D_Color32(246, 232, 198, 245));
        snprintf(bL, sizeof bL, (g_lang == LANG_ZH) ? "锻造材料：工艺金属 %d · 苍白之油 %d · 简单钥匙 %d" : "Materials: Craftmetal %d · Pale Oil %d · Keys %d",
                 g_craftmetal, g_paleOil, g_simpleKeys);
        zh_draw(bL, 44.0f, 82.0f, 0.39f, C2D_Color32(226, 232, 244, 240));
        snprintf(bL, sizeof bL, (g_lang == LANG_ZH) ? "特殊护符：%s  %s  %s" : "Charms: %s  %s  %s",
                 (g_specialCharms & 1) ? ((g_lang == LANG_ZH) ? "[德鲁伊之眼]" : "[Druid's Eye]") : "[---]",
                 (g_specialCharms & 2) ? ((g_lang == LANG_ZH) ? "[磁铁胸针]" : "[Magnetite]") : "[---]",
                 (g_specialCharms & 4) ? ((g_lang == LANG_ZH) ? "[熔岩护铃]" : "[Magma Bell]") : "[---]");
        zh_draw(bL, 44.0f, 102.0f, 0.37f, C2D_Color32(255, 224, 168, 245));
        ui_draw_sc_z("inv_divider", TOP_W / 2.0f, 126.0f, 1.50f, 0.87f);
        snprintf(bL, sizeof bL, (g_lang == LANG_ZH) ? "钟居陈设：床铺[✓]  陈列桌[✓]  留声机[%s]  温泉[%s]  红金漆[%s]"
                                                    : "Decor: Bed[✓] Desk[✓] Gramo[%s] Spa[%s] Lacquer[%s]",
                 (g_bellhomeMask & 4) ? "✓" : "未购", (g_bellhomeMask & 8) ? "✓" : "未购", (g_bellhomeMask & 16) ? "✓" : "未购");
        zh_draw(bL, 44.0f, 138.0f, 0.36f, C2D_Color32(236, 220, 200, 240));
        int achCnt = 0; for (int ai = 0; ai < 16; ai++) if (g_achMask & (1u << ai)) achCnt++;
        snprintf(bL, sizeof bL, (g_lang == LANG_ZH) ? "成就进度：%d / 16   |   竞速护符：[%s]" : "Achievements: %d/16 | Sprint Charm: [%s]",
                 achCnt, (g_specialCharms & 8) ? "✓" : "---");
        zh_draw(bL, 44.0f, 156.0f, 0.36f, C2D_Color32(172, 236, 255, 240));
        zh_draw_centered((g_lang == LANG_ZH) ? "提示：钟心镇弗雷商店可购留声机/温泉/红金漆" : "Tip: Buy Gramophone, Spa & Lacquer from Frey in Bellhart",
                         TOP_W / 2.0f, 176.0f, 0.33f, C2D_Color32(198, 192, 208, 225));
        zh_draw_centered((g_lang == LANG_ZH) ? "按 A 或 B 关闭" : "Press A or B to Close",
                         TOP_W / 2.0f, 194.0f, 0.38f, C2D_Color32(255, 244, 212, 245));
    }
    // Authentic Silksong Merchant Shop Overlay (Merchant portrait + 7-item localized list!)
    if (g_shopOpen) {
        C2D_DrawRectSolid(0, 0, 0.82f, TOP_W, TOP_H, C2D_Color32(6, 5, 10, 238));
        ui_draw_sc("inv_bg_glow", TOP_W / 2.0f, TOP_H / 2.0f, 1.48f);
        extra_draw("shop_header", TOP_W / 2.0f, 14.0f, 0.92f, 0.83f);
        zh_draw(g_shopTitle, 22, 10, 0.56f, C2D_Color32(255, 242, 215, 255));
        char rstr[32]; snprintf(rstr, sizeof rstr, "%d", P.rosaries);
        ui_draw_sc("inv_rosary", TOP_W - 68, 19, 0.76f);
        zh_draw(rstr, TOP_W - 54, 11, 0.54f, C2D_Color32(255, 240, 225, 255));
        ui_draw_sc("inv_divider", TOP_W / 2.0f, 34, 1.80f);

        // Left column: Merchant portrait card (x=12..88)
        C2D_DrawRectSolid(12.0f, 42.0f, 0.83f, 76.0f, 162.0f, C2D_Color32(18, 14, 24, 215));
        C2D_DrawRectSolid(12.0f, 42.0f, 0.835f, 76.0f, 1.5f, C2D_Color32(185, 165, 142, 155));
        C2D_DrawRectSolid(12.0f, 202.5f, 0.835f, 76.0f, 1.5f, C2D_Color32(185, 165, 142, 155));
        int midx = (g_activeNpcIdx >= 0 && g_activeNpcIdx < NUM_NPCS) ? g_activeNpcIdx : 0;
        int msid = (int)NPCS[midx].spriteId;
        char pkey[24];
        if (g_shopMsgT > 0.0f) snprintf(pkey, sizeof pkey, "npc_%d_t%d", msid, ((int)(g_uiClock * 6.0f)) & 1);
        else                   snprintf(pkey, sizeof pkey, "npc_%d_i%d", msid, ((int)(g_uiClock * 4.0f)) & 3);
        int pfi = spr_named(&S_NPCS, pkey);
        if (pfi < 0) { snprintf(pkey, sizeof pkey, "npc_%d_i0", msid); pfi = spr_named(&S_NPCS, pkey); }
        if (pfi >= 0) spr_draw_z(&S_NPCS, pfi, 50.0f, 128.0f, 0.85f, false);
        const char *mname = (g_lang == LANG_ZH) ? NPCS[midx].nameZh : (g_lang == LANG_ES ? NPCS[midx].nameEs : NPCS[midx].nameEn);
        zh_draw_centered(mname, 50.0f, 138.0f, 0.30f, C2D_Color32(246, 232, 206, 240));
        ui_draw_sc_z("inv_rosary", 38.0f, 174.0f, 0.72f, 0.85f);
        zh_draw(rstr, 50.0f, 166.0f, 0.46f, C2D_Color32(255, 244, 218, 255));

        // Right column: merchant-filtered shop list (x=94..TOP_W-12)
        int curAid = room_region_id(R.id);
        int row = 0;
        for (int i = 0; i < NUM_SHOP_ITEMS; i++) {
            if (!shop_item_visible(i)) continue;
            ShopItem *it = &SHOP_ITEMS[i];
            float y = 44.0f + row * 25.0f;
            row++;
            bool sel = (i == g_shopSel);
            bool soldOut = (it->kind == 6) ? ((g_mapsOwnedMask & (1u << curAid)) != 0) : (it->bought >= it->maxStock);
            if (sel) {
                C2D_DrawRectSolid(94.0f, y, 0.83f, TOP_W - 106.0f, 21.0f, C2D_Color32(92, 32, 42, 195));
                C2D_DrawRectSolid(94.0f, y, 0.835f, TOP_W - 106.0f, 1.0f, C2D_Color32(255, 238, 200, 220));
                extra_draw("shop_cursor", 102, y + 10.5f, 0.74f, 0.86f);
            }
            ui_draw_sc_z(soldOut ? "tool_socket" : "tool_ring", 120, y + 10.5f, 0.70f, 0.84f);
            ui_draw_sc_z(it->icon, 120, y + 10.5f, 0.62f, 0.85f);
            const char *iname = (g_lang == LANG_ZH) ? it->nameZh : (g_lang == LANG_ES ? it->nameEs : it->nameEn);
            const char *idesc = (g_lang == LANG_ZH) ? it->descZh : (g_lang == LANG_ES ? it->descEs : it->descEn);
            char line[128];
            if (it->kind == 6) {
                snprintf(line, sizeof line, "%s · %s", region_name_loc(curAid), iname);
            } else {
                snprintf(line, sizeof line, "%s · %s", iname, idesc);
            }
            u32 col = soldOut ? C2D_Color32(120, 118, 128, 190) :
                      (sel ? C2D_Color32(255, 252, 240, 255) : C2D_Color32(205, 200, 212, 235));
            zh_draw(line, 136, y + 3, 0.40f, col);
            if (soldOut) {
                zh_draw((g_lang == LANG_ZH) ? "已售罄" : (g_lang == LANG_ES ? "Agotado" : "Sold"),
                        TOP_W - 56, y + 4, 0.36f, C2D_Color32(145, 140, 150, 200));
            } else {
                char stk[16];
                if (it->maxStock > 1) {
                    snprintf(stk, sizeof stk, "%d/%d", it->bought, it->maxStock);
                    zh_draw(stk, TOP_W - 86, y + 4, 0.34f, C2D_Color32(182, 176, 188, 210));
                }
                char cstr[24];
                if (it->kind == 13) {
                    snprintf(cstr, sizeof cstr, "+120 (%d)", g_relicsHeld);
                    zh_draw(cstr, TOP_W - 72, y + 3, 0.38f, g_relicsHeld > 0 ? C2D_Color32(165, 245, 175, 255) : C2D_Color32(150, 145, 155, 200));
                } else if (it->kind == 14) {
                    snprintf(cstr, sizeof cstr, "+45 (%d)", g_mossBerries);
                    zh_draw(cstr, TOP_W - 68, y + 3, 0.38f, g_mossBerries > 0 ? C2D_Color32(165, 245, 175, 255) : C2D_Color32(150, 145, 155, 200));
                } else {
                    int dispCost = it->cost;
                    if (it->kind == 2) dispCost = (g_needleTier == 0 || g_paleOil > 0) ? 0 : (100 + g_needleTier * 80);
                    if (dispCost == 0) {
                        zh_draw((g_lang == LANG_ZH) ? "免费!" : "FREE!", TOP_W - 54, y + 3, 0.40f, C2D_Color32(155, 245, 165, 255));
                    } else {
                        snprintf(cstr, sizeof cstr, "%d", dispCost);
                        ui_draw_sc_z("inv_rosary", TOP_W - 52, y + 10.5f, 0.56f, 0.85f);
                        zh_draw(cstr, TOP_W - 42, y + 3, 0.40f,
                                P.rosaries >= dispCost ? C2D_Color32(255, 240, 210, 255) : C2D_Color32(225, 95, 95, 235));
                    }
                }
            }
        }
        ui_draw_sc("inv_divider", TOP_W / 2.0f, TOP_H - 30, 1.80f);
        if (g_shopMsgT > 0.0f && g_shopMsg[0]) {
            zh_draw_centered(g_shopMsg, TOP_W / 2.0f, TOP_H - 24, 0.40f, C2D_Color32(255, 244, 195, 255));
        } else {
            const char *sft = (g_lang == LANG_ZH) ? "↑/↓ 选择 · A 购买 · B 离开"
                            : (g_lang == LANG_ES ? "↑/↓ Elegir · A Comprar · B Salir" : "↑/↓ Select · A Buy · B Leave");
            zh_draw_centered(sft, TOP_W / 2.0f, TOP_H - 24, 0.38f, C2D_Color32(210, 205, 218, 225));
        }
    }
    if (!g_shopOpen && g_shopMsgT > 0.0f && g_shopMsg[0]) {
        zh_draw_centered(g_shopMsg, TOP_W / 2.0f, 52.0f, 0.54f, C2D_Color32(255, 248, 210, 255));
    }
    // Authentic Team Cherry Silksong Dialogue Box overlay (multi-page <page>/<hpage> in ZH/EN/ES)
    if (D.open && D.cur < D.npages) {
        float boxH = 86.0f + (g_fontScale > 1.2f ? 14.0f : (g_fontScale > 1.1f ? 6.0f : 0.0f));
        float boxTop = TOP_H - 14.0f - boxH;
        float boxCy = boxTop + boxH * 0.5f;
        /* Soft rounded obsidian panel body + authentic top/bottom dialogue fleurs */
        extra_draw_xy_tint("quest_board_bg", TOP_W * 0.5f, boxCy, 1.14f, (boxH + 10.0f) / 118.0f, 0.85f, C2D_Color32(16, 14, 22, 232), 0.0f);
        extra_draw_xy_tint("dlg_fleur_top", TOP_W * 0.5f, boxTop + 1.0f, 1.08f, 0.78f, 0.865f, C2D_Color32(246, 240, 228, 245), 0.25f);
        extra_draw_xy_tint("dlg_fleur_bot", TOP_W * 0.5f, boxTop + boxH + 1.0f, 1.08f, 0.84f, 0.865f, C2D_Color32(246, 240, 228, 245), 0.25f);
        if (D.cur + 1 < D.npages) {
            float bob = 1.6f * sinf(g_uiClock * 6.5f);
            extra_draw_xy_tint("dlg_arrow", TOP_W * 0.5f, boxTop + boxH + 1.0f + bob, 0.62f, 0.62f, 0.875f, C2D_Color32(255, 248, 232, 250), 0.25f);
        } else {
            extra_draw_xy_tint("dlg_stop", TOP_W * 0.5f, boxTop + boxH + 1.0f, 0.62f, 0.62f, 0.875f, C2D_Color32(255, 248, 232, 245), 0.25f);
        }
        const char *spk = D.isHornet[D.cur] ?
            (g_lang == LANG_ZH ? "大黄蜂" : "Hornet") : D.speaker;
        zh_draw(spk, 38.0f, boxTop + 11.0f, 0.50f, D.isHornet[D.cur] ? C2D_Color32(245, 168, 168, 255) : C2D_Color32(245, 232, 198, 255));
        zh_draw_wrapped(D.pages[D.cur], 38.0f, boxTop + 29.0f, TOP_W - 76.0f, 0.45f, 14.5f, C2D_Color32(246, 246, 248, 255));
        char pg[48];
        if (g_dlgHasShop) snprintf(pg, sizeof pg, "%s", (g_lang == LANG_ZH) ? "[X] 商店" : "[X] Shop");
        else snprintf(pg, sizeof pg, "%d/%d", D.cur + 1, D.npages);
        zh_draw(pg, TOP_W - (g_dlgHasShop ? 88.0f : 66.0f), boxTop + boxH - 16.0f, 0.34f, C2D_Color32(215, 205, 185, 225));
    }

    /* Opening diegetic control tutorial in tut_01 (official Prompts/MainMenu strings in ZH/EN/ES)
       Matches real Silksong tut_01: Bind Ready first (built-in Bind with A!), then Move -> Jump -> Attack */
    if (!strcmp(R.id, "tut_01") && g_wakeT <= 0.0f && g_areaBannerT <= 0.0f && !g_menuOpen && !D.open && !g_pauseOpen && g_tutStep < 4) {
        if (g_tutStep == 1 && fabsf(P.x - g_tutStartX) > 2.5f) g_tutStep = 2;
        char kBuf[16];
        const char *keyTxt = NULL, *actTxt = NULL;
        if (g_tutStep == 0 && P.hp < P.maxHp && P.silk >= PD_INIT_BIND_SILK_COST) {
            snprintf(kBuf, sizeof kBuf, "[%s]", key_btn_name(g_binds[ACT_BIND]));
            keyTxt = kBuf; actTxt = ss_tr("Prompts", "PROMPT_BIND");
        } else {
            if (g_tutStep == 0) g_tutStep = 1;
            if (g_tutStep == 1)      { keyTxt = "[← / →]"; actTxt = ss_tr("MainMenu", "BUTTON_MOVE"); }
            else if (g_tutStep == 2) { snprintf(kBuf, sizeof kBuf, "[%s]", key_btn_name(g_binds[ACT_JUMP]));   keyTxt = kBuf; actTxt = ss_tr("Prompts",  "PROMPT_JUMP"); }
            else if (g_tutStep == 3) { snprintf(kBuf, sizeof kBuf, "[%s]", key_btn_name(g_binds[ACT_ATTACK])); keyTxt = kBuf; actTxt = ss_tr("Prompts",  "PROMPT_ATTACK"); }
        }
        if (keyTxt && actTxt) {
            char tbuf[96];
            snprintf(tbuf, sizeof tbuf, "%s  %s", keyTxt, actTxt);
            float cxm = TOP_W / 2.0f;
            // Live animated official visual demonstration matching each tutorial step!
            if (g_tutStep == 0) {
                int bi = ((int)(g_uiClock * 8.0f)) % 6;
                char ob[16]; snprintf(ob, sizeof ob, "bind_orb_%d", bi);
                hud_silk_draw(ob, cxm, 26.0f, 0.55f);
                ui_draw_sc("inv_spell_core", cxm, 26.0f, 0.52f + 0.08f * sinf(g_uiClock * 7.0f));
            } else if (g_tutStep == 1) {
                float ox = sinf(g_uiClock * 5.0f) * 18.0f;
                ui_draw_sc("inv_cursor", cxm - 22.0f + ox * 0.4f, 26.0f, 0.65f);
                ui_draw_sc("inv_cursor", cxm + 22.0f + ox * 0.4f, 26.0f, 0.65f);
            } else if (g_tutStep == 2) {
                float oy = fabsf(sinf(g_uiClock * 4.5f)) * 12.0f;
                ui_draw_sc("tool_cloak", cxm, 30.0f - oy, 0.78f);
            } else if (g_tutStep == 3) {
                float sx2 = sinf(g_uiClock * 9.0f) * 14.0f;
                ui_draw_sc("inv_needle", cxm + sx2, 26.0f, 0.68f);
            }
            ui_draw_sc("inv_divider", cxm, 42.0f, 1.05f);
            zh_draw_centered(tbuf, cxm, 48.0f, 0.56f, C2D_Color32(255, 248, 235, 240));
            ui_draw_sc("inv_divider", cxm, 70.0f, 1.05f);
        }
    }

    if (g_benchMsgT > 0) {
        u8 al = (u8)(fminf(1.0f, g_benchMsgT) * 255.0f);
        const char *bm = (g_lang == LANG_ZH) ? "已在长椅休息并保存进度" :
                         (g_lang == LANG_ES ? "Descansado y guardado en el banco" : "Rested & Saved at Bench");
        zh_draw_centered(bm, TOP_W / 2.0f, TOP_H - 34.0f, 0.50f, C2D_Color32(255, 248, 220, al));
    }

    // Official Auto-Save Checkpoint Icon (bottom-right)
    if (g_saveIconT > 0.0f) {
        float sc = 0.85f + 0.12f * sinf(g_uiClock * 9.0f);
        draw_glow(TOP_W - 22.0f, TOP_H - 22.0f, 0.90f, 0.28f, 255, 248, 220, 120);
        extra_draw("map_scarab", TOP_W - 22.0f, TOP_H - 22.0f, sc, 0.91f);
    }

    // Official CollectableUIMsg bottom-left slide-in card (with authentic inventory icon!)
    if (g_colMsgT > 0.0f && g_colMsgTitle[0]) {
        float slide = g_colMsgT > 2.95f ? (3.2f - g_colMsgT) / 0.25f : (g_colMsgT < 0.35f ? g_colMsgT / 0.35f : 1.0f);
        if (slide < 0) slide = 0;
        if (slide > 1) slide = 1;
        float bx = -180.0f * (1.0f - slide) + 10.0f;
        float by = TOP_H - 46.0f;
        u8 al = (u8)(slide * 255.0f);
        C2D_DrawRectSolid(bx, by, 0.90f, 178.0f, 36.0f, C2D_Color32(10, 8, 16, (u8)(slide * 218.0f)));
        C2D_DrawRectSolid(bx, by, 0.91f, 178.0f, 1.5f, C2D_Color32(235, 224, 198, al));
        int ic = spr_named(&S_COLLECT, g_colMsgIcon);
        if (ic < 0) ic = spr_named(&S_COLLECT, "relic");
        if (ic >= 0) collect_draw_idx(ic, bx + 20.0f, by + 18.0f, 0.95f, 0.92f);
        zh_draw(g_colMsgTitle, bx + 38.0f, by + 5.0f, 0.48f, C2D_Color32(255, 248, 225, al));
        if (g_colMsgSub[0]) zh_draw(g_colMsgSub, bx + 38.0f, by + 20.0f, 0.38f, C2D_Color32(215, 205, 185, al));
    }

    // Official Upgrade / Ability Acquire Center Banner (Spool / Mask / Skill / Crest)
    if (g_upgPopT > 0.0f && g_upgPopTitle[0]) {
        float a = g_upgPopT > 2.6f ? (3.0f - g_upgPopT) / 0.4f : (g_upgPopT < 0.5f ? g_upgPopT / 0.5f : 1.0f);
        if (a < 0) a = 0;
        if (a > 1) a = 1;
        u8 al = (u8)(a * 255.0f);
        C2D_DrawRectSolid(60, 44, 0.92f, TOP_W - 120, 118, C2D_Color32(10, 8, 16, (u8)(a * 210.0f)));
        extra_draw("spool_fleur", TOP_W / 2.0f, 60.0f, 0.72f, 0.93f);
        if (g_upgPopKind == 1) {
            int f = ((int)(g_uiClock * 7.0f)) % 4;
            char sn[20]; snprintf(sn, sizeof sn, "spool_upg_%d", f);
            if (spr_named(&S_VFX, sn) >= 0) vfx_draw(sn, TOP_W / 2.0f, 102.0f, 0.92f, 0.94f, false, al);
            else {
                snprintf(sn, sizeof sn, "spool_upg_%d", ((int)(g_uiClock * 6.0f)) % 3);
                extra_draw(sn, TOP_W / 2.0f, 102.0f, 0.82f, 0.94f);
            }
        } else if (g_upgPopKind == 2) {
            int f = ((int)(g_uiClock * 7.0f)) % 4;
            char mn[20]; snprintf(mn, sizeof mn, "hp_fuse_%d", f);
            if (spr_named(&S_VFX, mn) >= 0) vfx_draw(mn, TOP_W / 2.0f, 102.0f, 0.95f, 0.94f, false, al);
            else extra_draw("mask_upg", TOP_W / 2.0f, 102.0f, 0.85f, 0.94f);
        } else if (g_upgPopKind == 3) {
            if (spr_named(&S_VFX, "pr_spear") >= 0) vfx_draw("pr_spear", TOP_W / 2.0f, 102.0f, 1.05f, 0.94f, false, al);
            else extra_draw("prompt_skill", TOP_W / 2.0f, 102.0f, 0.95f, 0.94f);
        } else {
            if (spr_named(&S_VFX, "pr_seafarer") >= 0) vfx_draw("pr_seafarer", TOP_W / 2.0f, 102.0f, 0.95f, 0.94f, false, al);
            else extra_draw("prompt_crest", TOP_W / 2.0f, 102.0f, 0.82f, 0.94f);
        }
        zh_draw_centered(g_upgPopTitle, TOP_W / 2.0f, 140.0f, 0.54f, C2D_Color32(255, 248, 225, al));
    }

    // Official Act I / II / III Chapter Card
    if (g_actCardT > 0.0f && g_actCardNum[0]) {
        float a = g_actCardT > 2.8f ? (3.4f - g_actCardT) / 0.6f : (g_actCardT < 0.7f ? g_actCardT / 0.7f : 1.0f);
        if (a < 0) a = 0;
        if (a > 1) a = 1;
        u8 al = (u8)(a * 255.0f);
        C2D_DrawRectSolid(0, 68, 0.93f, TOP_W, 96, C2D_Color32(8, 5, 10, (u8)(a * 215.0f)));
        extra_draw("spool_fleur", TOP_W / 2.0f, 84.0f, 0.85f, 0.94f);
        zh_draw_centered(g_actCardNum, TOP_W / 2.0f, 104.0f, 0.68f, C2D_Color32(255, 244, 220, al));
        zh_draw_centered(g_actCardSub, TOP_W / 2.0f, 132.0f, 0.50f, C2D_Color32(220, 212, 198, al));
    }

    // Playable Weakness Vignette, Black Thread / Silk Snap VFX & Faint Collapse Fade
    if (g_weakT > 0.0f) {
        float pulse = 0.55f + 0.45f * sinf(g_uiClock * 5.0f);
        u8 va = (u8)(68.0f + 56.0f * pulse);
        C2D_DrawRectSolid(0, 0, 0.78f, TOP_W, 24, C2D_Color32(18, 8, 22, va));
        C2D_DrawRectSolid(0, TOP_H - 28, 0.78f, TOP_W, 28, C2D_Color32(18, 8, 22, va));
        C2D_DrawRectSolid(0, 24, 0.78f, 20, TOP_H - 52, C2D_Color32(18, 8, 22, (u8)(va * 0.7f)));
        C2D_DrawRectSolid(TOP_W - 20, 24, 0.78f, 20, TOP_H - 52, C2D_Color32(18, 8, 22, (u8)(va * 0.7f)));
        set_additive(true);
        vfx_draw("weak_flash", TOP_W / 2.0f, TOP_H / 2.0f, 2.2f + 0.35f * pulse, 0.79f, false, (u8)(40.0f + 55.0f * pulse));
        int sf = ((int)(g_uiClock * 9.0f)) % 4;
        char sn[16]; snprintf(sn, sizeof sn, "snap_%d", sf);
        vfx_draw(sn, TOP_W * 0.25f, TOP_H * 0.42f, 0.85f, 0.79f, false, (u8)(95.0f + 70.0f * pulse));
        vfx_draw(sn, TOP_W * 0.75f, TOP_H * 0.56f, 0.85f, 0.79f, true,  (u8)(95.0f + 70.0f * pulse));
        int csf = ((int)(g_uiClock * 7.0f)) % 4;
        char csn[16]; snprintf(csn, sizeof csn, "cslash_%d", csf);
        vfx_draw(csn, TOP_W * 0.50f, TOP_H * 0.48f, 1.35f, 0.79f, (csf & 1) != 0, (u8)(55.0f + 45.0f * pulse));
        set_additive(false);
        if (g_weakMode == 2) {
            for (int k = 0; k < 3; k++) {
                float tx = 64.0f + k * 136.0f + sinf(g_uiClock * 2.2f + k * 1.9f) * 6.0f;
                int bfi = spr_named(&S_VFX, "black_thread");
                if (bfi >= 0) {
                    const Frame *bf = &S_VFX.frames[bfi];
                    C2D_ImageTint bt; C2D_PlainImageTint(&bt, C2D_Color32(18, 10, 22, 175), 0.72f);
                    C2D_DrawImageAt(bf->img, floorf(tx - 6.0f), 0.0f, 0.79f, &bt, 0.45f, 2.5f);
                }
            }
        }
        if (g_weakMode == 2 && !D.open && !g_pauseOpen && !g_menuOpen) {
            const char *wk = (g_lang == LANG_ZH) ? "大黄蜂感到虚弱……继续向前行走"
                           : (g_lang == LANG_ES ? "Hornet se siente débil... sigue avanzando"
                                                : "Hornet feels weak... keep moving forward");
            zh_draw_centered(wk, TOP_W / 2.0f, TOP_H - 22.0f, 0.38f, C2D_Color32(236, 222, 232, (u8)(165.0f + 75.0f * pulse)));
        }
    }
    if (g_faintT > 0.0f) {
        float p = 1.0f - (g_faintT / 1.6f);
        float a = 0.0f;
        if (p >= 0.35f && p <= 0.72f) {
            a = (p < 0.50f) ? (p - 0.35f) / 0.15f : (p > 0.60f ? (0.72f - p) / 0.12f : 1.0f);
            if (a > 0.85f) a = 0.85f;
        }
        if (a > 0.0f) C2D_DrawRectSolid(0, 0, 0.94f, TOP_W, TOP_H, C2D_Color32(4, 2, 6, (u8)(a * 255.0f)));
    }

    // Pause / Options / Key Bindings Overlay
    if (g_pauseOpen) draw_pause_overlay();

    if (g_fadeT > 0) {
        u8 al = (u8)((g_fadeT / 0.30f) * 255.0f);
        C2D_DrawRectSolid(0, 0, 0.98f, TOP_W, TOP_H, C2D_Color32(0, 0, 0, al));
    }
}

static void draw_title_screen(void) {
    /* Official Team Cherry Opening Splash (Chinese logo for ZH, English logo for EN/ES) */
    if (g_splashT > 0.0f) {
        C2D_DrawRectSolid(0, 0, 0.0f, TOP_W, TOP_H, C2D_Color32(4, 3, 6, 255));
        extra_draw(g_lang == LANG_ZH ? "tc_logo_zh" : "tc_logo_en", TOP_W / 2.0f, TOP_H / 2.0f, 0.95f, 0.50f);
        float a = g_splashT > 1.8f ? (g_splashT - 1.8f) / 0.4f : (g_splashT < 0.4f ? (0.4f - g_splashT) / 0.4f : 0.0f);
        if (a > 0.0f) C2D_DrawRectSolid(0, 0, 0.95f, TOP_W, TOP_H, C2D_Color32(0, 0, 0, (u8)(a * 255.0f)));
        return;
    }
    /* Authentic Hollow Knight: Silksong Title Screen using official Boneforest & title_large/title_chinese art */
    C2D_DrawRectSolid(0, 0, 0.0f, TOP_W, TOP_H, C2D_Color32(10, 4, 7, 255));
    int fBg = spr_named(&S_TITLE, "title_bg");
    if (fBg >= 0) {
        const Frame *bf = &S_TITLE.frames[fBg];
        C2D_DrawImageAt(bf->img, 0, 0, 0.05f, NULL, (float)TOP_W / bf->w, (float)TOP_H / bf->h);
    }
    /* Subtle drifting crimson & white silk embers */
    set_additive(true);
    for (int i = 0; i < 10; i++) {
        float t = fmodf(g_uiClock * (0.14f + (i % 4) * 0.04f) + i * 0.21f, 1.0f);
        float ex = fmodf(i * 43.7f + sinf(g_uiClock * 0.7f + i) * 14.0f + 400.0f, 400.0f);
        float ey = TOP_H * (1.0f - t);
        u8 al = (u8)(sinf(t * 3.14159f) * 95.0f);
        draw_glow(ex, ey, 0.12f, 0.11f + (i & 1) * 0.04f, 255, (i & 1) ? 165 : 235, (i & 1) ? 145 : 230, al);
    }
    set_additive(false);

    /* Language-matched official Silksong title logo + ornate credits fleur */
    int fLogo = spr_named(&S_TITLE, g_lang == LANG_ZH ? "title_logo_zh" : "title_logo_en");
    if (fLogo < 0) fLogo = spr_named(&S_TITLE, "title_logo");
    if (fLogo >= 0) {
        spr_draw(&S_TITLE, fLogo, TOP_W / 2.0f, 52.0f, false);
    } else {
        ui_draw_sc("crest_0", TOP_W / 2.0f, 42, 0.90f);
        zh_draw_centered("HOLLOW KNIGHT: SILKSONG", TOP_W / 2.0f, 68, 0.68f, C2D_Color32(255, 245, 240, 255));
    }
    int fFleur = spr_named(&S_TITLE, "title_fleur");
    if (fFleur >= 0) spr_draw(&S_TITLE, fFleur, TOP_W / 2.0f, 104.0f, false);
    else ui_draw_sc("inv_divider", TOP_W / 2.0f, 104.0f, 1.55f);

    /* Clean 4-item main menu (Start / Extras / Options / Quit) */
    const char *optTxt = ss_tr("MainMenu", "MAIN_OPTIONS");
    if (!optTxt || !optTxt[0]) optTxt = (g_lang == LANG_ZH) ? "选项" : (g_lang == LANG_ES ? "Opciones" : "Options");
    const char *items[4];
    items[0] = ss_tr("MainMenu", "MAIN_START");
    items[1] = ss_tr("MainMenu", "MAIN_EXTRAS");
    items[2] = optTxt;
    items[3] = ss_tr("MainMenu", "MAIN_QUIT");

    for (int i = 0; i < 4; i++) {
        float y = 120.0f + i * 22.0f;
        if (i == g_titleSel) {
            C2D_DrawRectSolid(88.0f, y - 2.0f, 0.30f, TOP_W - 176.0f, 18.0f, C2D_Color32(95, 24, 34, 130));
            float p = 0.62f + 0.06f * sinf(g_uiClock * 7.0f);
            ui_draw_sc("inv_cursor", 100.0f, y + 7.0f, p);
        }
        zh_draw_centered(items[i], TOP_W / 2.0f, y, 0.52f,
                         i == g_titleSel ? C2D_Color32(255, 250, 242, 255) : C2D_Color32(185, 178, 186, 215));
    }
    const char *hint = (g_lang == LANG_ZH)
        ? "↑/↓ 选择 · A 确认 · L/R 切换语言"
        : (g_lang == LANG_ES ? "↑/↓ Elegir · A Aceptar · L/R Idioma" : "↑/↓ Select · A Confirm · L/R Language");
    zh_draw_centered(hint, TOP_W / 2.0f, 216.0f, 0.38f, C2D_Color32(195, 185, 188, 195));

    if (g_pauseOpen) draw_pause_overlay();
}

static void draw_saves_screen(void) {
    C2D_DrawRectSolid(0, 0, 0.0f, TOP_W, TOP_H, C2D_Color32(10, 4, 7, 255));
    int fBg = spr_named(&S_TITLE, "title_bg");
    if (fBg >= 0) {
        const Frame *bf = &S_TITLE.frames[fBg];
        C2D_DrawImageAt(bf->img, 0, 0, 0.05f, NULL, (float)TOP_W / bf->w, (float)TOP_H / bf->h);
    }
    C2D_DrawRectSolid(0, 0, 0.10f, TOP_W, TOP_H, C2D_Color32(6, 4, 8, 175));
    const char *hdr = (g_lang == LANG_ZH) ? "选择存档" : (g_lang == LANG_ES ? "Elegir partida" : "Select Save");
    zh_draw_centered(hdr, TOP_W / 2.0f, 12.0f, 0.64f, C2D_Color32(255, 246, 232, 255));
    ui_draw_sc("inv_divider", TOP_W / 2.0f, 34.0f, 1.55f);

    for (int s = 0; s < 4; s++) {
        SaveSlotSummary sm;
        save_probe_slot(s, &sm);
        float y = 44.0f + s * 42.0f;
        bool sel = (s == g_saveSlot);
        C2D_DrawRectSolid(36.0f, y, 0.25f, TOP_W - 72.0f, 36.0f,
                          sel ? C2D_Color32(82, 22, 32, 210) : C2D_Color32(18, 14, 22, 195));
        C2D_DrawRectSolid(36.0f, y, 0.26f, TOP_W - 72.0f, 1.0f,
                          sel ? C2D_Color32(245, 225, 195, 235) : C2D_Color32(115, 102, 108, 140));
        if (sel) {
            float p = 0.56f + 0.06f * sinf(g_uiClock * 7.0f);
            ui_draw_sc("inv_cursor", 24.0f, y + 18.0f, p);
        }
        char l1[96], l2[128];
        if (!sm.exists) {
            if (g_lang == LANG_ZH) snprintf(l1, sizeof l1, "存档 %d — 空 (%s · [Y]切换)", s + 1, g_steelSoul ? "钢铁之魂一命" : "普通模式");
            else if (g_lang == LANG_ES) snprintf(l1, sizeof l1, "Ranura %d — Vacía (%s · [Y])", s + 1, g_steelSoul ? "Alma de Acero" : "Normal");
            else snprintf(l1, sizeof l1, "Slot %d — Empty (%s · [Y])", s + 1, g_steelSoul ? "Steel Soul" : "Normal");
            zh_draw(l1, 48.0f, y + 10.0f, 0.46f, g_steelSoul ? C2D_Color32(255, 228, 145, 255) : (sel ? C2D_Color32(255, 248, 235, 255) : C2D_Color32(180, 174, 182, 215)));
        } else if (g_delConfirmSlot == s) {
            zh_draw((g_lang == LANG_ZH) ? "再按 X 确认删除此存档  ·  B 取消" :
                    (g_lang == LANG_ES ? "Pulsa X para borrar  ·  B cancelar" : "Press X again to delete  ·  B cancel"),
                    48.0f, y + 10.0f, 0.48f, C2D_Color32(255, 125, 120, 255));
        } else {
            snprintf(l1, sizeof l1, "%s %d · %s%s",
                     (g_lang == LANG_ZH) ? "存档" : (g_lang == LANG_ES ? "Ranura" : "Slot"),
                     s + 1, sm.room,
                     sm.cocoon ? ((g_lang == LANG_ZH) ? "  [灵丝茧]" : "  [Cocoon]") : "");
            if (g_lang == LANG_ZH)
                snprintf(l2, sizeof l2, "生命 %d/%d · 念珠 %d · 苔莓 %d · 跳蚤 %d", sm.hp, sm.maxHp, sm.rosaries, sm.berries, sm.fleas);
            else
                snprintf(l2, sizeof l2, "HP %d/%d · Rosaries %d · Berries %d · Fleas %d", sm.hp, sm.maxHp, sm.rosaries, sm.berries, sm.fleas);
            zh_draw(l1, 48.0f, y + 3.0f, 0.48f, C2D_Color32(255, 246, 232, 255));
            zh_draw(l2, 48.0f, y + 19.0f, 0.39f, C2D_Color32(215, 205, 195, 230));
        }
    }
    const char *ft = (g_lang == LANG_ZH) ? "↑/↓ 选择 · A 读取/新建 · X 删除 · B 返回"
                   : (g_lang == LANG_ES ? "↑/↓ · A Cargar/Nueva · X Borrar · B Volver" : "↑/↓ Select · A Load/New · X Delete · B Back");
    zh_draw_centered(ft, TOP_W / 2.0f, 218.0f, 0.38f, C2D_Color32(200, 190, 190, 205));
}

typedef struct { const char *zh, *en, *es; int kind; const char *target; int act; } ChapEntry;
static const ChapEntry CHAPS[] = {
    { "开场诗篇 + 原版开场动画", "Opening Poem + Intro Cutscene", "Prólogo + Escena inicial", 1, "intro_cinematic", 1 },
    { "第一幕：苔穴 (tut_01)",   "Act 1: Moss Grotto (tut_01)",   "Acto 1: Gruta Musgosa",    0, "tut_01", 1 },
    { "第一幕：苔骨之母 Boss",   "Act 1: Mossbone Mother Boss",   "Acto 1: Jefe Madre Musgo", 0, "tut_03", 1 },
    { "第一幕：骸底镇 (NPC对话)","Act 1: Bone Bottom (NPCs)",     "Acto 1: Fondo Óseo (NPC)", 0, "bonetown", 1 },
    { "第一幕：钟心镇 (NPC对话)","Act 1: Bellhart (NPCs)",        "Acto 1: Campana (NPC)",    0, "belltown", 1 },
    { "过场：钟心镇入场动画",    "Cutscene: Bellhart Intro",      "Escena: Intro Campana",    2, "bellhart_intro", 1 },
    { "过场：蕾丝决战动画",      "Cutscene: Lace Battle",         "Escena: Batalla Lace",     2, "lace_battle", 2 },
    { "第二幕：圣歌城堡",        "Act 2: Citadel of Song",        "Acto 2: Ciudadela",        3, "song_01", 2 },
    { "第三幕：深渊 + 过场动画", "Act 3: Abyss + Cutscene",       "Acto 3: Abismo + Escena",  2, "act_03_intro", 3 },
    { "DLC：哀愁之海 (bay_01)",  "DLC: Sea of Sorrow (bay_01)",   "DLC: Mar del Dolor",       0, "bay_01", 2 },
    { "结局动画 A (Ending A)",   "Cutscene: Ending A",            "Escena: Final A",          2, "ending_a", 3 },
};
#define NUM_CHAPS ((int)(sizeof(CHAPS)/sizeof(CHAPS[0])))

static void draw_chapters_screen(void) {
    C2D_DrawRectSolid(0, 0, 0.0f, TOP_W, TOP_H, C2D_Color32(8, 5, 10, 255));
    ui_draw_sc("inv_bg_glow", TOP_W / 2.0f, TOP_H / 2.0f, 1.4f);
    const char *hdr = (g_lang == LANG_ZH) ? "章节 · 过场动画 · DLC" : (g_lang == LANG_ES ? "Capítulos · Escenas · DLC" : "Chapters · Cutscenes · DLC");
    zh_draw_centered(hdr, TOP_W / 2.0f, 10, 0.60f, C2D_Color32(255, 240, 230, 255));
    ui_draw_sc("inv_divider", TOP_W / 2.0f, 32, 1.65f);
    int start = g_chapSel - 4;
    if (start < 0) start = 0;
    if (start > NUM_CHAPS - 9) start = NUM_CHAPS - 9;
    if (start < 0) start = 0;
    for (int i = start; i < NUM_CHAPS && i < start + 9; i++) {
        float y = 40.0f + (i - start) * 21.0f;
        const char *lbl = (g_lang == LANG_ZH) ? CHAPS[i].zh : (g_lang == LANG_ES ? CHAPS[i].es : CHAPS[i].en);
        if (i == g_chapSel) ui_draw_sc("inv_cursor", 34, y + 8, 0.65f);
        zh_draw(lbl, 52, y, 0.50f, i == g_chapSel ? C2D_Color32(255, 245, 235, 255) : C2D_Color32(165, 160, 175, 215));
    }
}

static void draw_prologue_screen(void) {
    // Exact hk3ds-src/source/prologue.c line-by-line fade-in on black!
    C2D_DrawRectSolid(0, 0, 0.0f, TOP_W, TOP_H, C2D_Color32(0, 0, 0, 255));
    static const struct { const char *key; float t0, t1, y; } PLINES[] = {
        { "PROLOGUE_EXCERPT_01",     1.0f,  2.8f,  46.0f },
        { "PROLOGUE_EXCERPT_02",     3.4f,  5.0f,  70.0f },
        { "PROLOGUE_EXCERPT_03",     5.8f,  7.4f,  94.0f },
        { "PROLOGUE_EXCERPT_04",     8.2f,  9.8f, 118.0f },
        { "PROLOGUE_EXCERPT_05",    10.6f, 12.2f, 142.0f },
        { "PROLOGUE_EXCERPT_AUTHOR",13.4f, 15.0f, 180.0f },
    };
    float all = (g_seqT > 18.0f) ? fmaxf(0.0f, 1.0f - (g_seqT - 18.0f) / 2.0f) : 1.0f;
    for (int i = 0; i < 6; i++) {
        if (g_seqT < PLINES[i].t0) continue;
        float a = (g_seqT - PLINES[i].t0) / (PLINES[i].t1 - PLINES[i].t0);
        if (a > 1.0f) a = 1.0f;
        u8 al = (u8)(a * all * 255.0f);
        if (al < 2) continue;
        const char *txt = ss_tr("General", PLINES[i].key);
        zh_draw_centered(txt, TOP_W / 2.0f, PLINES[i].y, i == 5 ? 0.44f : 0.50f,
                         C2D_Color32(245, 240, 235, al));
    }
}

static void draw_actcard_screen(void) {
    C2D_DrawRectSolid(0, 0, 0.0f, TOP_W, TOP_H, C2D_Color32(0, 0, 0, 255));
    float a = (g_seqT < 0.8f) ? (g_seqT / 0.8f) : (g_seqT > 3.6f ? fmaxf(0.0f, 1.0f - (g_seqT - 3.6f) / 0.9f) : 1.0f);
    u8 al = (u8)(a * 255.0f);
    char kSup[24], kNam[24];
    snprintf(kSup, sizeof kSup, "ACT_%d_SUPER", g_curAct);
    snprintf(kNam, sizeof kNam, "ACT_%d_NAME",  g_curAct);
    ui_draw_sc("inv_divider", TOP_W / 2.0f, 114, 1.55f);
    zh_draw_centered(ss_tr("General", kSup), TOP_W / 2.0f,  86, 0.54f, C2D_Color32(220, 210, 200, al));
    zh_draw_centered(ss_tr("General", kNam), TOP_W / 2.0f, 124, 0.88f, C2D_Color32(255, 248, 240, al));
}

static void draw_bottom(void) {
    // Connected official Silksong hand-drawn map on pure black (requires purchased region map!)
    C2D_DrawRectSolid(0, 0, 0.0f, BOT_W, BOT_H, C2D_Color32(0, 0, 0, 255));
    int aid = room_region_id(R.id);
    bool hasAreaMap = (g_mapsOwnedMask & (1u << aid)) != 0;
    bool hasCompass = tool_is_owned(5) && TOOLS[5].equipped;
    if (!hasAreaMap) {
        ui_draw_sc("inv_divider", BOT_W / 2.0f, 66.0f, 1.35f);
        zh_draw_centered(region_name_loc(aid), BOT_W / 2.0f, 80.0f, 0.62f, C2D_Color32(235, 226, 212, 235));
        zh_draw_centered((g_lang == LANG_ZH) ? "尚未购买该区域地图"
                         : (g_lang == LANG_ES ? "Mapa de zona no adquirido" : "Area Map Not Purchased"),
                         BOT_W / 2.0f, 112.0f, 0.48f, C2D_Color32(195, 186, 180, 220));
        zh_draw_centered((g_lang == LANG_ZH) ? "请前往城镇商店购买地图"
                         : (g_lang == LANG_ES ? "Compra el mapa en una tienda" : "Purchase map at a town shop"),
                         BOT_W / 2.0f, 134.0f, 0.40f, C2D_Color32(150, 144, 142, 200));
        ui_draw_sc("inv_divider", BOT_W / 2.0f, 166.0f, 1.35f);
        return;
    }
    const char *noCompassHint = (g_lang == LANG_ZH) ? "装备罗盘针以显示当前位置"
                              : (g_lang == LANG_ES ? "Equipa la brújula para ver posición" : "Equip Compass to show position");
    // Relative world coordinates extracted directly from maps_assets_all.bundle
    typedef struct { const char *id, *spr; float wx, wy; float sc; } MapNode;
    static const MapNode NODES[] = {
        { "tut_01",   "map_tut01",    0.850f,  -0.080f, 0.64f },
        { "tut_02",   "map_tut02",   -1.254f,  -0.555f, 0.64f },
        { "tut_03",   "map_tut03",   -1.102f,   0.725f, 0.64f },
        { "bonetown", "map_bonetown", 0.000f,   0.000f, 0.96f },
    };
    const int NN = 4;
    bool inTown = !strcmp(R.id, "bonetown");
    if (inTown) {
        int om = spr_named(&S_MAPS, "map_bonetown");
        if (om >= 0) {
            const Frame *mf = &S_MAPS.frames[om];
            float cx = BOT_W / 2.0f, cy = BOT_H / 2.0f, sc = 0.96f;
            C2D_DrawImageAt(mf->img, floorf(cx - mf->w * sc * 0.5f), floorf(cy - mf->h * sc * 0.5f), 0.5f, NULL, sc, sc);
            if (hasCompass) {
                float px = cx - mf->w * sc * 0.5f + (P.x / (float)R.w) * mf->w * sc;
                float py = cy - mf->h * sc * 0.5f + (1.0f - P.y / (float)R.h) * mf->h * sc;
                float pulse = 1.05f + 0.18f * sinf(g_uiClock * 6.0f);
                extra_draw("map_scarab", px, py, 0.72f * pulse, 0.70f);
            } else {
                zh_draw_centered(noCompassHint, BOT_W / 2.0f, BOT_H - 22.0f, 0.34f, C2D_Color32(175, 168, 162, 195));
            }
        }
        return;
    }

    bool isTut = (!strcmp(R.id, "tut_01") || !strcmp(R.id, "tut_02") || !strcmp(R.id, "tut_03"));
    if (!isTut) {
        // Real hand-drawn map slice lookup (exact room first, then 16/16 major area representative!)
        char mkey[64]; snprintf(mkey, sizeof mkey, "map_%s", R.id);
        int om = spr_named(&S_MAPS, mkey);
        if (om < 0) {
            static const char *REG_MAP[16] = {
                "map_tut_01b", "map_bonetown", "map_tut02", "map_bone_01",
                "map_dock_01", "map_greymoor_01", "map_shellwood_01", "map_belltown",
                "map_song_01", "map_coral", "map_abyss_01", "map_bay_01",
                "map_ant", "map_peak_01", "map_dust", "map_slab"
            };
            om = spr_named(&S_MAPS, REG_MAP[aid]);
        }
        if (om >= 0) {
            const Frame *mf = &S_MAPS.frames[om];
            float cx = BOT_W / 2.0f, cy = BOT_H / 2.0f - 10.0f;
            float sc = fminf(240.0f / fmaxf(1.0f, (float)mf->w), 150.0f / fmaxf(1.0f, (float)mf->h));
            C2D_DrawImageAt(mf->img, floorf(cx - mf->w * sc * 0.5f), floorf(cy - mf->h * sc * 0.5f), 0.5f, NULL, sc, sc);
            if (hasCompass) {
                float px = cx - mf->w * sc * 0.5f + fminf(1.0f, fmaxf(0.0f, P.x / (float)R.w)) * mf->w * sc;
                float py = cy - mf->h * sc * 0.5f + fminf(1.0f, fmaxf(0.0f, 1.0f - P.y / (float)R.h)) * mf->h * sc;
                float pulse = 1.0f + 0.16f * sinf(g_uiClock * 6.0f);
                extra_draw("map_scarab", px, py, 0.72f * pulse, 0.70f);
                zh_draw_centered(R.id, BOT_W / 2.0f, BOT_H - 28.0f, 0.42f, C2D_Color32(235, 228, 218, 225));
            } else {
                zh_draw_centered(noCompassHint, BOT_W / 2.0f, BOT_H - 22.0f, 0.34f, C2D_Color32(175, 168, 162, 195));
            }
        } else {
            ui_draw_sc("inv_divider", BOT_W / 2.0f, BOT_H / 2.0f - 18.0f, 1.25f);
            zh_draw_centered(R.id, BOT_W / 2.0f, BOT_H / 2.0f - 10.0f, 0.58f, C2D_Color32(235, 230, 225, 220));
            ui_draw_sc("inv_divider", BOT_W / 2.0f, BOT_H / 2.0f + 16.0f, 1.25f);
        }
        return;
    }

    // Center camera between the active tutorial room and its neighbors
    float refX = 0.0f, refY = 0.0f;
    for (int i = 0; i < NN - 1; i++) {
        if (!strcmp(R.id, NODES[i].id)) { refX = NODES[i].wx; refY = NODES[i].wy; break; }
    }
    const float U2P = 84.0f; // flush seam spacing for connected tutorial rooms
    C2D_ImageTint dimTint;
    C2D_PlainImageTint(&dimTint, C2D_Color32(140, 140, 145, 105), 1.0f);

    for (int i = 0; i < NN - 1; i++) {
        int fi = spr_named(&S_MAPS, NODES[i].spr);
        if (fi < 0) continue;
        const Frame *mf = &S_MAPS.frames[fi];
        bool active = !strcmp(R.id, NODES[i].id);
        float sc = NODES[i].sc;
        float cx = BOT_W / 2.0f + (NODES[i].wx - refX) * U2P * 0.74f;
        float cy = BOT_H / 2.0f - (NODES[i].wy - refY) * U2P * 0.74f;
        C2D_DrawImageAt(mf->img, floorf(cx - mf->w * sc * 0.5f), floorf(cy - mf->h * sc * 0.5f),
                        active ? 0.55f : 0.45f, active ? NULL : &dimTint, sc, sc);
        if (active && hasCompass) {
            float px = cx - mf->w * sc * 0.5f + (P.x / (float)R.w) * mf->w * sc;
            float py = cy - mf->h * sc * 0.5f + (1.0f - P.y / (float)R.h) * mf->h * sc;
            float pulse = 1.05f + 0.18f * sinf(g_uiClock * 6.0f);
            extra_draw("map_scarab", px, py, 0.72f * pulse, 0.70f);
        }
    }
    if (!hasCompass) {
        zh_draw_centered(noCompassHint, BOT_W / 2.0f, BOT_H - 22.0f, 0.34f, C2D_Color32(175, 168, 162, 195));
    }
}

static void unlock_pickup_kind(const char *kind) {
    if (!strcmp(kind, "hasDash"))             { P.hasDash = true; P.hasSprint = true; snprintf(g_shopMsg, sizeof g_shopMsg, "习得能力：迅捷步伐 (冲刺/疾跑)"); }
    else if (!strcmp(kind, "hasBrolly"))      { P.hasBrolly = true; snprintf(g_shopMsg, sizeof g_shopMsg, "习得能力：漂泊者披风 (滞空滑翔)"); }
    else if (!strcmp(kind, "hasWalljump"))    { P.hasWalljump = true; snprintf(g_shopMsg, sizeof g_shopMsg, "习得能力：攀附之握 (蹬墙跳)"); }
    else if (!strcmp(kind, "hasDoubleJump"))  { P.hasDoubleJump = true; snprintf(g_shopMsg, sizeof g_shopMsg, "习得能力：羽落披风 (二段跳)"); }
    else if (!strcmp(kind, "hasChargeSlash")) { P.hasChargeSlash = true; snprintf(g_shopMsg, sizeof g_shopMsg, "习得能力：蓄力针击 (长按Y)"); }
    else if (!strcmp(kind, "hasSuperJump"))   { P.hasSuperJump = true; snprintf(g_shopMsg, sizeof g_shopMsg, "习得能力：灵丝腾跃 (↑+L)"); }
    else if (!strcmp(kind, "hasHarpoonDash")) { P.hasHarpoonDash = true; snprintf(g_shopMsg, sizeof g_shopMsg, "习得能力：爪线突刺 (L)"); }
    else if (!strcmp(kind, "hasNeedolin"))    { P.hasNeedolin = true; snprintf(g_shopMsg, sizeof g_shopMsg, "习得能力：织针琴 (↓+L)"); }
    else if (!strcmp(kind, "hasQuill"))       { P.hasQuill = true; snprintf(g_shopMsg, sizeof g_shopMsg, "获得物品：羽毛笔 (绘制地图)"); }
    else if (!strcmp(kind, "hasSprint"))      { P.hasSprint = true; snprintf(g_shopMsg, sizeof g_shopMsg, "习得能力：疾跑"); }
    else if (!strcmp(kind, "skill_spear"))    { P.hasSilkSkill[0] = true; P.activeSilkSkill = 0; snprintf(g_shopMsg, sizeof g_shopMsg, "习得灵丝技：丝之矛 [X]"); }
    else if (!strcmp(kind, "skill_storm"))    { P.hasSilkSkill[1] = true; P.activeSilkSkill = 1; snprintf(g_shopMsg, sizeof g_shopMsg, "习得灵丝技：丝线风暴 [X]"); }
    else if (!strcmp(kind, "skill_parry"))    { P.hasSilkSkill[2] = true; P.activeSilkSkill = 2; snprintf(g_shopMsg, sizeof g_shopMsg, "习得灵丝技：十字针防 [X]"); }
    else if (!strcmp(kind, "skill_dart"))     { P.hasSilkSkill[3] = true; P.activeSilkSkill = 3; snprintf(g_shopMsg, sizeof g_shopMsg, "习得灵丝技：锐丝冲锋 [X]"); }
    else if (!strcmp(kind, "skill_rune"))     { P.hasSilkSkill[4] = true; P.activeSilkSkill = 4; snprintf(g_shopMsg, sizeof g_shopMsg, "习得灵丝技：符文狂怒 [X]"); }
    else if (!strcmp(kind, "skill_nails"))    { P.hasSilkSkill[5] = true; P.activeSilkSkill = 5; snprintf(g_shopMsg, sizeof g_shopMsg, "习得灵丝技：苍白之针 [X]"); }
    else if (!strcmp(kind, "spool_fragment")) {
        P.spoolFragments++;
        if (P.spoolFragments >= 2) {
            P.spoolFragments -= 2;
            upgrade_silk_spool(1);
            g_upgPopKind = 1; g_upgPopT = 3.0f;
            snprintf(g_upgPopTitle, sizeof g_upgPopTitle, "灵丝线轴强化！上限 → %d", P.silkMax);
            return;
        }
        snprintf(g_shopMsg, sizeof g_shopMsg, "获得纺丝碎片 (%d/2)", P.spoolFragments);
    } else if (!strcmp(kind, "mask_shard")) {
        P.maskShards++;
        if (P.maskShards >= 4) {
            P.maskShards -= 4;
            if (P.maxHp < 10) { P.bonusMaxHp++; P.maxHp++; }
            P.hp = P.maxHp;
            snprintf(g_shopMsg, sizeof g_shopMsg, "面具合成！生命上限提升 → %d", P.maxHp);
            g_upgPopKind = 2; g_upgPopT = 3.0f;
            snprintf(g_upgPopTitle, sizeof g_upgPopTitle, "面具合成！生命上限 → %d", P.maxHp);
        } else {
            snprintf(g_shopMsg, sizeof g_shopMsg, "获得面具碎片 (%d/4)", P.maskShards);
        }
    } else if (!strcmp(kind, "needle_upgrade")) {
        g_paleOil++;
        show_col_msg("inv_needle", (g_lang == LANG_ZH) ? "苍白之油" : (g_lang == LANG_ES ? "Aceite pálido" : "Pale Oil"),
                     (g_lang == LANG_ZH) ? "交予针匠普林尼免费锻造" : "Bring to Plinney");
        return;
    } else if (!strcmp(kind, "moss_berry")) {
        g_mossBerries++;
        P.rosaries += 15;
        char sub[32]; snprintf(sub, sizeof sub, "%d · +15", g_mossBerries);
        show_col_msg("icon_moss_berry", (g_lang == LANG_ZH) ? "苔莓" : (g_lang == LANG_ES ? "Baya de musgo" : "Mossberry"), sub);
        return;
    } else if (!strcmp(kind, "memory_locket")) {
        P.rosaries += 25;
        show_col_msg("memory_locket", (g_lang == LANG_ZH) ? "记忆挂坠" : (g_lang == LANG_ES ? "Medallón de memoria" : "Memory Locket"), "+25");
        return;
    } else if (!strcmp(kind, "craftmetal")) {
        g_craftmetal++;
        P.shards += 25;
        char sub[32]; snprintf(sub, sizeof sub, "#%d · +25", g_craftmetal);
        show_col_msg("craftmetal", (g_lang == LANG_ZH) ? "工艺金属" : (g_lang == LANG_ES ? "Metal artesanal" : "Craftmetal"), sub);
        return;
    } else if (!strcmp(kind, "simple_key")) {
        g_simpleKeys++;
        char sub[32]; snprintf(sub, sizeof sub, "x%d", g_simpleKeys);
        show_col_msg("simple_key", (g_lang == LANG_ZH) ? "简单钥匙" : (g_lang == LANG_ES ? "Llave simple" : "Simple Key"), sub);
        return;
    } else if (!strcmp(kind, "rosary_bundle")) {
        P.rosaries += 40;
        show_col_msg("rosary_bundle", (g_lang == LANG_ZH) ? "念珠串" : (g_lang == LANG_ES ? "Sarta de rosarios" : "Rosary Bundle"), "+40");
        return;
    } else if (!strcmp(kind, "shard_bundle")) {
        P.shards += 30;
        show_col_msg("shard_bundle", (g_lang == LANG_ZH) ? "兽骨碎片包" : (g_lang == LANG_ES ? "Fragmentos de hueso" : "Shard Bundle"), "+30");
        return;
    } else if (!strcmp(kind, "relic")) {
        g_relicsHeld++;
        char sub[40]; snprintf(sub, sizeof sub, (g_lang == LANG_ZH) ? "持有 %d · 钟心镇可鉴定" : "Held %d · Appraise in Bellhart", g_relicsHeld);
        show_col_msg("relic", (g_lang == LANG_ZH) ? "古老遗物" : (g_lang == LANG_ES ? "Reliquia antigua" : "Ancient Relic"), sub);
        return;
    } else {
        g_upgPopKind = !strncmp(kind, "skill_", 6) ? 3 : 4;
        g_upgPopT = 3.0f;
        snprintf(g_upgPopTitle, sizeof g_upgPopTitle, "%s", g_shopMsg);
    }
    g_shopMsgT = 2.6f;
}

#ifdef __HOST__
int main(int argc, char **argv) {
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--help") || !strcmp(argv[i], "-h")) {
            printf("ss3ds_host - Silksong 3DS headless Linux engine & PICA200 screenshot renderer\n"
                   "Usage: SS_START=<room [x y]> SS_SCRIPT=\"<frames:KEYS;...>\" ss3ds_host\n\n"
                   "Environment variables:\n"
                   "  SS_ROMFS=<dir>         RomFS directory (default: /home/name/workspace/ss3ds-work/romfs)\n"
                   "  SS_START=\"room [x y]\"  Start directly in room (e.g. \"tut_01\" or \"tut_02 68 8.5\")\n"
                   "  SS_SCRIPT=\"...\"        Input script (e.g. \"30:NONE;40:RIGHT;10:B+Y\")\n"
                   "  SS_SHOTS=\"f1,f2,...\"   Dump PICA200 PNG screenshots at these frame numbers\n"
                   "  SS_OUT=<dir>           Output folder for PNGs (default: /tmp/ss3ds_shots)\n"
                   "  SS_SHOT_PREFIX=<name>  Filename prefix for PNGs\n"
                   "  SS_SHOT_TOP_ONLY=1     Save 400x240 top screen only (default: 720x240 dual screen)\n"
                   "  SS_CREST=<0..7>        Equip crest (0=Hunter..7=Seafarer)\n"
                   "  SS_ABILITY_MASK=<hex>  17-bit ability/skill unlock bitmask\n"
                   "  SS_SILKSKILL=<0..5>    Active Silk Skill (0=Silkspear..5=PaleNails)\n"
                   "  SS_AUTO_CHASE=1        Enable combat chase harness\n"
                   "  SS_DUMP_METRICS=1      Print JSON behavioral telemetry on exit\n");
            return 0;
        }
    }
#else
int main(void) {
#endif
    osSetSpeedupEnable(true);
    gfxInitDefault();

    const char *dataSrc = mount_game_data();
    if (!dataSrc) {
        consoleInit(GFX_TOP, NULL);
        printf("\n  Silksong 3DS (ss3ds)\n\n"
               "  Game data missing! Copy:\n\n"
               "    " SS3DS_DATAFILE "\n\n"
               "  into:\n\n"
               "    SD:/3ds/ss3ds/" SS3DS_DATAFILE "\n\n"
               "  Press START to exit.\n");
        while (aptMainLoop()) { hidScanInput(); if (hidKeysDown() & KEY_START) break; gspWaitForVBlank(); }
        gfxExit();
        return 0;
    }

    ss_lang_init();
    settings_load();
    ss_audio_init();

    bool is3D = osGet3DSliderState() > 0.01f;
    if (is3D) {
        gfxSetWide(false);
        gfxSet3D(true);
    } else {
        gfxSet3D(false);
        gfxSetWide(false); // Keep exact 5:3 400x240 logical aspect ratio (zero horizontal stretch on Citra & 3DS, crisp 2x HD textures!)
    }

#ifdef SS_HD
    C3D_Init(C3D_DEFAULT_CMDBUF_SIZE * 2);
    C2D_Init(8192);
#else
    C3D_Init(C3D_DEFAULT_CMDBUF_SIZE);
    C2D_Init(4096);
#endif
    C2D_Prepare();
    C3D_DepthTest(false, GPU_ALWAYS, GPU_WRITE_COLOR);

    C3D_RenderTarget *topL = C2D_CreateScreenTarget(GFX_TOP, GFX_LEFT);
    C3D_RenderTarget *topR = is3D ? C2D_CreateScreenTarget(GFX_TOP, GFX_RIGHT) : NULL;
    C3D_RenderTarget *bot  = C2D_CreateScreenTarget(GFX_BOTTOM, GFX_LEFT);

    zh_font_init("romfs:/gfx/font_zh.bcfnt");
    spr_load(&S_UI, "romfs:/gfx/ss_ui.spr");
    spr_load(&S_MAPS, "romfs:/gfx/ss_maps.spr");
    spr_load(&S_ENEMY, "romfs:/gfx/enemies.spr");
    spr_load(&S_ENEMY_WORLD, "romfs:/gfx/enemies_world.spr");
    spr_load(&S_FX, "romfs:/gfx/ss_fx.spr");
    spr_load(&S_VFX, "romfs:/gfx/ss_vfx.spr");
    spr_load(&S_JOURNAL, "romfs:/gfx/ss_journal.spr");
    spr_load(&S_NPCS, "romfs:/gfx/ss_npcs.spr");
    room_txt_cache_init();
    spr_load(&S_PROPS, "romfs:/gfx/ss_props.spr");
    spr_load(&S_TITLE, "romfs:/gfx/ss_title.spr");
    spr_load(&S_HUDSILK, "romfs:/gfx/ss_hud_silk.spr");
    spr_load(&S_BARRIER, "romfs:/gfx/ss_barrier.spr");
    spr_load(&S_COCOON, "romfs:/gfx/ss_cocoon.spr");
    spr_load(&S_EXTRA, "romfs:/gfx/ss_extra_ui.spr");
    spr_load(&S_COLLECT, "romfs:/gfx/ss_collectables.spr");
    bool okRoom = room_load(&R, "tut_01");
    bool okHornet = spr_load(&S_HORNET, "romfs:/gfx/knight.spr");
    if (!okRoom || !okHornet) {
        consoleInit(GFX_BOTTOM, NULL);
        printf("SS3DS load error: room=%d hornet=%d\nPress START to exit.\n", okRoom, okHornet);
        while (aptMainLoop()) { hidScanInput(); if (hidKeysDown() & KEY_START) break; gspWaitForVBlank(); }
        goto done;
    }

    player_init_new_game();
    player_reset(R.spawnx, R.spawny);
    g_tutStep = 0; g_tutStartX = P.x;
    spawn_enemies_for_room("tut_01");
    play_bgm_if_exists("romfs:/audio/bgm_menu.ogg", true, 0.55f, "romfs:/audio/bgm_moss.ogg");

#ifdef __HOST__
    {
        const char *lsEnv = getenv("SS_LOAD_SAVE");
        if (lsEnv && atoi(lsEnv) == 1 && save_bench_load()) {
            g_mode = GM_PLAY;
            enter_room(g_benchRoom, g_benchX, g_benchY, false);
        }
        memset(&HMET, 0, sizeof HMET);
        const char *ab = getenv("SS_ABILITIES");
        if (ab && atoi(ab) == 1) {
            P.hasDash = P.hasBrolly = P.hasWalljump = P.hasDoubleJump = true;
            P.hasChargeSlash = P.hasSuperJump = P.hasHarpoonDash = P.hasNeedolin = P.hasQuill = P.hasSprint = true;
            for (int k = 0; k < 6; k++) P.hasSilkSkill[k] = true;
        }
        const char *am = getenv("SS_ABILITY_MASK");
        if (am && *am) {
            unsigned int m = (unsigned int)strtoul(am, NULL, 0);
            P.hasDash        = (m & (1u << 0)) != 0;
            P.hasBrolly      = (m & (1u << 1)) != 0;
            P.hasWalljump    = (m & (1u << 2)) != 0;
            P.hasDoubleJump  = (m & (1u << 3)) != 0;
            P.hasChargeSlash = (m & (1u << 4)) != 0;
            P.hasSuperJump   = (m & (1u << 5)) != 0;
            P.hasHarpoonDash = (m & (1u << 6)) != 0;
            P.hasNeedolin    = (m & (1u << 7)) != 0;
            P.hasQuill       = (m & (1u << 8)) != 0;
            P.hasBind        = (m & (1u << 9)) != 0;
            P.hasSprint      = (m & (1u << 10)) != 0;
            for (int k = 0; k < 6; k++) P.hasSilkSkill[k] = (m & (1u << (11 + k))) != 0;
        }
        const char *crEnv = getenv("SS_CREST");
        if (crEnv && *crEnv) {
            int c = atoi(crEnv);
            if (c >= 0 && c < NUM_CRESTS) g_crest = c;
        }
        const char *skSel = getenv("SS_SILKSKILL");
        if (skSel && *skSel) {
            int s = atoi(skSel);
            if (s >= 0 && s < 6) P.activeSilkSkill = s;
        }
        const char *ndEnv = getenv("SS_NAIL_DMG");
        if (ndEnv && *ndEnv) P.nailDamage = atoi(ndEnv);
        const char *gmEnv = getenv("SS_GODMODE");
        if (gmEnv && atoi(gmEnv) == 1) g_hostGodMode = true;
        const char *acEnv = getenv("SS_AUTO_CHASE");
        if (acEnv && atoi(acEnv) == 1) g_hostAutoChase = true;
        const char *tbEnv = getenv("SS_TARGET_BOSS");
        if (tbEnv && atoi(tbEnv) == 1) g_hostTargetBoss = true;
        const char *tnEnv = getenv("SS_TARGET_NAME");
        if (tnEnv && *tnEnv) snprintf(g_hostTargetName, sizeof g_hostTargetName, "%s", tnEnv);
        const char *hpEnv = getenv("SS_HP");
        if (hpEnv && *hpEnv) P.hp = atoi(hpEnv);
        const char *spEnv = getenv("SS_SPOOL_UPGRADES");
        if (spEnv && *spEnv) upgrade_silk_spool(atoi(spEnv));
        const char *skEnv = getenv("SS_SILK");
        if (skEnv && *skEnv) P.silk = atoi(skEnv);
        const char *rsEnv = getenv("SS_ROSARIES");
        if (rsEnv && *rsEnv) { P.rosaries = atoi(rsEnv); g_currencyT = 5.0f; }
        const char *sfEnv = getenv("SS_STORY_FLAGS");
        if (sfEnv && *sfEnv) g_storyFlags = (u32)strtoul(sfEnv, NULL, 0);
        const char *lgEnv = getenv("SS_LANG");
        if (lgEnv && *lgEnv) ss_lang_set((SsLang)atoi(lgEnv));
        const char *twEnv = getenv("SS_TRIGGER_WISH");
        if (twEnv && atoi(twEnv) == 1) {
            quest_accept(2);
        } else if (twEnv && atoi(twEnv) == 2) {
            g_mossBerries = 3;
            quest_accept(2);
            quest_complete(2);
        } else if (twEnv && atoi(twEnv) == 3) {
            quest_accept(0);
        }
        const char *st = getenv("SS_START");
        if (st && *st) {
            char rm[40]; float sx = 0, sy = 0;
            int n = sscanf(st, "%39s %f %f", rm, &sx, &sy);
            g_mode = GM_PLAY;
            if (n == 3) { enter_room(rm, sx, sy, false); }
            else if (n == 1) { enter_room(rm, 0, 0, true); }
        }
        const char *omEnv = getenv("SS_OPEN_MENU");
        if (omEnv && atoi(omEnv) == 1) g_menuOpen = true;
        const char *mtEnv = getenv("SS_OPEN_MENU_TAB");
        if (mtEnv && *mtEnv) { g_menuOpen = true; g_menuTab = atoi(mtEnv) % 5; }
        const char *wwEnv = getenv("SS_OPEN_WISHWALL");
        if (wwEnv && *wwEnv) {
            g_wishWallBoard = atoi(wwEnv) % NUM_WISH_BOARDS;
            g_wishWallSel = wishwall_first_idx(g_wishWallBoard);
            g_wishWallOpen = true;
        }
        const char *bdEnv = getenv("SS_OPEN_BELLHOME_DESK");
        if (bdEnv && atoi(bdEnv) == 1) { g_bellhomeMask |= 31u; g_relicsHeld = 2; g_relicsSold = 1; g_craftmetal = 2; g_paleOil = 1; g_specialCharms = 7u; g_bellhomeDeskOpen = true; }
        const char *qbEnv = getenv("SS_TEST_QUEST_BANNER");
        if (qbEnv && *qbEnv) {
            int k = atoi(qbEnv);
            trigger_quest_banner(k == 4 ? 4 : (k == 2 ? 2 : 1), k == 4 ? ach_title(0) : quest_title(2),
                                 k == 4 ? ACHS[0].descZh : (k == 2 ? QUESTS[2].rewZh : ((g_lang == LANG_ZH) ? "已承接祈愿 · 查看背包[祈愿]页" : "Wish Promised")));
        }
        const char *tb2Env = getenv("SS_OPEN_TUBE");
        if (tb2Env && atoi(tb2Env) == 1) { g_tubeMask = 0x7Fu; g_tubeOpen = true; g_tubeSel = 0; }
        const char *sb2Env = getenv("SS_OPEN_SUB");
        if (sb2Env && atoi(sb2Env) == 1) { g_subMask = 0x3Fu; g_subOpen = true; g_subSel = 0; }
        const char *odEnv = getenv("SS_OPEN_DIALOGUE");
        if (odEnv && atoi(odEnv) == 1) {
            for (int i = 0; i < NUM_NPCS; i++) {
                if (npc_is_visible(i)) {
                    const char *nm = (g_lang == LANG_ZH) ? NPCS[i].nameZh :
                                     (g_lang == LANG_ES ? NPCS[i].nameEs : NPCS[i].nameEn);
                    g_dlgHasShop = NPCS[i].isShop;
                    snprintf(g_shopTitle, sizeof g_shopTitle, "%s", nm);
                    dialogue_open(nm, NPCS[i].sheet, NPCS[i].key);
                    HMET.dialoguesOpened++;
                    break;
                }
            }
        }
        const char *osEnv = getenv("SS_OPEN_SHOP");
        if (osEnv && atoi(osEnv) == 1) {
            g_shopOpen = true;
            for (int i = 0; i < NUM_NPCS; i++) {
                if (npc_is_visible(i) && NPCS[i].isShop) {
                    if (g_activeNpcIdx < 0 || fabsf(P.x - NPCS[i].x) < fabsf(P.x - NPCS[g_activeNpcIdx].x)) {
                        g_activeNpcIdx = i;
                        snprintf(g_shopTitle, sizeof g_shopTitle, "%s", NPCS[i].nameZh);
                    }
                }
            }
            g_shopSel = shop_first_visible();
        }
        const char *biEnv = getenv("SS_BUY_ITEM");
        if (biEnv && *biEnv) shop_buy(atoi(biEnv));
        HMET.minX = HMET.maxX = P.x;
        HMET.minY = HMET.maxY = P.y;
    }
#endif

    u64 last = osGetTime();
    while (aptMainLoop()) {
        ss_audio_update();
        hidScanInput();
        u32 down = hidKeysDown(), held = hidKeysHeld();
        circlePosition cp; hidCircleRead(&cp);

        u64 now = osGetTime();
        float dt = (now - last) / 1000.0f; last = now;
        if (dt > 0.05f) dt = 0.05f;
        if (dt <= 0) dt = 1.0f / 60.0f;
        g_uiClock += dt;
        hud_silk_update(dt);

        if (g_mode == GM_TITLE) {
            if (g_splashT > 0.0f) {
                g_splashT -= dt;
                if (down & (KEY_A | KEY_B | KEY_START | KEY_X | KEY_Y)) g_splashT = 0.0f;
                if (g_splashT < 0.0f) g_splashT = 0.0f;
            } else if (g_pauseOpen) {
                if (g_pausePage == 2 && g_rebindWait) {
                    if (down & (KEY_START | KEY_SELECT)) {
                        g_rebindWait = false;
                    } else {
                        for (int k = 0; k < 8; k++) {
                            if (down & REMAPPABLE_KEYS[k]) {
                                bind_set_swap(g_bindSel, REMAPPABLE_KEYS[k]);
                                settings_save();
                                g_rebindWait = false;
                                ss_audio_sfx("hit");
                                break;
                            }
                        }
                    }
                } else if (down & KEY_START) {
                    g_pauseOpen = false; g_pausePage = 0; g_rebindWait = false;
                } else if (g_pausePage == 1) {
                    if (down & KEY_DUP)   g_optSel = (g_optSel + 4) % 5;
                    if (down & KEY_DDOWN) g_optSel = (g_optSel + 1) % 5;
                    if (down & KEY_B)     { g_pauseOpen = false; g_pausePage = 0; }
                    else if (g_optSel == 0 && (down & (KEY_DLEFT | KEY_DRIGHT | KEY_A))) {
                        int step = (down & KEY_DLEFT) ? (LANG_COUNT - 1) : 1;
                        ss_lang_set((SsLang)((g_lang + step) % LANG_COUNT));
                        settings_save();
                        ss_audio_sfx("hit");
                    } else if (g_optSel == 1 && (down & (KEY_DLEFT | KEY_DRIGHT | KEY_A))) {
                        int step = (down & KEY_DLEFT) ? 4 : 1;
                        g_fontSizeIdx = (g_fontSizeIdx + step) % 5;
                        g_fontScale = FONT_SCALES[g_fontSizeIdx];
                        settings_save();
                        ss_audio_sfx("hit");
                    } else if (down & KEY_A) {
                        if (g_optSel == 2) { g_pausePage = 2; g_bindSel = 0; g_rebindWait = false; ss_audio_sfx("hit"); }
                        else if (g_optSel == 3) { g_pauseOpen = false; g_pausePage = 0; g_mode = GM_CHAPTERS; }
                        else if (g_optSel == 4) { g_pauseOpen = false; g_pausePage = 0; }
                    }
                } else {
                    if (down & KEY_DUP)   g_bindSel = (g_bindSel + ACT_COUNT) % (ACT_COUNT + 1);
                    if (down & KEY_DDOWN) g_bindSel = (g_bindSel + 1) % (ACT_COUNT + 1);
                    if (down & KEY_B)     g_pausePage = 1;
                    else if (g_bindSel < ACT_COUNT && (down & (KEY_DLEFT | KEY_DRIGHT))) {
                        int cur = 0;
                        for (int k = 0; k < 8; k++) if (REMAPPABLE_KEYS[k] == g_binds[g_bindSel]) { cur = k; break; }
                        int next = (cur + ((down & KEY_DLEFT) ? 7 : 1)) % 8;
                        bind_set_swap(g_bindSel, REMAPPABLE_KEYS[next]);
                        settings_save();
                        ss_audio_sfx("hit");
                    } else if (down & KEY_A) {
                        if (g_bindSel < ACT_COUNT) g_rebindWait = true;
                        else { binds_reset_defaults(); settings_save(); ss_audio_sfx("hit"); }
                    }
                }
            } else {
            if (down & KEY_DUP) g_titleSel = (g_titleSel + 3) % 4;
            if (down & KEY_DDOWN) g_titleSel = (g_titleSel + 1) % 4;
            if (down & (KEY_L | KEY_R)) {
                int step = (down & KEY_L) ? (LANG_COUNT - 1) : 1;
                ss_lang_set((SsLang)((g_lang + step) % LANG_COUNT));
                settings_save();
                ss_audio_sfx("hit");
            } else if (down & KEY_A) {
                if (g_titleSel == 0) {
                    g_mode = GM_SAVES;
                    g_delConfirmSlot = -1;
                }
                else if (g_titleSel == 1) { g_mode = GM_CHAPTERS; }
                else if (g_titleSel == 2) { g_pauseOpen = true; g_pausePage = 1; g_optSel = 0; g_rebindWait = false; ss_audio_sfx("hit"); }
                else if (g_titleSel == 3) break;
            }
            if (down & KEY_START) break;
            }
        } else if (g_mode == GM_SAVES) {
            if (down & KEY_DUP)   { g_saveSlot = (g_saveSlot + 3) % 4; g_delConfirmSlot = -1; }
            if (down & KEY_DDOWN) { g_saveSlot = (g_saveSlot + 1) % 4; g_delConfirmSlot = -1; }
            if (down & KEY_B) {
                if (g_delConfirmSlot >= 0) g_delConfirmSlot = -1;
                else g_mode = GM_TITLE;
            }
            if (down & KEY_X) {
                SaveSlotSummary sm; save_probe_slot(g_saveSlot, &sm);
                if (sm.exists) {
                    if (g_delConfirmSlot == g_saveSlot) {
                        save_delete_slot(g_saveSlot);
                        g_delConfirmSlot = -1;
                        ss_audio_sfx("hit");
                    } else {
                        g_delConfirmSlot = g_saveSlot;
                    }
                }
            }
            if (down & KEY_Y) { g_steelSoul = !g_steelSoul; ss_audio_sfx("hit"); }
            if (down & KEY_A) {
                g_delConfirmSlot = -1;
                bool wantSteel = g_steelSoul;
                player_init_new_game();
                if (save_bench_load()) {
                    g_mode = GM_PLAY;
                    enter_room(g_benchRoom, g_benchX, g_benchY, false);
                    player_reset(g_benchX, g_benchY);
                } else {
                    g_steelSoul = wantSteel;
                    g_wakePending = true; g_tutStep = 0; g_mode = GM_PROLOGUE; g_seqT = 0.0f;
                    ss_audio_stop_bgm();
                }
            }
        } else if (g_mode == GM_CHAPTERS) {
            if (down & KEY_DUP) g_chapSel = (g_chapSel + NUM_CHAPS - 1) % NUM_CHAPS;
            if (down & KEY_DDOWN) g_chapSel = (g_chapSel + 1) % NUM_CHAPS;
            if (down & KEY_B) g_mode = GM_TITLE;
            if (down & KEY_A) {
                const ChapEntry *c = &CHAPS[g_chapSel];
                if (c->kind == 1) { g_mode = GM_PROLOGUE; g_seqT = 0.0f; ss_audio_stop_bgm(); }
                else if (c->kind == 2) { start_cutscene(c->target, false, c->act == 3 ? "abyss_01" : "bonetown"); }
                else if (c->kind == 3) { start_act_card(c->act, c->target); }
                else { g_mode = GM_PLAY; enter_room(c->target, 0, 0, true); }
            }
        } else if (g_mode == GM_PROLOGUE) {
            g_seqT += dt;
            if (g_seqT > 20.0f || (g_seqT > 1.0f && (down & (KEY_A | KEY_B | KEY_START)))) {
                start_cutscene("intro_cinematic", true, "tut_01");
            }
        } else if (g_mode == GM_VIDEO) {
            if (ss_video_update(dt, down)) {
                if (g_playActAfterVideo) start_act_card(1, g_nextRoomAfterSeq);
                else {
                    g_mode = GM_PLAY;
                    if (strcmp(R.id, g_nextRoomAfterSeq) != 0)
                        enter_room(g_nextRoomAfterSeq, 0, 0, true);
                    else
                        g_gateCd = 0.25f;
                }
            }
        } else if (g_mode == GM_ACTCARD) {
            g_seqT += dt;
            if (!g_actSfx2Played && g_seqT > 1.3f) { g_actSfx2Played = true; ss_audio_sfx("act_card2"); }
            if (g_seqT > 4.6f || (g_seqT > 1.0f && (down & (KEY_A | KEY_B | KEY_START)))) {
                g_mode = GM_PLAY;
                enter_room(g_nextRoomAfterSeq, 0, 0, true);
                if (!strcmp(g_nextRoomAfterSeq, "tut_01") && g_wakePending) {
                    g_wakePending = false;
                    /* Snap Hornet firmly onto solid floor before starting tut_01 awakening cutscene (never float!) */
                    int ix = (int)floorf(P.x), iy = (int)floorf(P.y);
                    int tries = 0;
                    while (!room_solid(&R, ix, iy - 1) && iy > 2 && tries++ < 24) iy--;
                    P.y = (float)iy;
                    P.vy = 0.0f; P.onGround = true;
                    camx = P.x; camy = P.y + 1.5f;
                    g_wakeT = 0.01f; g_wakeNeedleSfx = false;
                    g_tutStep = 0; g_tutStartX = P.x;
                    play_anim("Wake Up Ground", true);
                }
            }
        } else {
            // GM_PLAY
            if (g_pauseOpen) {
                if (g_pausePage == 2 && g_rebindWait) {
                    if (down & (KEY_START | KEY_SELECT)) {
                        g_rebindWait = false;
                    } else {
                        for (int k = 0; k < 8; k++) {
                            if (down & REMAPPABLE_KEYS[k]) {
                                bind_set_swap(g_bindSel, REMAPPABLE_KEYS[k]);
                                settings_save();
                                g_rebindWait = false;
                                ss_audio_sfx("hit");
                                break;
                            }
                        }
                    }
                } else if (down & KEY_START) {
                    g_pauseOpen = false; g_pausePage = 0; g_rebindWait = false;
                } else if (g_pausePage == 0) {
                    if (down & KEY_DUP)   g_pauseSel = (g_pauseSel + 2) % 3;
                    if (down & KEY_DDOWN) g_pauseSel = (g_pauseSel + 1) % 3;
                    if (down & KEY_B)     g_pauseOpen = false;
                    else if (down & KEY_A) {
                        if (g_pauseSel == 0) g_pauseOpen = false;
                        else if (g_pauseSel == 1) { g_pausePage = 1; g_optSel = 0; g_rebindWait = false; ss_audio_sfx("hit"); }
                        else if (g_pauseSel == 2) { g_pauseOpen = false; g_pausePage = 0; g_mode = GM_TITLE; }
                    }
                } else if (g_pausePage == 1) {
                    if (down & KEY_DUP)   g_optSel = (g_optSel + 4) % 5;
                    if (down & KEY_DDOWN) g_optSel = (g_optSel + 1) % 5;
                    if (down & KEY_B)     g_pausePage = 0;
                    else if (g_optSel == 0 && (down & (KEY_DLEFT | KEY_DRIGHT | KEY_A))) {
                        int step = (down & KEY_DLEFT) ? (LANG_COUNT - 1) : 1;
                        ss_lang_set((SsLang)((g_lang + step) % LANG_COUNT));
                        settings_save();
                        ss_audio_sfx("hit");
                    } else if (g_optSel == 1 && (down & (KEY_DLEFT | KEY_DRIGHT | KEY_A))) {
                        int step = (down & KEY_DLEFT) ? 4 : 1;
                        g_fontSizeIdx = (g_fontSizeIdx + step) % 5;
                        g_fontScale = FONT_SCALES[g_fontSizeIdx];
                        settings_save();
                        ss_audio_sfx("hit");
                    } else if (down & KEY_A) {
                        if (g_optSel == 2) { g_pausePage = 2; g_bindSel = 0; g_rebindWait = false; ss_audio_sfx("hit"); }
                        else if (g_optSel == 3) { g_pauseOpen = false; g_pausePage = 0; g_mode = GM_CHAPTERS; }
                        else if (g_optSel == 4) { g_pausePage = 0; }
                    }
                } else {
                    if (down & KEY_DUP)   g_bindSel = (g_bindSel + ACT_COUNT) % (ACT_COUNT + 1);
                    if (down & KEY_DDOWN) g_bindSel = (g_bindSel + 1) % (ACT_COUNT + 1);
                    if (down & KEY_B)     g_pausePage = 1;
                    else if (g_bindSel < ACT_COUNT && (down & (KEY_DLEFT | KEY_DRIGHT))) {
                        int cur = 0;
                        for (int k = 0; k < 8; k++) if (REMAPPABLE_KEYS[k] == g_binds[g_bindSel]) { cur = k; break; }
                        int next = (cur + ((down & KEY_DLEFT) ? 7 : 1)) % 8;
                        bind_set_swap(g_bindSel, REMAPPABLE_KEYS[next]);
                        settings_save();
                        ss_audio_sfx("hit");
                    } else if (down & KEY_A) {
                        if (g_bindSel < ACT_COUNT) g_rebindWait = true;
                        else { binds_reset_defaults(); settings_save(); ss_audio_sfx("hit"); }
                    }
                }
            } else {
            if (down & KEY_START) {
                g_pauseOpen = true; g_pausePage = 0; g_pauseSel = 0; g_optSel = 0; g_rebindWait = false;
                g_menuOpen = false; g_shopOpen = false; g_bellwayOpen = false; g_wishWallOpen = false; g_bellhomeDeskOpen = false; D.open = false;
            }
            if ((down & KEY_ZL) && (held & KEY_ZR) && (held & KEY_SELECT) && !g_pauseOpen) { g_mode = GM_CHAPTERS; g_menuOpen = false; g_shopOpen = false; g_wishWallOpen = false; g_bellhomeDeskOpen = false; D.open = false; }

    if (g_fadeT > 0) { g_fadeT -= dt; if (g_fadeT < 0) g_fadeT = 0; }
            if (g_shakeT > 0) { g_shakeT -= dt; if (g_shakeT < 0) g_shakeT = 0; }
            if (g_currencyT > 0) { g_currencyT -= dt; if (g_currencyT < 0) g_currencyT = 0; }
            if (g_gateCd > 0) { g_gateCd -= dt; if (g_gateCd < 0) g_gateCd = 0; }
            if (g_benchMsgT > 0) { g_benchMsgT -= dt; if (g_benchMsgT < 0) g_benchMsgT = 0; }
            if (g_shopMsgT > 0) { g_shopMsgT -= dt; if (g_shopMsgT < 0) g_shopMsgT = 0; }
            if (g_areaBannerT > 0) { g_areaBannerT -= dt; if (g_areaBannerT < 0) g_areaBannerT = 0; }
            if (g_bossTitleT > 0) { g_bossTitleT -= dt; if (g_bossTitleT < 0) g_bossTitleT = 0; }
            if (g_bossIntroT > 0) { g_bossIntroT -= dt; if (g_bossIntroT < 0) g_bossIntroT = 0; }
            if (g_saveIconT > 0) { g_saveIconT -= dt; if (g_saveIconT < 0) g_saveIconT = 0; }
            if (g_upgPopT > 0) { g_upgPopT -= dt; if (g_upgPopT < 0) g_upgPopT = 0; }
            if (g_colMsgT > 0) { g_colMsgT -= dt; if (g_colMsgT < 0) g_colMsgT = 0; }
            if (g_actCardT > 0) { g_actCardT -= dt; if (g_actCardT < 0) g_actCardT = 0; }
            if (g_questBannerT > 0) { g_questBannerT -= dt; if (g_questBannerT < 0) g_questBannerT = 0; }
            if (g_bugCryCd > 0) { g_bugCryCd -= dt; if (g_bugCryCd < 0) g_bugCryCd = 0; }
            if (g_hornetVoiceCd > 0) { g_hornetVoiceCd -= dt; if (g_hornetVoiceCd < 0) g_hornetVoiceCd = 0; }
            /* Bellhome Spa gentle Silk regeneration inside belltown_room_spare */
            if (!strcmp(R.id, "belltown_room_spare") && (g_bellhomeMask & (1u << 3)) && fabsf(P.x - 22.0f) < 2.8f) {
                g_spaTickT += dt;
                if (g_spaTickT >= 0.85f) {
                    g_spaTickT = 0.0f;
                    if (P.silk < P.silkMax) P.silk++;
                    burst_parts(22.0f, 6.8f, 4, 1.8f, 0.65f, 2.2f, -3.5f, 190, 235, 255);
                }
            }
            /* Sprintmaster Timed Race update inside sprintmaster_cave */
            if (g_raceActive && !strcmp(R.id, "sprintmaster_cave")) {
                g_raceT -= dt;
                if (P.x >= 184.0f) {
                    g_raceActive = false;
                    float used = 20.0f - g_raceT;
                    if (g_raceBest <= 0.0f || used < g_raceBest) g_raceBest = used;
                    P.rosaries += 200;
                    g_specialCharms |= (1u << 3); /* Sprintmaster Charm: +15% Speed */
                    g_currencyT = 3.5f;
                    ach_unlock(6);
                    trigger_quest_banner(2, (g_lang == LANG_ZH) ? "纺络竞速冠军！" : "Sprintmaster Champion!",
                                         (g_lang == LANG_ZH) ? "+200 念珠 · 移速永久+15%" : "+200 Rosaries · +15% Speed");
                } else if (g_raceT <= 0.0f) {
                    g_raceActive = false; g_raceT = 0.0f;
                    trigger_quest_banner(3, (g_lang == LANG_ZH) ? "竞速超时！" : "Time's Up!",
                                         (g_lang == LANG_ZH) ? "返回起点旗帜可再次挑战" : "Return to start banner to retry");
                }
            }
            update_npcs(dt);
            if (g_tubeOpen) {
                if (down & KEY_DUP)   { g_tubeSel = (g_tubeSel + NUM_TUBES - 1) % NUM_TUBES; ss_audio_sfx("hit"); }
                if (down & KEY_DDOWN) { g_tubeSel = (g_tubeSel + 1) % NUM_TUBES; ss_audio_sfx("hit"); }
                if (down & KEY_A) {
                    if (g_tubeMask & (1u << g_tubeSel)) {
                        g_tubeOpen = false;
                        ach_unlock(14);
                        ss_audio_sfx("bind");
                        enter_room(TUBES[g_tubeSel].room, TUBES[g_tubeSel].x, TUBES[g_tubeSel].y, false);
                    }
                }
                if (down & KEY_B) g_tubeOpen = false;
            } else if (g_subOpen) {
                if (down & KEY_DUP)   { g_subSel = (g_subSel + NUM_SUBS - 1) % NUM_SUBS; ss_audio_sfx("hit"); }
                if (down & KEY_DDOWN) { g_subSel = (g_subSel + 1) % NUM_SUBS; ss_audio_sfx("hit"); }
                if (down & KEY_A) {
                    if (g_subMask & (1u << g_subSel)) {
                        g_subOpen = false;
                        ach_unlock(14);
                        ss_audio_sfx("bind");
                        enter_room(SUBS[g_subSel].room, SUBS[g_subSel].x, SUBS[g_subSel].y, false);
                    }
                }
                if (down & KEY_B) g_subOpen = false;
            } else if (g_bellhomeDeskOpen) {
                if (down & (KEY_A | KEY_B)) g_bellhomeDeskOpen = false;
            } else if (g_wishWallOpen) {
                if (down & KEY_DUP)   { g_wishWallSel = wishwall_step_idx(g_wishWallBoard, g_wishWallSel, -1); ss_audio_sfx("hit"); }
                if (down & KEY_DDOWN) { g_wishWallSel = wishwall_step_idx(g_wishWallBoard, g_wishWallSel, 1);  ss_audio_sfx("hit"); }
                if (down & KEY_A) {
                    int qi = g_wishWallSel;
                    if (g_questsCompleted & (1u << qi)) {
                        snprintf(g_shopMsg, sizeof g_shopMsg, "%s", (g_lang == LANG_ZH) ? "该祈愿已经达成！" : "Wish already granted!");
                        g_shopMsgT = 1.6f;
                    } else if (quest_can_turn_in(qi)) {
                        quest_complete(qi);
                    } else if (!(g_questsAccepted & (1u << qi))) {
                        quest_accept(qi);
                    } else {
                        snprintf(g_shopMsg, sizeof g_shopMsg, "%s (%d/%d)",
                                 (g_lang == LANG_ZH) ? "祈愿尚未满足条件" : "Wish goal not yet met",
                                 quest_progress(qi), QUESTS[qi].goal);
                        g_shopMsgT = 1.8f;
                    }
                }
                if (down & KEY_B) g_wishWallOpen = false;
            } else if (g_bellwayOpen) {
                if (down & KEY_DUP) {
                    for (int k = 1; k <= NUM_BELLWAYS; k++) {
                        int cand = (g_bellwaySel + NUM_BELLWAYS - k) % NUM_BELLWAYS;
                        if (g_bellwayMask & (1u << cand)) { g_bellwaySel = cand; break; }
                    }
                }
                if (down & KEY_DDOWN) {
                    for (int k = 1; k <= NUM_BELLWAYS; k++) {
                        int cand = (g_bellwaySel + k) % NUM_BELLWAYS;
                        if (g_bellwayMask & (1u << cand)) { g_bellwaySel = cand; break; }
                    }
                }
                if (down & KEY_A) {
                    if (g_bellwayMask & (1u << g_bellwaySel)) {
                        g_bellwayOpen = false;
                        ss_audio_sfx("h_bell");
                        enter_room_gate(BELLWAYS[g_bellwaySel].room, NULL);
                    }
                }
                if (down & KEY_B) g_bellwayOpen = false;
            } else if (g_shopOpen) {
                if (down & KEY_DUP)   g_shopSel = shop_step_visible(g_shopSel, -1);
                if (down & KEY_DDOWN) g_shopSel = shop_step_visible(g_shopSel, 1);
                if (down & KEY_A)     shop_buy(g_shopSel);
                if (down & KEY_B)     g_shopOpen = false;
            } else if (D.open) {
                if (g_dlgHasShop && (down & KEY_X)) {
                    D.open = false;
                    g_shopOpen = true;
                    g_shopSel = shop_first_visible();
                } else if (down & (KEY_A | KEY_B)) {
                    D.cur++;
                    if (D.cur < D.npages) {
                        if (D.isHornet[D.cur]) {
                            static const char *const VH[5] = { "v_hornet_0", "v_hornet_1", "v_hornet_2", "v_hornet_3", "v_hornet_4" };
                            ss_audio_sfx(VH[D.cur % 5]);
                        } else {
                            const char *v = npc_voice_for_speaker(D.speaker, D.cur);
                            if (v) ss_audio_sfx(v);
                        }
                    }
                    if (D.cur >= D.npages) {
                        D.open = false;
                        if (g_storyDlgStage == 1) {
                            const char *mn = (g_lang == LANG_ZH) ? "教堂侍女" : (g_lang == LANG_ES ? "Cuidadora" : "Chapel Maid");
                            g_storyDlgStage = 2;
                            dialogue_open(mn, "Bonebottom", "BB_CARETAKER_MEET_1");
                        } else if (g_storyDlgStage == 2) {
                            const char *mn = (g_lang == LANG_ZH) ? "教堂侍女" : (g_lang == LANG_ES ? "Cuidadora" : "Chapel Maid");
                            g_storyDlgStage = 3;
                            dialogue_open(mn, "Bonebottom", "BB_CARETAKER_MEET_2");
                        } else if (g_storyDlgStage == 3) {
                            const char *mn = (g_lang == LANG_ZH) ? "教堂侍女" : (g_lang == LANG_ES ? "Cuidadora" : "Chapel Maid");
                            g_storyDlgStage = 4;
                            dialogue_open(mn, "Bonebottom", "BB_CARETAKER_MEET_3");
                        } else if (g_storyDlgStage == 4) {
                            g_storyDlgStage = 0;
                            g_activeNpcIdx = -1;
                            play_anim("Idle", true);
                            quest_accept(0); /* Reveal New Objective: The Great Citadel! */
                        }
                    }
                }
            } else {
                if (down & KEY_SELECT) { g_menuOpen = !g_menuOpen; ss_audio_sfx("sfx_map_open"); }
                if (g_menuOpen) {
                    if (down & KEY_L) { g_menuTab = (g_menuTab + 4) % 5; ss_audio_sfx("hit"); }
                    if (down & KEY_R) { g_menuTab = (g_menuTab + 1) % 5; ss_audio_sfx("hit"); }
                    if (g_menuTab == 0) {
                        if (down & KEY_DUP)   g_invSel = (g_invSel + 8) % 9;
                        if (down & KEY_DDOWN) g_invSel = (g_invSel + 1) % 9;
                        if ((down & KEY_A) && g_invSel < 6) {
                            if (P.hasSilkSkill[g_invSel]) { P.activeSilkSkill = g_invSel; ss_audio_sfx("hit"); }
                            else { snprintf(g_shopMsg, sizeof g_shopMsg, "%s", (g_lang == LANG_ZH) ? "尚未习得该灵丝技" : "Skill not learned"); g_shopMsgT = 1.3f; }
                        }
                    } else if (g_menuTab == 1) {
                        if (down & KEY_DLEFT) {
                            for (int k = 1; k <= NUM_CRESTS; k++) {
                                int cand = (g_crest + NUM_CRESTS - k) % NUM_CRESTS;
                                if (crest_is_owned(cand)) { g_crest = cand; break; }
                            }
                        }
                        if (down & KEY_DRIGHT) {
                            for (int k = 1; k <= NUM_CRESTS; k++) {
                                int cand = (g_crest + k) % NUM_CRESTS;
                                if (crest_is_owned(cand)) { g_crest = cand; break; }
                            }
                        }
                        if (down & KEY_DUP) g_toolSel = (g_toolSel + NUM_TOOLS - 1) % NUM_TOOLS;
                        if (down & KEY_DDOWN) g_toolSel = (g_toolSel + 1) % NUM_TOOLS;
                        if (down & KEY_ZR) P.activeTool = (P.activeTool + 1) % 3;
                        if (down & KEY_A) {
                            if (tool_is_owned(g_toolSel)) TOOLS[g_toolSel].equipped = !TOOLS[g_toolSel].equipped;
                            else { snprintf(g_shopMsg, sizeof g_shopMsg, "%s", (g_lang == LANG_ZH) ? "尚未获得该工具" : "Tool not owned"); g_shopMsgT = 1.4f; }
                        }
                    } else if (g_menuTab == 2) {
                        if (down & KEY_DUP)   { g_questTabSel = (g_questTabSel + NUM_QUESTS - 1) % NUM_QUESTS; ss_audio_sfx("hit"); }
                        if (down & KEY_DDOWN) { g_questTabSel = (g_questTabSel + 1) % NUM_QUESTS; ss_audio_sfx("hit"); }
                    } else if (g_menuTab == 3) {
                        float ps = 95.0f * dt;
                        if (held & KEY_DLEFT)  g_mapPanX += ps;
                        if (held & KEY_DRIGHT) g_mapPanX -= ps;
                        if (held & KEY_DUP)    g_mapPanY += ps;
                        if (held & KEY_DDOWN)  g_mapPanY -= ps;
                        if (g_mapPanX < -120.0f) g_mapPanX = -120.0f;
                        if (g_mapPanX >  120.0f) g_mapPanX =  120.0f;
                        if (g_mapPanY < -90.0f)  g_mapPanY = -90.0f;
                        if (g_mapPanY >  90.0f)  g_mapPanY =  90.0f;
                        if (down & KEY_A) { g_mapPanX = 0.0f; g_mapPanY = 0.0f; }
                    } else {
                        if (down & KEY_X) { g_jrnModeLog = !g_jrnModeLog; ss_audio_sfx("hit"); }
                        if (g_jrnModeLog) {
                            if (g_nJrnLog > 0) {
                                if (down & KEY_DUP)   { g_jrnLogSel = (g_jrnLogSel + g_nJrnLog - 1) % g_nJrnLog; ss_audio_sfx("hit"); }
                                if (down & KEY_DDOWN) { g_jrnLogSel = (g_jrnLogSel + 1) % g_nJrnLog; ss_audio_sfx("hit"); }
                            }
                        } else {
                            if (down & KEY_DLEFT)  { g_jrnSel = (g_jrnSel + 15) % 16; ss_audio_sfx("hit"); }
                            if (down & KEY_DRIGHT) { g_jrnSel = (g_jrnSel + 1) % 16;  ss_audio_sfx("hit"); }
                            if (down & KEY_DUP)    { g_jrnSel = (g_jrnSel + 12) % 16; ss_audio_sfx("hit"); }
                            if (down & KEY_DDOWN)  { g_jrnSel = (g_jrnSel + 4) % 16;  ss_audio_sfx("hit"); }
                        }
                    }
                    if (down & KEY_B) g_menuOpen = false;
                }

                if (g_hitstopT > 0) {
                    g_hitstopT -= dt;
                    if (g_hitstopT < 0) g_hitstopT = 0;
                } else if (g_wakeT > 0.0f) {
                    /* Official tut_01 Tutorial Intro Cutscene: plays authentic 33-frame Wake Up Ground recovery animation! */
                    g_wakeT += dt;
                    if (g_wakeT < 0.65f) g_fadeT = 0.30f * (1.0f - g_wakeT / 0.65f);
                    play_anim("Wake Up Ground", false);
                    player_step_anim(dt);
                    if (g_wakeT >= 1.85f && !g_wakeNeedleSfx) {
                        g_wakeNeedleSfx = true;
                        ss_audio_sfx("hit");
                        vfx_spawn("rping_", 3, P.x + 1.4f, P.y + 0.6f, 0.45f, 0.85f, 1.55f, false, true);
                        vfx_spawn("dream_wisp", 1, P.x, P.y + 1.3f, 0.70f, 0.65f, 1.15f, false, true);
                        burst_parts(P.x + 1.4f, P.y + 0.4f, 10, 5.5f, 0.35f, 2.4f, 10.0f, 235, 245, 230);
                    }
                    update_parts(dt);
                    update_vfx(dt);
                    if (g_wakeT >= 2.85f || (g_wakeT > 0.6f && (down & (KEY_A | KEY_B)))) {
                        g_wakeT = 0.0f; g_fadeT = 0.0f;
                        /* Match real Silksong tut_01 Bind Ready: injured (Idle Hurt) + full spool so player can Bind immediately! */
                        P.hp = 3; P.silk = P.silkMax; P.hasBind = true;
                        g_tutStep = 0; g_tutStartX = P.x;
                        play_anim("Idle Hurt", true);
                        burst_parts(P.x, P.y + 0.5f, 12, 4.5f, 0.35f, 2.4f, 8.0f, 195, 215, 185);
                    }
                } else if (g_faintT > 0.0f) {
                    /* Bonebottom collapse & fade -> wake up to Chapel Maid dialogue */
                    g_faintT -= dt;
                    P.vx = 0; P.vy = 0;
                    play_anim(g_faintT > 0.65f ? "Death" : "Wake Up Ground", false);
                    player_step_anim(dt);
                    if (g_faintT <= 0.0f) {
                        g_faintT = 0.0f;
                        const char *mn = (g_lang == LANG_ZH) ? "教堂侍女" : (g_lang == LANG_ES ? "Cuidadora" : "Chapel Maid");
                        g_activeNpcIdx = 0; /* Chapel Maid is NPCS[0] — animate talking & keep permanent! */
                        g_npcState[0].facing = (P.x < NPCS[0].x) ? -1 : 1;
                        g_storyDlgStage = 1;
                        g_dlgHasShop = false;
                        play_anim("Wake Up Ground", true);
                        dialogue_open(mn, "Bonebottom", "BB_CARETAKER_PRE_MEET");
#ifdef __HOST__
                        HMET.dialoguesOpened++;
#endif
                    }
                } else if (!g_menuOpen) {
                    /* Playable Story Triggers */
                    if (!D.open && g_weakT <= 0.0f) {
                        if (!strcmp(R.id, "tut_01") && !(g_storyFlags & STORY_TUT01_WEAK) && P.onGround && P.y >= 24.0f && P.x <= 34.0f) {
                            g_storyFlags |= STORY_TUT01_WEAK;
                            g_weakMode = 1; g_weakT = 3.5f; g_weakShakeCd = 0.1f; g_shakeT = 0.55f;
                        } else if (!strcmp(R.id, "tut_03") && !(g_storyFlags & STORY_TUT03_WEAK) && !g_bossDefeated && P.onGround && P.x >= 84.0f) {
                            g_storyFlags |= STORY_TUT03_WEAK;
                            g_weakMode = 1; g_weakT = 3.0f; g_weakShakeCd = 0.1f; g_shakeT = 0.45f;
                        } else if (!strcmp(R.id, "tut_04") && !(g_storyFlags & STORY_TUT04_CHAPEL)) {
                            g_storyFlags |= STORY_TUT04_CHAPEL;
                            g_shakeT = 0.35f;
                            snprintf(g_shopMsg, sizeof g_shopMsg, "%s",
                                     (g_lang == LANG_ZH) ? "破败礼拜堂 · 静谧的回响" : (g_lang == LANG_ES ? "Capilla en ruinas · Un eco débil" : "Ruined Chapel · A faint echo"));
                            g_shopMsgT = 3.2f;
                        } else if (!strcmp(R.id, "bonetown") && !(g_storyFlags & STORY_BONETOWN_WEAK) && P.x < 75.0f && P.onGround && P.y >= 5.5f && (P.x >= 56.0f || P.x <= 51.5f)) {
                            g_weakMode = 2; g_weakT = 18.0f; g_weakShakeCd = 0.1f; g_shakeT = 0.50f;
                        } else if (!strcmp(R.id, "belltown") && !(g_storyFlags & STORY_BELLTOWN_HAUNT)) {
                            g_storyFlags |= STORY_BELLTOWN_HAUNT;
                            start_cutscene("bellhart_intro", false, "belltown");
                        } else if ((!strcmp(R.id, "dock_01") || !strcmp(R.id, "bone_east_12")) && !(g_storyFlags & STORY_LACE_INTRO)) {
                            g_storyFlags |= STORY_LACE_INTRO;
                            start_cutscene("lace_battle", false, R.id);
                        } else if (!strcmp(R.id, "abyss_01") && !(g_storyFlags & STORY_ACT3_INTRO)) {
                            g_storyFlags |= STORY_ACT3_INTRO;
                            start_cutscene("act_03_intro", false, "abyss_01");
                        } else if (!strcmp(R.id, "song_01") && !(g_storyFlags & STORY_CITADEL_ARRIVE)) {
                            g_storyFlags |= STORY_CITADEL_ARRIVE;
                            start_act_card(2, "song_01");
                        }
                    }
                    if (g_weakT > 0.0f) {
                        g_weakT -= dt;
                        g_weakShakeCd -= dt;
                        if (g_weakShakeCd <= 0.0f) { g_shakeT = 0.14f; g_weakShakeCd = 1.25f; }
                        if (g_weakMode == 2 && (P.x >= 68.0f || g_weakT <= 0.0f)) {
                            g_storyFlags |= STORY_BONETOWN_WEAK;
                            g_weakT = 0.0f; g_weakMode = 0;
                            g_faintT = 1.6f; P.vx = 0; P.vy = 0;
                            vfx_spawn("death_fx_", 4, P.x, P.y + 0.6f, 0.65f, 0.85f, 1.55f, false, true);
                            vfx_spawn("shade_", 4, P.x, P.y + 0.9f, 0.60f, 0.80f, 1.40f, false, true);
                            play_anim("Idle Hurt", true);
                        } else if (g_weakT <= 0.0f) {
                            g_weakT = 0.0f; g_weakMode = 0;
                        }
                    }
                    if (g_faintT <= 0.0f) {
                        // Check D-Pad Up to Collect Ability Pickup, Rest at Bench, OR Talk to nearby NPC!
                    if (down & KEY_DUP) {
                        bool acted = false;
                        for (int i = 0; i < R.npickups; i++) {
                            if (!R.pickups[i].collected && fabsf(P.x - R.pickups[i].x) < 2.6f && fabsf((P.y + 1.0f) - R.pickups[i].y) < 2.8f) {
                                if (!strcmp(R.pickups[i].kind, "spool_fragment") || !strcmp(R.pickups[i].kind, "mask_shard")) {
                                    R.pickups[i].collected = true;
                                    pickup_mark_collected(R.id, R.pickups[i].kind, R.pickups[i].x, R.pickups[i].y);
                                    unlock_pickup_kind(R.pickups[i].kind);
                                    spawn_wave_fx(R.pickups[i].x, R.pickups[i].y, 1.8f);
                                    ss_audio_sfx("bind");
                                    burst_parts(R.pickups[i].x, R.pickups[i].y + 0.3f, 20, 7.0f, 0.52f, 2.8f, -2.0f, 255, 250, 235);
#ifdef __HOST__
                                    HMET.pickupsCollected++;
#endif
                                } else if (g_pickupIdx < 0) {
                                    g_pickupIdx = i;
                                    g_pickupPhase = 1;
                                    g_pickupT = 0.55f;
                                    g_pickupAnim = R.pickups[i].animType;
                                    P.vx = 0;
                                    play_anim(g_pickupAnim ? "Collect Stand 1" : "Collect Normal 1", false);
                                }
                                acted = true;
                                break;
                            }
                        }
                        if (!acted && !g_arenaLocked) {
                            for (int i = 0; i < R.ngates; i++) {
                                Gate *g = &R.gates[i];
                                if (!strcmp(g->name, "door_fastTravel") &&
                                    P.x >= g->x0 - 2.0f && P.x <= g->x1 + 2.0f && P.y >= g->y0 - 1.5f && P.y <= g->y1 + 2.0f) {
                                    g_bellwayOpen = true;
                                    g_bellwaySel = 0;
                                    bool matched = false;
                                    for (int bi = 0; bi < NUM_BELLWAYS; bi++) {
                                        if (!strcmp(R.id, BELLWAYS[bi].room)) { g_bellwaySel = bi; matched = true; break; }
                                    }
                                    if (!matched && g_bellwayMask) {
                                        for (int bi = 0; bi < NUM_BELLWAYS; bi++) {
                                            if (g_bellwayMask & (1u << bi)) { g_bellwaySel = bi; break; }
                                        }
                                    }
                                    acted = true;
                                    break;
                                }
                            }
                        }
                        /* Always allow resting at a Bench BEFORE nearby props/wishboards so benches are never hijacked */
                        if (!acted) {
                            for (int i = 0; i < R.nbenches; i++) {
                                if (fabsf(P.x - R.benches[i].x) < 2.2f && fabsf(P.y - R.benches[i].y) < 2.5f) {
                                    P.hp = P.maxHp; P.silk = P.silkMax;
                                    P.sitting = true; P.x = R.benches[i].x; P.vx = 0; P.vy = 0;
                                    if (tool_is_owned(2) || tool_is_owned(4)) {
                                        while (P.toolAmmo < 10 && (P.shards >= 2 || P.toolAmmo < 4)) {
                                            if (P.shards >= 2) P.shards -= 2;
                                            P.toolAmmo++;
                                        }
                                    }
                                    save_bench_store(R.id, R.benches[i].x, R.benches[i].y);
                                    ss_audio_sfx("sfx_bench");
#ifdef __HOST__
                                    HMET.benchesRested++;
#endif
                                    burst_parts(P.x, P.y + 1.0f, 16, 4.5f, 0.55f, 2.8f, -2.0f, 255, 248, 220);
                                    acted = true;
                                    break;
                                }
                            }
                        }
                        if (!acted) {
                            for (int i = 0; i < R.nmechs; i++) {
                                MechObj *m = &R.mechs[i];
                                if (m->triggered && m->kind != 3) continue;
                                /* Use exact WISH_BOARDS[] coordinates for bonetown/belltown/song_enclave instead of noisy Unity sub-objects */
                                if (m->kind == 3 && (!strcmp(R.id, "bonetown") || !strcmp(R.id, "belltown") || !strcmp(R.id, "song_enclave")))
                                    continue;
                                if ((m->kind == 2 || m->kind == 3) && fabsf(P.x - m->x) < 2.8f && fabsf(P.y - m->y) < 3.0f) {
                                    if (m->kind == 2) {
                                        if (P.rosaries >= 30) {
                                            P.rosaries -= 30;
                                            m->triggered = true;
                                            char mk[32]; snprintf(mk, sizeof mk, "mech_%d", m->kind);
                                            pickup_mark_collected(R.id, mk, m->x, m->y);
                                            P.hp = P.maxHp; P.silk = P.silkMax;
                                            ss_audio_sfx("sfx_toll");
                                            snprintf(g_shopMsg, sizeof g_shopMsg, "%s", (g_lang == LANG_ZH) ? "投币机已激活！" : (g_lang == LANG_ES ? "¡Peaje activado!" : "Toll paid!"));
                                        } else {
                                            snprintf(g_shopMsg, sizeof g_shopMsg, "%s", (g_lang == LANG_ZH) ? "念珠不足 (需要 30)" : (g_lang == LANG_ES ? "Faltan rosarios (30)" : "Need 30 Rosaries"));
                                        }
                                        g_shopMsgT = 2.4f;
                                    } else {
                                        /* Open authentic Wish Wall UI instead of stub */
                                        int wb = (!strcmp(R.id, "belltown")) ? 1 : ((!strcmp(R.id, "song_enclave")) ? 2 : 0);
                                        g_wishWallBoard = wb;
                                        g_wishWallSel = wishwall_first_idx(wb);
                                        g_wishWallOpen = true;
                                        ss_audio_sfx("hit");
                                    }
                                    acted = true;
                                    break;
                                }
                            }
                        }
                        /* Ventrica Tubes, Bay Submersible, Deep Docks Diving Bell, & Sprintmaster Race Start */
                        if (!acted) {
                            for (int ti = 0; ti < NUM_TUBES; ti++) {
                                if (!strcmp(TUBES[ti].room, R.id) && fabsf(P.x - TUBES[ti].x) < 2.8f && fabsf(P.y - TUBES[ti].y) < 3.5f) {
                                    g_tubeMask |= (1u << ti) | 1u;
                                    g_tubeSel = ti; g_tubeOpen = true;
                                    ss_audio_sfx("hit"); acted = true; break;
                                }
                            }
                        }
                        if (!acted) {
                            for (int si = 0; si < NUM_SUBS; si++) {
                                if (!strcmp(SUBS[si].room, R.id) && fabsf(P.x - SUBS[si].x) < 3.0f && fabsf(P.y - SUBS[si].y) < 3.5f) {
                                    g_subMask |= (1u << si) | 1u;
                                    g_subSel = si; g_subOpen = true;
                                    ss_audio_sfx("hit"); acted = true; break;
                                }
                            }
                        }
                        if (!acted && (!strcmp(R.id, "room_diving_bell") || !strcmp(R.id, "abyss_01"))) {
                            float bx = !strcmp(R.id, "room_diving_bell") ? 28.5f : 22.0f;
                            float by = 6.0f;
                            if (fabsf(P.x - bx) < 2.2f && fabsf(P.y - by) < 3.5f) {
                                g_shakeT = 0.65f; ss_audio_sfx("roar");
                                if (!strcmp(R.id, "room_diving_bell")) {
                                    ach_unlock(11);
                                    enter_room("abyss_01", 22.0f, 6.0f, false);
                                } else {
                                    enter_room("room_diving_bell", 28.5f, 6.0f, false);
                                }
                                acted = true;
                            }
                        }
                        if (!acted && !strcmp(R.id, "sprintmaster_cave") && !g_raceActive && fabsf(P.x - 49.6f) < 3.2f) {
                            g_raceActive = true; g_raceT = 20.0f;
                            ss_audio_sfx("act_card1");
                            snprintf(g_shopMsg, sizeof g_shopMsg, "%s", (g_lang == LANG_ZH) ? "竞速开始！20秒内冲向右端终点！" : "GO! Reach the finish flag in 20s!");
                            g_shopMsgT = 2.2f; acted = true;
                        }
                        /* Direct interaction with the 3 authentic PC Wish Boards (bonetown / belltown / song_enclave) */
                        if (!acted) {
                            for (int wb = 0; wb < NUM_WISH_BOARDS; wb++) {
                                if (!strcmp(WISH_BOARDS[wb].room, R.id) &&
                                    fabsf(P.x - WISH_BOARDS[wb].x) < 2.8f && fabsf(P.y - WISH_BOARDS[wb].y) < 3.0f) {
                                    g_wishWallBoard = wb;
                                    g_wishWallSel = wishwall_first_idx(wb);
                                    g_wishWallOpen = true;
                                    ss_audio_sfx("sfx_wish_brd");
                                    acted = true;
                                    break;
                                }
                            }
                        }
                        /* Hornet's Bellhome (belltown_room_spare) interactive Bed, Materium Desk, & Gramophone */
                        if (!acted && !strcmp(R.id, "belltown_room_spare")) {
                            if (fabsf(P.x - 18.5f) < 2.2f) {
                                P.hp = P.maxHp; P.silk = P.silkMax;
                                save_bench_store("belltown_room_spare", 18.5f, 6.0f);
                                ss_audio_sfx("bind");
                                burst_parts(18.5f, 7.0f, 18, 4.5f, 0.55f, 2.8f, -2.0f, 255, 245, 205);
                                snprintf(g_shopMsg, sizeof g_shopMsg, "%s", (g_lang == LANG_ZH) ? "在大黄蜂钟居安歇 · 生命与灵丝已回满" : "Rested in Hornet's Bellhome · Saved");
                                g_shopMsgT = 2.6f;
                                acted = true;
                            } else if (fabsf(P.x - 24.6f) < 2.0f) {
                                g_bellhomeDeskOpen = true;
                                ss_audio_sfx("hit");
                                acted = true;
                            } else if ((g_bellhomeMask & (1u << 2)) && fabsf(P.x - 28.2f) < 2.0f) {
                                static const char *const G_PATH[6] = {
                                    "romfs:/audio/bgm_bell.ogg", "romfs:/audio/bgm_town.ogg", "romfs:/audio/bgm_moss.ogg",
                                    "romfs:/audio/bgm_bone.ogg", "romfs:/audio/bgm_song.ogg", "romfs:/audio/bgm_bay.ogg"
                                };
                                static const char *const G_NAME[6] = {
                                    "钟心镇 (Bellhart)", "骸底镇 (Bone Bottom)", "苔藓洞窟 (Moss Grotto)",
                                    "髓骨洞窟 (The Marrow)", "至伟圣堡 (The Citadel)", "纺络海湾 (Pharloom Bay)"
                                };
                                g_gramoTrack = (g_gramoTrack + 1) % 6;
                                ss_audio_bgm(G_PATH[g_gramoTrack], true, 0.60f);
                                ss_audio_sfx("needolin");
                                burst_parts(28.2f, 7.6f, 12, 3.5f, 0.65f, 2.4f, -3.5f, 255, 225, 145);
                                snprintf(g_shopMsg, sizeof g_shopMsg, (g_lang == LANG_ZH) ? "留声机播放：%s" : "Gramophone: %s", G_NAME[g_gramoTrack]);
                                g_shopMsgT = 2.6f;
                                acted = true;
                            }
                        }
                        if (!acted && !g_arenaLocked) {
                            for (int i = 0; i < R.ngates; i++) {
                                Gate *g = &R.gates[i];
                                if (!g->target[0] || strncmp(g->name, "door", 4) != 0) continue;
                                if (P.x >= g->x0 - 1.2f && P.x <= g->x1 + 1.2f && P.y >= g->y0 - 1.0f && P.y <= g->y1 + 1.5f) {
                                    char tgt[48], ent[40];
                                    if (resolve_gate_full(R.id, g->name, g->target, g->entry, tgt, sizeof tgt, ent, sizeof ent) && strcmp(tgt, R.id) != 0) {
                                        enter_room_gate(tgt, ent);
                                        acted = true;
                                        break;
                                    }
                                }
                            }
                        }
                        if (!acted) {
                            for (int i = 0; i < R.nprops; i++) {
                                if (R.props[i].kind == 5 && fabsf(P.x - R.props[i].x) < 2.6f && fabsf(P.y - R.props[i].y) < 2.8f) {
                                    snprintf(g_shopMsg, sizeof g_shopMsg, "%s · 古老铭文记录着纺络圣堡的朝圣之路", g_areaTitle[0] ? g_areaTitle : "古老石碑");
                                    g_shopMsgT = 3.0f;
                                    acted = true;
                                    break;
                                }
                            }
                        }
                        if (!acted) {
                            for (int i = 0; i < NUM_NPCS; i++) {
                                if (npc_is_visible(i) &&
                                    fabsf(P.x - g_npcState[i].x) < 3.0f && fabsf(P.y - NPCS[i].y) < 3.2f) {
                                    const char *nm = (g_lang == LANG_ZH) ? NPCS[i].nameZh :
                                                     (g_lang == LANG_ES ? NPCS[i].nameEs : NPCS[i].nameEn);
                                    g_activeNpcIdx = i;
                                    g_dlgHasShop = NPCS[i].isShop;
                                    if (NPCS[i].spriteId == 12) {
                                        g_storyFlags |= STORY_MET_SHAKRA;
                                        if (!strcmp(R.id, "bone_04")) g_shakraStayInBone04 = true;
                                    }
                                    /* Authentic special NPC story/service gifts! */
                                    if (!strcmp(NPCS[i].room, "belltown_room_doctor")) {
                                        P.hp = P.maxHp; P.silk = P.silkMax;
                                        snprintf(g_shopMsg, sizeof g_shopMsg, "%s", (g_lang == LANG_ZH) ? "雅纳碧医生为你清除了寄生诅咒 · 生命已恢复" : "Dr. Yarnaby cured your curse · Full Health");
                                        g_shopMsgT = 2.6f;
                                    } else if (!strcmp(NPCS[i].room, "bone_east_umbrella") && !P.hasBrolly) {
                                        P.hasBrolly = true;
                                        trigger_quest_banner(2, (g_lang == LANG_ZH) ? "漂泊者披风" : "Drifter's Cloak", (g_lang == LANG_ZH) ? "裁缝师为你缝制了滑翔披风！" : "Seamstress tailored your gliding cloak!");
                                    } else if (!strcmp(NPCS[i].room, "peak_mask_maker") && !(g_npcGiftMask & 1u)) {
                                        g_npcGiftMask |= 1u; unlock_pickup_kind("mask_shard");
                                    } else if (!strcmp(NPCS[i].room, "room_pinstress") && !P.hasChargeSlash) {
                                        P.hasChargeSlash = true;
                                        trigger_quest_banner(2, (g_lang == LANG_ZH) ? "蓄力针击" : "Needle Strike", (g_lang == LANG_ZH) ? "针艺大师传授了蓄力斩 (长按Y)" : "Pinstress taught Needle Strike (Hold Y)");
                                    } else if (!strcmp(NPCS[i].room, "room_caravan_interior") || !strcmp(NPCS[i].room, "greymoor_08")) {
                                        P.toolAmmo = 10;
                                        if (g_fleasRescued >= 3 && !(g_npcGiftMask & 2u)) {
                                            g_npcGiftMask |= 2u; P.rosaries += 120; ach_unlock(10);
                                            trigger_quest_banner(2, (g_lang == LANG_ZH) ? "跳蚤旅团谢礼" : "Caravan Reward", "+120 Rosaries · Flea Brew Refilled");
                                        } else if (g_fleasRescued >= 6 && !(g_npcGiftMask & 4u)) {
                                            g_npcGiftMask |= 4u; upgrade_silk_spool(1);
                                            trigger_quest_banner(2, (g_lang == LANG_ZH) ? "蚤托邦祝福" : "Fleatopia Blessing", (g_lang == LANG_ZH) ? "灵丝上限 +1 · 秘酿已加满" : "Max Silk +1 · Brew Full");
                                        }
                                    } else if (!strcmp(NPCS[i].room, "halfway_01") && g_totalKills >= 20 && !(g_npcGiftMask & 8u)) {
                                        g_npcGiftMask |= 8u; P.rosaries += 150; ach_unlock(5);
                                        trigger_quest_banner(2, (g_lang == LANG_ZH) ? "努努的图鉴嘉奖" : "Nuu's Journal Reward", "+150 Rosaries");
                                    } else if (!strcmp(NPCS[i].room, "bone_east_14b")) {
                                        ach_unlock(13);
                                    }
                                    snprintf(g_shopTitle, sizeof g_shopTitle, "%s", nm);
                                    dialogue_open(nm, NPCS[i].sheet, NPCS[i].key);
#ifdef __HOST__
                                    HMET.dialoguesOpened++;
#endif
                                    break;
                                }
                            }
                        }
                    }
                    // Direct [X] shortcut to open Merchant Shop when standing next to a shopkeeper
                    if (!D.open && !g_shopOpen && (down & KEY_X)) {
                        for (int i = 0; i < NUM_NPCS; i++) {
                            if (NPCS[i].isShop && npc_is_visible(i) &&
                                fabsf(P.x - g_npcState[i].x) < 3.0f && fabsf(P.y - NPCS[i].y) < 3.2f) {
                                const char *nm = (g_lang == LANG_ZH) ? NPCS[i].nameZh :
                                                 (g_lang == LANG_ES ? NPCS[i].nameEs : NPCS[i].nameEn);
                                g_activeNpcIdx = i;
                                if (NPCS[i].spriteId == 12) {
                                    g_storyFlags |= STORY_MET_SHAKRA;
                                    if (!strcmp(R.id, "bone_04")) g_shakraStayInBone04 = true;
                                }
                                snprintf(g_shopTitle, sizeof g_shopTitle, "%s", nm);
                                g_shopOpen = true; g_shopSel = shop_first_visible();
                                break;
                            }
                        }
                    }
                    if (!D.open && !g_shopOpen) {
                        u32 kJump  = g_binds[ACT_JUMP];
                        u32 kAtk   = g_binds[ACT_ATTACK];
                        u32 kBind  = g_binds[ACT_BIND];
                        u32 kDash  = g_binds[ACT_DASH];
                        u32 kSkill = g_binds[ACT_SKILL];
                        u32 kAbil  = g_binds[ACT_ABILITY];
                        u32 kTool  = g_binds[ACT_TOOL];
                        if ((down & KEY_ZR) && !(held & KEY_ZL) && !P.dying && P.bindT <= 0 && g_hornetVoiceCd <= 0.0f) {
                            /* Iconic Hornet Taunt ("GARAMA!") on ZR button */
                            ss_audio_sfx("h_taunt");
                            g_hornetVoiceCd = 0.85f;
                            vfx_spawn("rping_", 3, P.x, P.y + 1.1f, 0.42f, 0.80f, 1.35f, false, true);
                            burst_parts(P.x, P.y + 1.1f, 10, 5.5f, 0.35f, 2.4f, -1.0f, 255, 245, 235);
                        }
                        if ((down & kBind) && P.hasBind && !P.dying && P.bindT <= 0 && P.bindCd <= 0 && P.silk >= PD_INIT_BIND_SILK_COST && P.hp < P.maxHp) {
                            P.bindT = 0.95f; P.vx = 0; P.vy = 0;
                            play_anim("BindCharge Ground", true);
                            vfx_spawn("focus_ring", 1, P.x, P.y + 1.0f, 0.58f, 0.45f, 1.35f, false, true);
                            vfx_spawn("bell_sh_", 4, P.x, P.y + 1.0f, 0.58f, 0.75f, 1.35f, false, true);
                            ss_audio_sfx("bind");
                        }
                        float move = 0;
                        if ((held & KEY_DLEFT) || cp.dx < -30) move = -1;
                        else if ((held & KEY_DRIGHT) || cp.dx > 30) move = 1;
                        bool jumpHeld = (held & kJump) != 0;
                        bool upHeldNow = ((held & KEY_DUP) != 0) || (cp.dy > 55);
                        bool downHeldNow = ((held & KEY_DDOWN) != 0) || (cp.dy < -55);
                        if (P.sitting && (fabsf(move) > 0.1f || (down & (kJump | kDash | kAtk | kSkill)))) {
                            P.sitting = false;
                        }
                        if (P.sitting) { move = 0.0f; jumpHeld = false; }
                        if (down & kJump) { g_bufJump = true; if (g_tutStep == 2) g_tutStep = 3; }
                        if ((down & kDash) && g_weakT <= 0.0f) g_bufDash = true;
                        if ((down & kAtk) && g_weakT <= 0.0f) { g_bufSlash = true; if (g_tutStep == 3) g_tutStep = 4; }
                        if (down & kBind) { if (g_tutStep == 0 && P.silk >= PD_INIT_BIND_SILK_COST && P.hp < P.maxHp) g_tutStep = 1; }
                        if ((down & kTool) && g_weakT <= 0.0f) use_active_red_tool();
                        if ((down & kSkill) && g_weakT <= 0.0f) {
                            if (upHeldNow) use_active_red_tool();
                            else g_bufSkill = true;
                        }
                        if ((down & kAbil) && g_weakT <= 0.0f) g_bufAbility = true;
#ifdef __HOST__
                        if (g_hostAutoChase) {
                            /* Virtual player controller for host combat regression: chases nearest alive enemy/boss */
                            int ti = -1; float bestD = 1e9f;
                            for (int ei = 0; ei < g_nEnemies; ei++) {
                                if (g_enemies[ei].life != ES_ALIVE) continue;
                                if (g_hostTargetName[0] && strncmp(g_enemies[ei].name, g_hostTargetName, strlen(g_hostTargetName)) != 0) continue;
                                float d = fabsf(g_enemies[ei].x - P.x) + fabsf(g_enemies[ei].y - (P.y + 0.9f));
                                if (g_hostTargetBoss && g_enemies[ei].kind == EK_BOSS) d *= 0.05f;
                                if (d < bestD) { bestD = d; ti = ei; }
                            }
                            if (ti >= 0) {
                                float ex = g_enemies[ti].x - P.x;
                                float ey = g_enemies[ti].y - (P.y + 0.9f);
                                if (fabsf(ex) > 1.2f) move = (ex > 0) ? 1.0f : -1.0f;
                                else if (ex != 0) P.facing = (ex > 0) ? 1 : -1;
                                if (fabsf(ex) > 5.0f && P.dashCd <= 0 && P.hasDash) g_bufDash = true;
                                if (ey > 1.0f && P.onGround) { g_bufJump = true; jumpHeld = true; }
                                else if (ey > 1.0f && P.jumping) { jumpHeld = true; }
                                else if (ey > 2.0f && !P.onGround && P.vy < 2.0f && P.airJumps > 0) { g_bufJump = true; jumpHeld = true; }
                                if (ey > 1.4f && fabsf(ex) < 2.8f) upHeldNow = true;
                                if (fabsf(ex) < 3.8f && fabsf(ey) < 4.8f && P.slashT <= 0) g_bufSlash = true;
                                else if (P.hasSilkSkill[0] && P.silk >= 4 && fabsf(ey) < 2.5f && fabsf(ex) < 10.0f) {
                                    P.facing = (ex >= 0) ? 1 : -1;
                                    g_bufSkill = true;
                                }
                            }
                        }
#endif
                        g_physAcc += dt;
                        while (g_physAcc >= FIXED_DT) {
                            player_step_50hz(move, jumpHeld, g_bufJump, g_bufDash, g_bufSlash, (held & kAtk) != 0,
                                             g_bufSkill, g_bufAbility, upHeldNow, downHeldNow);
                            g_bufJump = g_bufDash = g_bufSlash = g_bufSkill = g_bufAbility = false;
                            g_physAcc -= FIXED_DT;
                        }
                        update_projectiles(dt);
                        update_enemies(dt);
                        update_drops(dt);
                        update_parts(dt);
                        update_vfx(dt);
                        player_update_anim(dt, (held & KEY_DUP) != 0, (held & KEY_DDOWN) != 0);
                        if (g_weakT > 0.0f && P.onGround && fabsf(P.vx) < 0.4f) {
                            play_anim("Idle Hurt", false);
                        }
                    }
                    } /* end g_faintT <= 0 */
                }
            }
            } /* end !g_pauseOpen */
        }

        g_slider = osGet3DSliderState();
        bool want3D = g_slider > 0.01f;
        if (want3D != is3D) {
            C3D_FrameSync();
            if (topL) C3D_RenderTargetDelete(topL);
            if (topR) C3D_RenderTargetDelete(topR);
            if (want3D) {
                gfxSetWide(false);
                gfxSet3D(true);
            } else {
                gfxSet3D(false);
                gfxSetWide(false);
            }
            topL = C2D_CreateScreenTarget(GFX_TOP, GFX_LEFT);
            topR = want3D ? C2D_CreateScreenTarget(GFX_TOP, GFX_RIGHT) : NULL;
            is3D = want3D;
        }

        C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
        g_drawFrame++;
        g_tilesDecodedThisFrame = 0;
        if (g_txtDraw) C2D_TextBufClear(g_txtDraw);
        u32 clr = C2D_Color32(0, 0, 0, 255);

        for (int eye = 0; eye < ((is3D && topR && g_mode == GM_PLAY) ? 2 : 1); eye++) {
            g_stereo = (is3D && topR && g_mode == GM_PLAY) ? ((eye == 0 ? -1.0f : 1.0f) * g_slider * 11.5f) : 0.0f;
            C3D_RenderTarget *tgt = (eye == 0) ? topL : topR;
            C2D_TargetClear(tgt, clr);
            C2D_SceneBegin(tgt);
            if (g_mode == GM_TITLE) draw_title_screen();
            else if (g_mode == GM_SAVES) draw_saves_screen();
            else if (g_mode == GM_CHAPTERS) draw_chapters_screen();
            else if (g_mode == GM_PROLOGUE) draw_prologue_screen();
            else if (g_mode == GM_VIDEO) ss_video_draw_top();
            else if (g_mode == GM_ACTCARD) draw_actcard_screen();
            else draw_top();
        }

        g_stereo = 0.0f;
        C2D_TargetClear(bot, C2D_Color32(0, 0, 0, 255));
        C2D_SceneBegin(bot);
        if (g_mode == GM_PLAY) {
            draw_bottom();
        } else if (g_mode == GM_PROLOGUE || g_mode == GM_VIDEO || g_mode == GM_ACTCARD) {
            const char *sk = (g_lang == LANG_ZH) ? "[A / B] 跳过" : (g_lang == LANG_ES ? "[A / B] Saltar" : "[A / B] Skip");
            zh_draw_centered(sk, BOT_W / 2.0f, BOT_H - 28.0f, 0.44f, C2D_Color32(150, 145, 155, 190));
        }
        C3D_FrameEnd(0);
    }

done:
#ifdef __HOST__
    if (getenv("SS_DUMP_METRICS")) {
        int eqTools = 0;
        for (int i = 0; i < NUM_TOOLS; i++) if (TOOLS[i].equipped) eqTools++;
        int aliveE = 0, stuckSolid = 0, crwTot = 0, crwMov = 0, flyTot = 0, flyMov = 0, bosTot = 0, bosMov = 0;
        for (int i = 0; i < g_nEnemies; i++) {
            Enemy *e = &g_enemies[i];
            if (e->life == ES_ALIVE) {
                aliveE++;
                if (room_solid(&R, (int)floorf(e->x), (int)floorf(e->y))) stuckSolid++;
            }
            float disp = fabsf(e->x - e->homeX) + fabsf(e->y - e->homeY);
            if (e->kind == EK_CRAWLER) { crwTot++; if (disp > 0.25f || e->life != ES_ALIVE) crwMov++; }
            else if (e->kind == EK_FLY) { flyTot++; if (disp > 0.25f || e->life != ES_ALIVE) flyMov++; }
            else if (e->kind == EK_BOSS) { bosTot++; if (disp > 0.10f || e->state != 4 || e->life != ES_ALIVE) bosMov++; }
        }
        unsigned int abMask =
            (P.hasDash ? 1u<<0 : 0) | (P.hasBrolly ? 1u<<1 : 0) | (P.hasWalljump ? 1u<<2 : 0) | (P.hasDoubleJump ? 1u<<3 : 0) |
            (P.hasChargeSlash ? 1u<<4 : 0) | (P.hasSuperJump ? 1u<<5 : 0) | (P.hasHarpoonDash ? 1u<<6 : 0) |
            (P.hasNeedolin ? 1u<<7 : 0) | (P.hasQuill ? 1u<<8 : 0) | (P.hasBind ? 1u<<9 : 0) | (P.hasSprint ? 1u<<10 : 0);
        for (int k = 0; k < 6; k++) if (P.hasSilkSkill[k]) abMask |= (1u << (11 + k));
        int visNpcs = 0, nearNpcVis = 0;
        for (int i = 0; i < NUM_NPCS; i++) {
            if (npc_is_visible(i)) {
                visNpcs++;
                if (fabsf(P.x - g_npcState[i].x) < 8.0f && fabsf(P.y - NPCS[i].y) < 5.0f) nearNpcVis++;
            }
        }
        printf("{\"room\":\"%s\",\"roomW\":%d,\"roomH\":%d,\"x\":%.3f,\"y\":%.3f,\"minX\":%.3f,\"maxX\":%.3f,\"minY\":%.3f,\"maxY\":%.3f,"
               "\"maxVx\":%.3f,\"maxVy\":%.3f,\"minVy\":%.3f,\"maxWaterVx\":%.3f,\"hp\":%d,\"maxHp\":%d,\"silk\":%d,\"silkMax\":%d,"
               "\"nailDamage\":%d,\"rosaries\":%d,\"shards\":%d,\"crest\":%d,\"crestId\":\"%s\",\"equippedTools\":%d,"
               "\"abilityMask\":%u,\"hasDash\":%d,\"hasBrolly\":%d,\"hasWalljump\":%d,\"hasDoubleJump\":%d,"
               "\"jumps\":%d,\"dashes\":%d,\"slashes\":%d,\"hitsLanded\":%d,\"totalDmgDealt\":%d,\"enemiesTotal\":%d,\"enemiesAlive\":%d,"
               "\"enemiesStuckSolid\":%d,\"crawlersTotal\":%d,\"crawlersMoved\":%d,\"flyersTotal\":%d,\"flyersMoved\":%d,\"bossesTotal\":%d,\"bossesMoved\":%d,"
               "\"enemiesKilled\":%d,\"deaths\":%d,\"binds\":%d,\"benchesRested\":%d,\"benchRoom\":\"%s\","
               "\"waterTouches\":%d,\"gateTransitions\":%d,\"lastTrans\":\"%s\","
               "\"silkSkillsCast\":%d,\"silkSkillDamage\":%d,\"chargeSlashes\":%d,\"superJumps\":%d,\"harpoonDashes\":%d,"
               "\"needolinPlays\":%d,\"roomsMapped\":%d,\"pickupsCollected\":%d,"
               "\"bossRoars\":%d,\"bossPhaseMax\":%d,\"bossStuns\":%d,\"bossDefeated\":%d,"
               "\"platLandings\":%d,\"ladderClimbs\":%d,\"spoolsBroken\":%d,\"shopPurchases\":%d,\"dialoguesOpened\":%d,"
               "\"visibleNpcs\":%d,\"nearNpcVisible\":%d,\"dlgOpen\":%d,"
               "\"nplats\":%d,\"nladders\":%d,\"nspools\":%d,\"frames\":%ld}\n",
               R.id, R.w, R.h, P.x, P.y, HMET.minX, HMET.maxX, HMET.minY, HMET.maxY,
               HMET.maxVx, HMET.maxVy, HMET.minVy, HMET.maxWaterVx, P.hp, P.maxHp, P.silk, P.silkMax,
               P.nailDamage, P.rosaries, P.shards, g_crest, CRESTS[g_crest].id, eqTools,
               abMask, P.hasDash, P.hasBrolly, P.hasWalljump, P.hasDoubleJump,
               HMET.jumps, HMET.dashes, HMET.slashes, HMET.hitsLanded, HMET.totalDmgDealt, g_nEnemies, aliveE,
               stuckSolid, crwTot, crwMov, flyTot, flyMov, bosTot, bosMov,
               HMET.enemiesKilled, HMET.deaths, HMET.binds, HMET.benchesRested, g_benchRoom,
               HMET.waterTouches, HMET.gateTransitions, HMET.lastTrans,
               HMET.silkSkillsCast, HMET.silkSkillDamage, HMET.chargeSlashes, HMET.superJumps, HMET.harpoonDashes,
               HMET.needolinPlays, HMET.roomsMapped, HMET.pickupsCollected,
               HMET.bossRoars, HMET.bossPhaseMax, HMET.bossStuns, HMET.bossDefeated,
               HMET.platLandings, HMET.ladderClimbs, HMET.spoolsBroken, HMET.shopPurchases, HMET.dialoguesOpened,
               visNpcs, nearNpcVis, D.open ? 1 : 0,
               R.nplats, R.nladders, R.nspools, host_frame());
    }
#endif
    ss_video_stop();
    room_free(&R);
    ss_audio_exit();
    C2D_Fini();
    C3D_Fini();
    gfxExit();
    romfsExit();
    return 0;
}
