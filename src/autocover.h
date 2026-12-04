#ifndef AUTOCOVER_H
#define AUTOCOVER_H

#include "library.h"

/* Covers made on the PSP for games that aren't in the cover pack, from the game's own
 * icon and background. Saved as data/covers/auto/<id>.cvr, so each is made once. */
int autocover_find(Game *g);     /* 1 if one was made before (sets g->cover) */
int autocover_make(Game *g);     /* makes it now; 1 on success (sets g->cover) */

#endif
