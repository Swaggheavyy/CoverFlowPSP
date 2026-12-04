/* Cover Flow PSP - buttons with auto-repeat that speeds up while held */
#include "input.h"

#define REPEATABLE (PSP_CTRL_LEFT | PSP_CTRL_RIGHT | PSP_CTRL_UP | PSP_CTRL_DOWN | PSP_CTRL_LTRIGGER | PSP_CTRL_RTRIGGER)

static u32 g_prev;
static float g_timer;
static u32 g_injected;

void input_init(void)
{
    sceCtrlSetSamplingCycle(0);
    sceCtrlSetSamplingMode(PSP_CTRL_MODE_ANALOG);
}

void input_inject(u32 buttons) { g_injected |= buttons; }

void input_update(Input *in, float dt)
{
    SceCtrlData pad;
    u32 now, rep;
    sceCtrlPeekBufferPositive(&pad, 1);
    now = pad.Buttons | g_injected;
    in->stick_x = pad.Lx < 50 ? -1 : pad.Lx > 205 ? 1 : 0;
    if (in->stick_x < 0)
        now |= PSP_CTRL_LEFT;
    else if (in->stick_x > 0)
        now |= PSP_CTRL_RIGHT;
    in->held = now;
    in->pressed = now & ~g_prev;
    in->released = g_prev & ~now;
    rep = now & REPEATABLE;
    if (rep && (rep & g_prev) == rep && !(in->pressed & REPEATABLE)) {
        float interval;
        in->hold_time += dt;
        /* 0.3 s before repeating, then faster the longer it is held */
        interval = in->hold_time < 1.2f ? 0.11f : in->hold_time < 2.5f ? 0.06f : 0.035f;
        if ((rep & (PSP_CTRL_LTRIGGER | PSP_CTRL_RTRIGGER | PSP_CTRL_UP | PSP_CTRL_DOWN)))
            interval = 0.2f;
        g_timer -= dt;
        if (in->hold_time > 0.3f && g_timer <= 0) {
            in->pressed |= rep;
            g_timer = interval;
        }
    } else {
        in->hold_time = 0;
        g_timer = 0;
    }
    g_prev = now;
    g_injected = 0;
}
