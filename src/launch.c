/* Cover Flow PSP - handing a game to the custom firmware, the way ARK-4's own menu does */
#include "launch.h"
#include "gameinfo.h"
#include <psploadexec_kernel.h>
#include <ctype.h>

int sctrlKernelLoadExecVSHWithApitype(int apitype, const char *file, struct SceKernelLoadExecVSHParam *param);
int sctrlHENGetVersion(void);
void sctrlSESetUmdFile(const char *file);
void sctrlSESetBootConfFileIndex(int index);
void sctrlSESetDiscType(int type);

/* from ARK-4 arkMenu (entry.h) */
#define ISO_RUNLEVEL         0x123
#define ISO_RUNLEVEL_GO      0x125
#define POPS_RUNLEVEL        0x144
#define POPS_RUNLEVEL_GO     0x155
#define HOMEBREW_RUNLEVEL    0x141
#define HOMEBREW_RUNLEVEL_GO 0x152
#define ISO_DRIVER           3      /* Inferno on ARK-4 (NP9660 on PRO); both boot ISO/CSO */
#define PSP_UMD_TYPE_GAME    0x10

typedef struct {
    SceSize size;
    char s_name[16];
    char l_name[1024];
} MsPrivateDirent;

static int on_ef0(const char *p) { return !strncasecmp(p, "ef0:", 4); }

int launch_cfw_version(void)
{
    int v = sctrlHENGetVersion();
    /* an unlinked import returns SCE_KERNEL_ERROR_LIBRARY_NOT_YET_LINKED (0x8002013A) */
    return v > 0 && (v & 0x80000000) == 0 ? v : 0;
}

/* 8.3 name of a file, like ARK-4 does before booting an ISO */
static void short_path(const char *path, char *out, int max)
{
    char parent[256];
    const char *slash = strrchr(path, '/');
    MsPrivateDirent *pri;
    SceIoDirent *ent;
    SceUID d;
    strncpy(out, path, max - 1);
    out[max - 1] = 0;
    if (!slash || slash - path >= (int)sizeof(parent))
        return;
    memcpy(parent, path, slash - path);
    parent[slash - path] = 0;
    pri = calloc(1, sizeof(*pri));
    ent = calloc(1, sizeof(*ent));
    pri->size = sizeof(*pri);
    ent->d_private = (void *)pri;
    d = sceIoDopen(parent);
    if (d >= 0) {
        while (sceIoDread(d, ent) > 0) {
            if (!strcmp(ent->d_name, slash + 1)) {
                if (pri->s_name[0]) {
                    char sp[256];
                    SceIoStat st;
                    snprintf(sp, sizeof(sp), "%s/%s", parent, pri->s_name);
                    if (sceIoGetstat(sp, &st) >= 0)
                        strncpy(out, sp, max - 1);
                }
                break;
            }
            memset(pri->s_name, 0, sizeof(pri->s_name));
        }
        sceIoDclose(d);
    }
    free(pri);
    free(ent);
}

static int boot_iso(const char *path)
{
    static char sp[256];
    static char eboot[64];
    struct SceKernelLoadExecVSHParam param;
    GameInfo gi;
    iso_info(path, &gi);
    strcpy(eboot, gi.has_eboot_old ? "disc0:/PSP_GAME/SYSDIR/EBOOT.OLD" : "disc0:/PSP_GAME/SYSDIR/EBOOT.BIN");
    short_path(path, sp, sizeof(sp));
    log_printf("boot ISO %s (%s) eboot=%s", path, sp, eboot);
    memset(&param, 0, sizeof(param));
    param.size = sizeof(param);
    param.key = "umdemu";
    param.argp = eboot;
    param.args = strlen(eboot) + 1;
    sctrlSESetDiscType(PSP_UMD_TYPE_GAME);
    sctrlSESetBootConfFileIndex(ISO_DRIVER);
    sctrlSESetUmdFile(sp);
    return sctrlKernelLoadExecVSHWithApitype(on_ef0(path) ? ISO_RUNLEVEL_GO : ISO_RUNLEVEL, sp, &param);
}

static int boot_pops(const char *path)
{
    static char p[256];
    struct SceKernelLoadExecVSHParam param;
    strncpy(p, path, sizeof(p) - 1);
    log_printf("boot PS1 %s", p);
    memset(&param, 0, sizeof(param));
    param.size = sizeof(param);
    param.key = "pops";
    param.argp = p;
    param.args = strlen(p) + 1;
    return sctrlKernelLoadExecVSHWithApitype(on_ef0(p) ? POPS_RUNLEVEL_GO : POPS_RUNLEVEL, p, &param);
}

/* a PSN download (EBOOT.PBP, category EG), like ARK-4's Eboot::executePSN */
static int boot_psn(const char *path)
{
    static char p[256], pboot[256], argp[256];
    struct SceKernelLoadExecVSHParam param;
    SceIoStat st;
    int runlevel = on_ef0(path) ? ISO_RUNLEVEL_GO : ISO_RUNLEVEL;
    char *slash;
    strncpy(p, path, sizeof(p) - 1);
    strcpy(argp, "disc0:/PSP_GAME/SYSDIR/EBOOT.BIN");
    strcpy(pboot, p);
    slash = strrchr(pboot, '/');
    if (slash) {
        strcpy(slash + 1, "PBOOT.PBP");
        if (sceIoGetstat(pboot, &st) >= 0) {        /* an update is installed: start that */
            runlevel = on_ef0(path) ? 0x126 : 0x124;
            strcpy(argp, pboot);
        }
    }
    log_printf("boot PSN %s (%s)", p, argp);
    memset(&param, 0, sizeof(param));
    param.size = sizeof(param);
    param.key = "umdemu";
    param.argp = argp;
    param.args = strlen(argp) + 1;
    sctrlSESetBootConfFileIndex(0);                 /* PSN_DRIVER in ARK-4's menu */
    sctrlSESetUmdFile("");
    return sctrlKernelLoadExecVSHWithApitype(runlevel, p, &param);
}

/* homebrew, with the ROM as argv[1] (RetroArch cores load it straight away) */
static int boot_eboot(const char *eboot, const char *rom)
{
    static char args[600];
    struct SceKernelLoadExecVSHParam param;
    int n = strlen(eboot) + 1;
    memcpy(args, eboot, n);
    if (rom) {
        int m = strlen(rom) + 1;
        if (n + m < (int)sizeof(args)) {
            memcpy(args + n, rom, m);
            n += m;
        }
    }
    log_printf("boot homebrew %s rom=%s", eboot, rom ? rom : "-");
    memset(&param, 0, sizeof(param));
    param.size = sizeof(param);
    param.key = "game";
    param.argp = args;
    param.args = n;
    return sctrlKernelLoadExecVSHWithApitype(on_ef0(eboot) ? HOMEBREW_RUNLEVEL_GO : HOMEBREW_RUNLEVEL, eboot, &param);
}

/* fastest RetroArch cores on a PSP first */
static int core_rank(const Emu *e, int plat)
{
    static const char *gba[] = {"gpSP", "VBA", "mGBA"};
    static const char *gb[] = {"Gambatte", "TGB Dual", "Gearboy", "SameBoy", "mGBA"};
    static const char *nes[] = {"QuickNES", "FCEUmm", "Nestopia"};
    const char **list = plat == PLAT_GBA ? gba : plat == PLAT_NES ? nes : gb;
    int n = plat == PLAT_GBA ? 3 : plat == PLAT_NES ? 3 : 5, i;
    for (i = 0; i < n; i++)
        if (strstr(e->name, list[i]))
            return i;
    return n;
}

int launch_pick_emu(const Game *g, int prefer_retroarch)
{
    int i, best = -1, best_rank = 99;
    int mask = 1 << g->plat;
    int own = g->emu >= 0 && g->emu < g_emu_count &&
              (g_emus[g->emu].plat_mask & mask || g_emus[g->emu].kind == EMU_OTHER) ? g->emu : -1;
    for (i = 0; i < g_emu_count; i++)
        if (g_emus[i].kind == EMU_RA_CORE && (g_emus[i].plat_mask & mask)) {
            int r = core_rank(&g_emus[i], g->plat);
            if (r < best_rank) {
                best_rank = r;
                best = i;
            }
        }
    if (best >= 0 && (prefer_retroarch || own < 0))
        return best;
    if (own >= 0)
        return own;
    for (i = 0; i < g_emu_count; i++)
        if (g_emus[i].kind != EMU_RA_CORE && (g_emus[i].plat_mask & mask))
            return i;
    return best;
}

int launch_game(const Game *g, int prefer_retroarch, char *msg, int msglen)
{
    int r = -1;
    if (!launch_cfw_version()) {
        snprintf(msg, msglen, "Starting games needs custom firmware (ARK-4 or PRO). It isn't running.");
        return -1;
    }
    switch (g->kind) {
    case KIND_ISO:
        r = boot_iso(g->path);
        break;
    case KIND_PS1:
        r = boot_pops(g->path);
        break;
    case KIND_HOMEBREW:
        r = boot_eboot(g->path, NULL);
        break;
    case KIND_PSN:
        r = boot_psn(g->path);
        break;
    case KIND_ROM: {
        int e = launch_pick_emu(g, prefer_retroarch);
        if (e < 0) {
            snprintf(msg, msglen, g->plat == PLAT_NES ? "No NES emulator found. Install RetroArch (QuickNES core) or NesterJ."
                     : g->plat == PLAT_GBA ? "No GBA emulator found. Install RetroArch (gpSP core) or gpSP Kai."
                     : "No Game Boy emulator found. Install RetroArch with the Gambatte core.");
            return -1;
        }
        r = boot_eboot(g_emus[e].eboot, g->path);
        break;
    }
    }
    snprintf(msg, msglen, "The firmware refused to start it (error 0x%08X).", r);
    return r;
}
