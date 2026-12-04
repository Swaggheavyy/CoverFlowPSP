#ifndef BG_H
#define BG_H

#include "common.h"

enum { BG_STAGE, BG_WAVES, BG_AQUA, BG_AURORA, BG_SPACE, BG_PLAIN, BG_BUILTIN };

int  bg_init(void);                /* finds your pictures in data/backgrounds; returns how many */
int  bg_count(void);               /* built-in ones + your pictures */
const char *bg_name(int i);
void bg_select(int i);
void bg_set_color(u32 c);          /* the UI colour: tints every built-in background */
void bg_draw(float dt, float time, int animated);

#endif
