#ifndef INPUT_H
#define INPUT_H

#include "common.h"

typedef struct {
    u32 held;       /* buttons down now */
    u32 pressed;    /* went down this frame, or auto-repeat fired (d-pad, L/R) */
    u32 released;
    int stick_x;    /* -1, 0, 1 from the analogue nub */
    float hold_time;   /* how long the current left/right direction has been held */
} Input;

void input_init(void);
void input_update(Input *in, float dt);
/* automated tests inject buttons here (pressed for one frame) */
void input_inject(u32 buttons);

#endif
