#include "ss_lang.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#ifdef __3DS__
#include <3ds.h>
#endif

SsLang g_lang = LANG_EN;

static const char *LANG_DIRS[LANG_COUNT]  = { "zh", "en", "es" };
static const char *LANG_NAMES[LANG_COUNT] = { "简体中文", "English", "Español" };

typedef struct {
    char sheet[40];
    SsLang lang;
    char *buf;
    int count;
    char **keys;
    char **vals;
} SheetCache;

#define CACHE_SLOTS 6
static SheetCache g_cache[CACHE_SLOTS];
static int g_cacheNext = 0;

static void cache_free(SheetCache *c) {
    free(c->buf); free(c->keys); free(c->vals);
    memset(c, 0, sizeof *c);
}

static SheetCache *load_sheet(const char *sheet) {
    for (int i = 0; i < CACHE_SLOTS; i++) {
        if (g_cache[i].buf && g_cache[i].lang == g_lang && !strcmp(g_cache[i].sheet, sheet))
            return &g_cache[i];
    }
    char path[128];
    snprintf(path, sizeof path, "romfs:/text/%s/%s.txt", LANG_DIRS[g_lang], sheet);
    FILE *f = fopen(path, "rb");
    if (!f) {
        // Fallback to EN if missing in selected language
        snprintf(path, sizeof path, "romfs:/text/en/%s.txt", sheet);
        f = fopen(path, "rb");
        if (!f) return NULL;
    }
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz <= 0 || sz > 512 * 1024) { fclose(f); return NULL; }
    char *buf = malloc((size_t)sz + 1);
    if (!buf) { fclose(f); return NULL; }
    fread(buf, 1, (size_t)sz, f);
    buf[sz] = 0;
    fclose(f);

    // Count lines
    int lines = 1;
    for (char *p = buf; *p; p++) if (*p == '\n') lines++;
    char **keys = calloc((size_t)lines, sizeof(char *));
    char **vals = calloc((size_t)lines, sizeof(char *));
    int cnt = 0;
    char *p = buf;
    while (*p) {
        char *nl = strchr(p, '\n');
        if (nl) *nl = 0;
        char *tab = strchr(p, '\t');
        if (tab) {
            *tab = 0;
            char *v = tab + 1;
            // Unescape literal \n into real newline
            char *r = v, *w = v;
            while (*r) {
                if (r[0] == '\\' && r[1] == 'n') { *w++ = '\n'; r += 2; }
                else *w++ = *r++;
            }
            *w = 0;
            keys[cnt] = p;
            vals[cnt] = v;
            cnt++;
        }
        if (!nl) break;
        p = nl + 1;
    }

    SheetCache *slot = &g_cache[g_cacheNext];
    g_cacheNext = (g_cacheNext + 1) % CACHE_SLOTS;
    cache_free(slot);
    strncpy(slot->sheet, sheet, sizeof(slot->sheet) - 1);
    slot->lang = g_lang;
    slot->buf = buf;
    slot->count = cnt;
    slot->keys = keys;
    slot->vals = vals;
    return slot;
}

void ss_lang_init(void) {
#ifdef __3DS__
    if (R_SUCCEEDED(cfguInit())) {
        u8 sysLang = CFG_LANGUAGE_EN;
        if (R_SUCCEEDED(CFGU_GetSystemLanguage(&sysLang))) {
            if (sysLang == CFG_LANGUAGE_ZH || sysLang == CFG_LANGUAGE_TW) g_lang = LANG_ZH;
            else if (sysLang == CFG_LANGUAGE_ES) g_lang = LANG_ES;
            else g_lang = LANG_EN;
        }
        cfguExit();
    }
#endif
    FILE *f = fopen("sdmc:/3ds/ss3ds/settings.txt", "rb");
    if (f) {
        char line[64];
        while (fgets(line, sizeof line, f)) {
            int lv = 0;
            if (sscanf(line, "lang %d", &lv) == 1 && lv >= 0 && lv < LANG_COUNT)
                g_lang = (SsLang)lv;
        }
        fclose(f);
    }
}

void ss_lang_set(SsLang l) {
    if (l < 0 || l >= LANG_COUNT) return;
    g_lang = l;
    mkdir("sdmc:/3ds", 0777);
    mkdir("sdmc:/3ds/ss3ds", 0777);
    FILE *f = fopen("sdmc:/3ds/ss3ds/settings.txt", "wb");
    if (f) { fprintf(f, "lang %d\n", (int)g_lang); fclose(f); }
}

const char *ss_lang_name(SsLang l) {
    return (l >= 0 && l < LANG_COUNT) ? LANG_NAMES[l] : "English";
}

const char *ss_tr(const char *sheet, const char *key) {
    SheetCache *c = load_sheet(sheet);
    if (!c) return key;
    for (int i = 0; i < c->count; i++) {
        if (!strcmp(c->keys[i], key)) return c->vals[i];
    }
    return key;
}

int ss_sheet_prefix(const char *sheet, const char *prefix, const char **outVals, int maxOut) {
    SheetCache *c = load_sheet(sheet);
    if (!c) return 0;
    size_t pl = strlen(prefix);
    int n = 0;
    for (int i = 0; i < c->count && n < maxOut; i++) {
        if (!strncmp(c->keys[i], prefix, pl) && c->vals[i][0]) {
            outVals[n++] = c->vals[i];
        }
    }
    return n;
}
