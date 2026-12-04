#ifndef LAUNCH_H
#define LAUNCH_H

#include "library.h"

int  launch_cfw_version(void);        /* > 0 on ARK-4 / PRO, else 0 */
/* which emulator a ROM would open in (g_emus index), or -1 */
int  launch_pick_emu(const Game *g, int prefer_retroarch);
/* starts the game; only returns on failure, with a message for the user */
int  launch_game(const Game *g, int prefer_retroarch, char *msg, int msglen);

#endif
