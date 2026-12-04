#ifndef GAMEINFO_H
#define GAMEINFO_H

#include "common.h"

typedef struct {
    char title[128];
    char disc_id[16];
    char category[4];
    int  has_eboot_old;    /* ISO: PSP_GAME/SYSDIR/EBOOT.OLD exists (patched game) */
} GameInfo;

/* PARAM.SFO inside an EBOOT.PBP */
int pbp_info(const char *path, GameInfo *out);
/* PSP_GAME/PARAM.SFO inside an ISO or CSO */
int iso_info(const char *path, GameInfo *out);
/* first 4 bytes of a file */
int file_magic(const char *path, u32 *magic);

/* the game's own pictures, malloc'd; free() them. 0 on success */
enum { PBP_ICON0 = 1, PBP_PIC0 = 3, PBP_PIC1 = 4 };
int pbp_section(const char *path, int idx, u8 **out, int *len);
int iso_game_file(const char *path, const char *name, u8 **out, int *len);   /* PSP_GAME/<name> */

#endif
