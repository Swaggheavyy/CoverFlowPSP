#ifndef SETTINGS_H
#define SETTINGS_H

#include "common.h"

#define NUM_COLORS 8

typedef struct {
    int color;            /* UI colour index */
    int cases;            /* 3D cases or flat covers */
    int reflections;
    int animated;         /* moving background */
    int ignore_the;       /* sort "The Godfather" under G */
    int prefer_retroarch; /* GB/NES: RetroArch core before the stand-alone emulator */
    int show_info;        /* the year / size / position line */
    int background;       /* bg.h: built-in, then your pictures */
    int sfx_style;        /* audio.h: 0 off, 1 XMB, 2 Alien, ... */
    int sfx_volume;       /* 0..10 */
    int music;            /* 0 off, 1 shuffle all, 2 + track */
    int music_volume;     /* 0..10 */
    int homebrew_look;    /* homebrew and games without boxart: 0 game case, 1 UMD disc */
    int show_found;       /* show every homebrew / PSN game, not only the PC Setup's list */
    int tip_shown;        /* the "get boxart with the PC Setup" note was seen */
    int show_fps;         /* frame rate in the corner */
    int tab;              /* last tab */
    char last[TAB_COUNT][256];   /* last selected game on each tab (path) */
} Settings;

extern Settings g_set;
extern const char *color_names[NUM_COLORS];
extern const u32 color_values[NUM_COLORS];

void settings_load(void);
void settings_save(void);

#endif
