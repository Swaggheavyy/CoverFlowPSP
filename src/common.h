/* Cover Flow PSP - shared definitions */
#ifndef COMMON_H
#define COMMON_H

#include <pspkernel.h>
#include <pspdisplay.h>
#include <pspgu.h>
#include <pspgum.h>
#include <pspctrl.h>
#include <psppower.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <math.h>

#define APP_NAME     "Cover Flow PSP"
#define APP_VERSION  "1.0"

#define SCR_W 480
#define SCR_H 272
#define BUF_W 512

#ifndef M_PI
#define M_PI 3.14159265358979323846f
#endif

/* u8 / u16 / u32 come from psptypes.h */

/* PSP colours are 0xAABBGGRR */
#define RGBA(r, g, b, a) ((u32)(((a) & 255) << 24 | ((b) & 255) << 16 | ((g) & 255) << 8 | ((r) & 255)))
#define WITH_ALPHA(c, a) (((c) & 0x00FFFFFF) | ((u32)((a) < 0 ? 0 : (a) > 255 ? 255 : (a)) << 24))

static inline float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }
static inline float lerpf(float a, float b, float t) { return a + (b - a) * t; }
static inline float approach(float cur, float target, float rate, float dt)
{
    return cur + (target - cur) * (1.0f - expf(-rate * dt));
}
u32 color_scale(u32 c, float k);          /* rgb * k, alpha kept */
u32 color_mix(u32 a, u32 b, float t);

/* platforms and tabs */
enum { PLAT_PSP, PLAT_PS1, PLAT_GBA, PLAT_GB, PLAT_GBC, PLAT_NES, PLAT_COUNT };
enum { TAB_PSP, TAB_PS1, TAB_GB, TAB_NES, TAB_COUNT };

extern const char *plat_names[PLAT_COUNT];   /* "PSP", "PS1", "GBA", ... */
extern const char *plat_ids[PLAT_COUNT];     /* "psp", "ps1", "gba", ... (index file / covers) */
extern const char *tab_names[TAB_COUNT];

/* where the app lives, e.g. "ms0:/PSP/GAME/CoverFlowPSP" (no trailing slash) */
extern char g_app_dir[256];

/* log.c */
void log_open(void);
void log_printf(const char *fmt, ...);

#endif
