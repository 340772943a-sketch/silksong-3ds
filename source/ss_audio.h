#ifndef SS_AUDIO_H
#define SS_AUDIO_H
#include <stdbool.h>

void ss_audio_init(void);
void ss_audio_exit(void);
void ss_audio_bgm(const char *path, bool loop, float vol);
void ss_audio_stop_bgm(void);
void ss_audio_atmos(const char *path, float vol);
void ss_audio_stop_atmos(void);
void ss_audio_sfx(const char *name);
void ss_audio_update(void);

#endif
