#ifndef LIBRARY_H
#define LIBRARY_H

#include "common.h"

enum { KIND_ISO, KIND_PS1, KIND_ROM, KIND_HOMEBREW, KIND_PSN };

typedef struct {
    char title[96];
    char path[256];
    char cover[24];        /* "psp/1a2b3c4d.cvr", or "" for the plain default case */
    char serial[12];
    char year[6];
    char dev[40];
    char pub[40];
    u32  size_kb;
    u8   plat;
    u8   kind;
    char letter;           /* 'A'..'Z' or '#', for A-Z jumping */
    signed char emu;       /* index in g_emus (ROMs), -1 none */
    u8   listed;           /* 1: in the cover pack, 0: found on the PSP */
    u8   homebrew;         /* homebrew (EBOOT or ISO port): follows Settings > Homebrew Look */
    u8   look;             /* PSP games: LOOK_DEFAULT, LOOK_CASE or LOOK_UMD (chosen in the info card) */
    u8   xmbart;           /* its cover was made from its XMB pictures (no boxart): shown like homebrew */
    volatile short slot;   /* cover cache slot or -1 (owned by the loader thread) */
} Game;

typedef struct {
    int *items;            /* indexes into g_games */
    int count;
} TabList;

enum { EMU_OTHER, EMU_GPSP, EMU_NESTERJ, EMU_RA_CORE };

typedef struct {
    char eboot[256];
    u8 kind;
    u8 plat_mask;          /* bit per PLAT_ it can run */
    char name[32];
} Emu;

#define MAX_EMUS 24

extern Game   *g_games;
extern int     g_game_count;
extern TabList g_tabs[TAB_COUNT];
extern Emu     g_emus[MAX_EMUS];
extern int     g_emu_count;

int  lib_load_index(void);         /* entries, or -1: no data/games.idx (the PC Setup never ran) */
/* LIB_FIND_ALL: every game the XMB shows (homebrew, PSN), remembered in data/found.txt;
 * LIB_SHOW_FOUND: also the ones found before. Without either, only the index's homebrew. */
enum { LIB_FIND_ALL = 1, LIB_SHOW_FOUND = 2 };
void lib_scan(void (*progress)(const char *what, int found), int flags);
void lib_sort(int ignore_the);
int  tab_of_plat(int plat);
int  lib_find_path(int tab, const char *path);   /* position in the tab, or -1 */
void lib_key_of(const char *name, char *out, int max);
int  lib_count_with_covers(void);

enum { LOOK_DEFAULT, LOOK_CASE, LOOK_UMD };
/* your per-game choices, in data/looks.txt */
void lib_looks_apply(void);
void lib_set_look(Game *g, int look);

#endif
