#ifndef SS_VIDEO_H
#define SS_VIDEO_H
#include <3ds.h>
#include <stdbool.h>

bool ss_video_start(const char *name);
bool ss_video_update(float dt, u32 down); // returns true when finished or skipped
void ss_video_draw_top(void);
void ss_video_stop(void);
bool ss_video_active(void);

#endif
