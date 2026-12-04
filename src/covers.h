#ifndef COVERS_H
#define COVERS_H

#include "gfx.h"

typedef struct {
    Tex tex;
    int img_w, img_h;      /* the used part of the texture */
    u32 side;              /* colour for a cardboard box's sides (ABGR) */
    int disc;              /* a 128x128 UMD disc label at x 128 (homebrew) */
    volatile int game;     /* g_games index, -1 free */
    volatile int ready;
    float fade;            /* 0..1, main thread */
} CoverSlot;

void covers_init(void);
void covers_focus(int tab, int pos);       /* where the user is: load around here */
CoverSlot *covers_get(int game);           /* NULL until loaded */
CoverSlot *covers_default(int plat);
void covers_pause(int pause);              /* stop the loader (and wait) during a rescan */
void covers_reset(void);                   /* forget everything after a rescan */

#endif
