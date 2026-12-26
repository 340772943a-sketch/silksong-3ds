#ifndef SS_LANG_H
#define SS_LANG_H
#include <stdbool.h>

typedef enum { LANG_ZH = 0, LANG_EN = 1, LANG_ES = 2, LANG_COUNT = 3 } SsLang;

extern SsLang g_lang;

void ss_lang_init(void);
void ss_lang_set(SsLang l);
const char *ss_lang_name(SsLang l);
// Look up a key in a decrypted sheet (e.g. "General", "Bonebottom", "UI", "Bay")
const char *ss_tr(const char *sheet, const char *key);
// Collect up to maxOut entries matching prefix from a sheet (for NPC multi-page dialogue!)
int ss_sheet_prefix(const char *sheet, const char *prefix, const char **outVals, int maxOut);

#endif
