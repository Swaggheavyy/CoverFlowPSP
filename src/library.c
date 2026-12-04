/* Cover Flow PSP - finding games on the memory stick and matching them to the cover pack */
#include "library.h"
#include "gameinfo.h"
#include "autocover.h"
#include <ctype.h>

Game   *g_games;
int     g_game_count;
static int g_game_cap;
TabList g_tabs[TAB_COUNT];
Emu     g_emus[MAX_EMUS];
int     g_emu_count;

static void (*g_progress)(const char *, int);

/* ------------------------------------------------------------- index file */

typedef struct {
    u32  hash;
    u8   plat;           /* PLAT_*, or 255 = hidden duplicate */
    char serial[12];
    char cover[24];
    char year[6];
    char title[96];
    char dev[40];
    char pub[40];
    u8   homebrew;
    u8   xmb;            /* "x": cover made from its XMB pictures */
    u8   psn;            /* "n": a PSN game (in an "hb" line) */
} IdxEnt;

#define IDX_HASH 4096
#define IDX_HOMEBREW 254     /* "hb" lines: your homebrew games, shown in the PSP tab */
static IdxEnt *g_idx;
static int g_idx_count;
static short g_idx_by_key[IDX_HASH];
static short g_idx_by_serial[IDX_HASH];

static u32 fnv(const char *s)
{
    u32 h = 2166136261u;
    while (*s)
        h = (h ^ (u8)*s++) * 16777619u;
    return h ? h : 1;
}

void lib_key_of(const char *name, char *out, int max)
{
    int n = 0;
    for (; *name && n < max - 1; name++) {
        char c = *name;
        if (c >= 'A' && c <= 'Z')
            c += 32;
        if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'))
            out[n++] = c;
    }
    out[n] = 0;
}

static int plat_from_id(const char *s)
{
    int i;
    for (i = 0; i < PLAT_COUNT; i++)
        if (!strcmp(s, plat_ids[i]))
            return i;
    if (!strcmp(s, "dup"))
        return 255;
    if (!strcmp(s, "hb"))
        return IDX_HOMEBREW;
    return -1;
}

static void idx_put(short *table, u32 h, int i)
{
    int k = h & (IDX_HASH - 1), n;
    for (n = 0; n < IDX_HASH; n++, k = (k + 1) & (IDX_HASH - 1))
        if (table[k] < 0) {
            table[k] = i;
            return;
        }
}

static IdxEnt *idx_find_key(const char *key, int want_plat)
{
    u32 h = fnv(key);
    int k = h & (IDX_HASH - 1), n;
    for (n = 0; n < IDX_HASH; n++, k = (k + 1) & (IDX_HASH - 1)) {
        int i = g_idx_by_key[k];
        if (i < 0)
            return NULL;
        if (g_idx[i].hash == h && (want_plat < 0 || g_idx[i].plat == want_plat || g_idx[i].plat == 255))
            return &g_idx[i];
    }
    return NULL;
}

static IdxEnt *idx_find_serial(const char *serial, int plat)
{
    char clean[16];
    u32 h;
    int k, n, j = 0;
    for (; *serial && j < 15; serial++)
        if (*serial != '-' && *serial != '_')
            clean[j++] = toupper((u8)*serial);
    clean[j] = 0;
    if (!j)
        return NULL;
    h = fnv(clean);
    k = h & (IDX_HASH - 1);
    for (n = 0; n < IDX_HASH; n++, k = (k + 1) & (IDX_HASH - 1)) {
        int i = g_idx_by_serial[k];
        if (i < 0)
            return NULL;
        if (!strcmp(g_idx[i].serial, clean) && g_idx[i].plat == plat)
            return &g_idx[i];
    }
    return NULL;
}

static char *field(char **p)
{
    char *s = *p, *t = s;
    while (*t && *t != '\t' && *t != '\n' && *t != '\r')
        t++;
    if (*t == '\t') {
        *t = 0;
        *p = t + 1;
    } else {
        *t = 0;
        *p = t;
    }
    return s;
}

int lib_load_index(void)
{
    char path[300];
    SceUID fd;
    SceIoStat st;
    char *buf, *p;
    int size, i;
    memset(g_idx_by_key, 0xFF, sizeof(g_idx_by_key));
    memset(g_idx_by_serial, 0xFF, sizeof(g_idx_by_serial));
    snprintf(path, sizeof(path), "%s/data/games.idx", g_app_dir);
    if (sceIoGetstat(path, &st) < 0)
        return -1;
    size = (int)st.st_size;
    buf = malloc(size + 1);
    fd = sceIoOpen(path, PSP_O_RDONLY, 0);
    if (fd < 0) {
        free(buf);
        return -1;
    }
    sceIoRead(fd, buf, size);
    sceIoClose(fd);
    buf[size] = 0;
    /* count lines for the allocation */
    for (i = 0, p = buf; *p; p++)
        if (*p == '\n')
            i++;
    g_idx = calloc(i + 1, sizeof(IdxEnt));
    g_idx_count = 0;
    p = buf;
    while (*p) {
        char *line = p, *q;
        char *f[9];
        int k;
        while (*p && *p != '\n')
            p++;
        if (*p)
            *p++ = 0;
        if (line[0] == '#' || !strncmp(line, "CFIDX", 5) || !line[0])
            continue;
        q = line;
        for (k = 0; k < 9; k++)
            f[k] = field(&q);
        {
            int plat = plat_from_id(f[0]);
            IdxEnt *e;
            if (plat < 0)
                continue;
            e = &g_idx[g_idx_count];
            e->plat = plat;
            e->hash = fnv(f[1]);
            strncpy(e->serial, f[2], sizeof(e->serial) - 1);
            if (strcmp(f[3], "-"))
                strncpy(e->cover, f[3], sizeof(e->cover) - 1);
            strncpy(e->year, f[4], sizeof(e->year) - 1);
            strncpy(e->title, f[5], sizeof(e->title) - 1);
            strncpy(e->dev, f[6], sizeof(e->dev) - 1);
            strncpy(e->pub, f[7], sizeof(e->pub) - 1);
            e->psn = strchr(f[8], 'n') != NULL;
            e->xmb = strchr(f[8], 'x') != NULL;
            e->homebrew = (plat == IDX_HOMEBREW && !e->psn) || strchr(f[8], 'h') != NULL;
            idx_put(g_idx_by_key, e->hash, g_idx_count);
            if (e->serial[0])
                idx_put(g_idx_by_serial, fnv(e->serial), g_idx_count);
            g_idx_count++;
        }
    }
    free(buf);
    log_printf("index: %d entries", g_idx_count);
    return g_idx_count;
}

/* ------------------------------------------------------------- helpers */

static const char *ext_of(const char *name)
{
    const char *d = strrchr(name, '.');
    return d ? d + 1 : "";
}

static void stem_of(const char *name, char *out, int max)
{
    const char *d = strrchr(name, '.');
    int n = d ? (int)(d - name) : (int)strlen(name);
    if (n > max - 1)
        n = max - 1;
    memcpy(out, name, n);
    out[n] = 0;
}

/* "0380 - Some Game (Europe) (En,Fr) [b]" -> "Some Game" */
static void clean_title(const char *in, char *out, int max)
{
    char tmp[256];
    int n = 0, depth = 0;
    const char *s = in;
    while (*s && n < (int)sizeof(tmp) - 1) {
        if (*s == '(' || *s == '[')
            depth++;
        else if ((*s == ')' || *s == ']') && depth > 0)
            depth--;
        else if (!depth)
            tmp[n++] = *s == '_' ? ' ' : *s;
        s++;
    }
    tmp[n] = 0;
    s = tmp;
    if (isdigit((u8)s[0]) && isdigit((u8)s[1]) && isdigit((u8)s[2]) && isdigit((u8)s[3]) && !strncmp(s + 4, " - ", 3))
        s += 7;                                   /* "0380 - " release numbers */
    while (*s == ' ')
        s++;
    strncpy(out, s, max - 1);
    out[max - 1] = 0;
    n = strlen(out);
    while (n > 0 && (out[n - 1] == ' ' || out[n - 1] == '-'))
        out[--n] = 0;
    if (!out[0])
        strncpy(out, in, max - 1);
}

static Game *new_game(int plat, int kind, const char *path, u32 size_kb)
{
    Game *g;
    if (g_game_count == g_game_cap) {
        g_game_cap = g_game_cap ? g_game_cap * 2 : 256;
        g_games = realloc(g_games, g_game_cap * sizeof(Game));
    }
    g = &g_games[g_game_count++];
    memset(g, 0, sizeof(*g));
    g->plat = plat;
    g->kind = kind;
    g->emu = -1;
    g->slot = -1;
    g->homebrew = kind == KIND_HOMEBREW;
    g->size_kb = size_kb;
    strncpy(g->path, path, sizeof(g->path) - 1);
    return g;
}

static void apply_index(Game *g, const IdxEnt *e)
{
    strncpy(g->title, e->title, sizeof(g->title) - 1);
    strncpy(g->cover, e->cover, sizeof(g->cover) - 1);
    strncpy(g->serial, e->serial, sizeof(g->serial) - 1);
    strncpy(g->year, e->year, sizeof(g->year) - 1);
    strncpy(g->dev, e->dev, sizeof(g->dev) - 1);
    strncpy(g->pub, e->pub, sizeof(g->pub) - 1);
    g->listed = 1;
    g->homebrew |= e->homebrew;
    g->xmbart = e->xmb;
    if (e->psn && g->kind == KIND_HOMEBREW) {
        g->kind = KIND_PSN;
        g->homebrew = 0;
    }
}

static int is_dir(SceIoDirent *d) { return FIO_S_ISDIR(d->d_stat.st_mode); }

static int exists(const char *path)
{
    SceIoStat st;
    return sceIoGetstat(path, &st) >= 0;
}

static u32 kb(SceOff size) { return (u32)(size >> 10); }

/* ------------------------------------------------------------- ISO folder */

static void add_iso(const char *path, const char *name, SceOff size)
{
    char stem[200], key[200];
    IdxEnt *e;
    GameInfo gi;
    u32 magic = 0;
    Game *g;
    stem_of(name, stem, sizeof(stem));
    lib_key_of(stem, key, sizeof(key));
    e = idx_find_key(key, -1);
    if (e && e->plat == 255)
        return;                                   /* duplicate of a PS1 folder game */
    if (e && (e->plat == PLAT_PSP || e->plat == PLAT_PS1)) {
        g = new_game(e->plat, e->plat == PLAT_PS1 ? KIND_PS1 : KIND_ISO, path, kb(size));
        apply_index(g, e);
        return;
    }
    /* not in the cover pack: read what we can from the file itself */
    file_magic(path, &magic);
    if (magic == 0x50425000) {                    /* "\0PBP": a PS1 EBOOT renamed to .iso */
        pbp_info(path, &gi);
        g = new_game(PLAT_PS1, KIND_PS1, path, kb(size));
    } else {
        iso_info(path, &gi);
        g = new_game(PLAT_PSP, KIND_ISO, path, kb(size));
    }
    e = gi.disc_id[0] ? idx_find_serial(gi.disc_id, g->plat) : NULL;
    if (e) {
        apply_index(g, e);
    } else {
        if (gi.title[0] && !strchr(stem, ' '))
            strncpy(g->title, gi.title, sizeof(g->title) - 1);
        else
            clean_title(stem, g->title, sizeof(g->title));
        strncpy(g->serial, gi.disc_id, sizeof(g->serial) - 1);
    }
}

static void scan_iso_dir(const char *dir, int depth)
{
    SceUID d = sceIoDopen(dir);
    SceIoDirent ent;
    char path[256];
    if (d < 0)
        return;
    memset(&ent, 0, sizeof(ent));
    while (sceIoDread(d, &ent) > 0) {
        const char *x;
        if (ent.d_name[0] == '.')
            continue;
        snprintf(path, sizeof(path), "%s/%s", dir, ent.d_name);
        if (is_dir(&ent)) {
            if (depth > 0 && strcasecmp(ent.d_name, "VIDEO"))
                scan_iso_dir(path, depth - 1);
            continue;
        }
        x = ext_of(ent.d_name);
        if (!strcasecmp(x, "iso") || !strcasecmp(x, "cso") || !strcasecmp(x, "zso") ||
            !strcasecmp(x, "jso") || !strcasecmp(x, "dax")) {
            add_iso(path, ent.d_name, ent.d_stat.st_size);
            if (g_progress && (g_game_count & 7) == 0)
                g_progress("PSP games", g_game_count);
        }
        memset(&ent, 0, sizeof(ent));
    }
    sceIoDclose(d);
}

/* ------------------------------------------------------------- emulators */

static int add_emu(const char *eboot, int kind, int mask, const char *name)
{
    int i;
    for (i = 0; i < g_emu_count; i++)
        if (!strcmp(g_emus[i].eboot, eboot))
            return i;
    if (g_emu_count >= MAX_EMUS)
        return -1;
    strncpy(g_emus[g_emu_count].eboot, eboot, sizeof(g_emus[0].eboot) - 1);
    g_emus[g_emu_count].kind = kind;
    g_emus[g_emu_count].plat_mask = mask;
    strncpy(g_emus[g_emu_count].name, name, sizeof(g_emus[0].name) - 1);
    log_printf("emulator: %s (%s)", name, eboot);
    return g_emu_count++;
}

static const struct {
    const char *needle;
    int mask;
    const char *name;
} RA_CORES[] = {
    {"mgba", 1 << PLAT_GBA | 1 << PLAT_GB | 1 << PLAT_GBC, "RetroArch mGBA"},
    {"gpsp", 1 << PLAT_GBA, "RetroArch gpSP"},
    {"vba", 1 << PLAT_GBA, "RetroArch VBA"},
    {"gambatte", 1 << PLAT_GB | 1 << PLAT_GBC, "RetroArch Gambatte"},
    {"gearboy", 1 << PLAT_GB | 1 << PLAT_GBC, "RetroArch Gearboy"},
    {"tgbdual", 1 << PLAT_GB | 1 << PLAT_GBC, "RetroArch TGB Dual"},
    {"sameboy", 1 << PLAT_GB | 1 << PLAT_GBC, "RetroArch SameBoy"},
    {"fceumm", 1 << PLAT_NES, "RetroArch FCEUmm"},
    {"nestopia", 1 << PLAT_NES, "RetroArch Nestopia"},
    {"quicknes", 1 << PLAT_NES, "RetroArch QuickNES"},
};

static void scan_ra_cores(const char *dir)
{
    SceUID d = sceIoDopen(dir);
    SceIoDirent ent;
    char path[256], low[256];
    unsigned i, k;
    if (d < 0)
        return;
    memset(&ent, 0, sizeof(ent));
    while (sceIoDread(d, &ent) > 0) {
        if (!is_dir(&ent) && !strcasecmp(ext_of(ent.d_name), "pbp")) {
            for (k = 0; ent.d_name[k] && k < sizeof(low) - 1; k++)
                low[k] = tolower((u8)ent.d_name[k]);
            low[k] = 0;
            for (i = 0; i < sizeof(RA_CORES) / sizeof(RA_CORES[0]); i++)
                if (strstr(low, RA_CORES[i].needle)) {
                    snprintf(path, sizeof(path), "%s/%s", dir, ent.d_name);
                    add_emu(path, EMU_RA_CORE, RA_CORES[i].mask, RA_CORES[i].name);
                    break;
                }
        }
        memset(&ent, 0, sizeof(ent));
    }
    sceIoDclose(d);
}

/* a homebrew folder in PSP/GAME: is it an emulator we know? (1 = yes, remembered) */
static int detect_emu(const char *folder, const char *eboot, const char *name)
{
    char p[256];
    snprintf(p, sizeof(p), "%s/gba_bios.bin", folder);
    if (exists(p))
        return add_emu(eboot, EMU_GPSP, 1 << PLAT_GBA, "gpSP"), 1;
    snprintf(p, sizeof(p), "%s/game_config.txt", folder);
    if (exists(p))
        return add_emu(eboot, EMU_GPSP, 1 << PLAT_GBA, "gpSP"), 1;
    snprintf(p, sizeof(p), "%s/famicom.dat", folder);
    if (exists(p))
        return add_emu(eboot, EMU_NESTERJ, 1 << PLAT_NES, "NesterJ"), 1;
    snprintf(p, sizeof(p), "%s/retroarch.cfg", folder);
    {
        char cores[256];
        snprintf(cores, sizeof(cores), "%s/cores", folder);
        if (exists(p) || exists(cores)) {
            scan_ra_cores(folder);
            scan_ra_cores(cores);
            return 1;
        }
    }
    (void)name;
    return 0;
}

/* ------------------------------------------------------------- found games */

/* homebrew and PSN games found with "Find New Games" (data/found.txt: one folder key a line) */
#define MAX_FOUND 512
static u32 g_found[MAX_FOUND];
static int g_found_n, g_found_dirty;
static int g_flags;

static void found_load(void)
{
    char path[300], *buf, *p;
    SceUID fd;
    int n;
    g_found_n = 0;
    snprintf(path, sizeof(path), "%s/data/found.txt", g_app_dir);
    fd = sceIoOpen(path, PSP_O_RDONLY, 0);
    if (fd < 0)
        return;
    buf = malloc(32 * 1024);
    n = sceIoRead(fd, buf, 32 * 1024 - 1);
    sceIoClose(fd);
    buf[n > 0 ? n : 0] = 0;
    for (p = strtok(buf, "\r\n"); p && g_found_n < MAX_FOUND; p = strtok(NULL, "\r\n"))
        if (*p)
            g_found[g_found_n++] = fnv(p);
    free(buf);
}

static int found_has(const char *key)
{
    u32 h = fnv(key);
    int i;
    for (i = 0; i < g_found_n; i++)
        if (g_found[i] == h)
            return 1;
    return 0;
}

static char *g_found_keys;      /* written out after a Find New Games scan */
static int g_found_keys_len;

static void found_add(const char *key)
{
    int n = strlen(key);
    if (g_found_n < MAX_FOUND && !found_has(key))
        g_found[g_found_n++] = fnv(key);
    g_found_keys = realloc(g_found_keys, g_found_keys_len + n + 2);
    memcpy(g_found_keys + g_found_keys_len, key, n);
    g_found_keys[g_found_keys_len + n] = '\n';
    g_found_keys_len += n + 1;
    g_found_dirty = 1;
}

static void found_save(void)
{
    char path[300];
    SceUID fd;
    if (!g_found_dirty)
        return;
    snprintf(path, sizeof(path), "%s/data/found.txt", g_app_dir);
    fd = sceIoOpen(path, PSP_O_WRONLY | PSP_O_CREAT | PSP_O_TRUNC, 0777);
    if (fd >= 0) {
        if (g_found_keys_len)
            sceIoWrite(fd, g_found_keys, g_found_keys_len);
        sceIoClose(fd);
    }
    free(g_found_keys);
    g_found_keys = NULL;
    g_found_keys_len = 0;
    g_found_dirty = 0;
}

/* folders that are part of the system, not games */
static int not_a_game(const char *name, const GameInfo *gi)
{
    return !strcasecmp(name, "UPDATE") || name[0] == '%' || !strncmp(name, "__SCE__", 7) ||
           strstr(gi->title, "Update ver") != NULL;
}

/* ------------------------------------------------------------- PSP/GAME */

static void scan_game_dir(const char *dir, int depth)
{
    SceUID d = sceIoDopen(dir);
    SceIoDirent ent;
    char folder[256], eboot[256], key[200];
    if (d < 0)
        return;
    memset(&ent, 0, sizeof(ent));
    while (sceIoDread(d, &ent) > 0) {
        SceIoStat st;
        IdxEnt *e;
        if (ent.d_name[0] == '.' || !is_dir(&ent)) {
            memset(&ent, 0, sizeof(ent));
            continue;
        }
        snprintf(folder, sizeof(folder), "%s/%s", dir, ent.d_name);
        snprintf(eboot, sizeof(eboot), "%s/EBOOT.PBP", folder);
        if (sceIoGetstat(eboot, &st) < 0) {
            if (depth > 0 && !strncasecmp(ent.d_name, "CAT_", 4))
                scan_game_dir(folder, depth - 1);
            memset(&ent, 0, sizeof(ent));
            continue;
        }
        if (!strcasecmp(folder, g_app_dir)) {
            memset(&ent, 0, sizeof(ent));
            continue;
        }
        lib_key_of(ent.d_name, key, sizeof(key));
        e = idx_find_key(key, PLAT_PS1);
        if (e && e->plat == PLAT_PS1) {
            apply_index(new_game(PLAT_PS1, KIND_PS1, eboot, kb(st.st_size)), e);
        } else if ((e = idx_find_key(key, IDX_HOMEBREW)) && e->plat == IDX_HOMEBREW) {
            /* one of your homebrew games (from the cover pack): it joins the PSP tab */
            apply_index(new_game(PLAT_PSP, KIND_HOMEBREW, eboot, kb(st.st_size)), e);
        } else {
            GameInfo gi;
            pbp_info(eboot, &gi);
            if (strcmp(gi.category, "ME")) {
                /* a homebrew game in a renamed folder: found by its own title */
                char tkey[200];
                lib_key_of(gi.title, tkey, sizeof(tkey));
                if (tkey[0] && (e = idx_find_key(tkey, IDX_HOMEBREW)) && e->plat == IDX_HOMEBREW) {
                    apply_index(new_game(PLAT_PSP, KIND_HOMEBREW, eboot, kb(st.st_size)), e);
                    memset(&ent, 0, sizeof(ent));
                    continue;
                }
            }
            if (!strcmp(gi.category, "ME")) {        /* PlayStation game */
                Game *g = new_game(PLAT_PS1, KIND_PS1, eboot, kb(st.st_size));
                IdxEnt *se = gi.disc_id[0] ? idx_find_serial(gi.disc_id, PLAT_PS1) : NULL;
                if (se)
                    apply_index(g, se);
                else {
                    strncpy(g->title, gi.title[0] ? gi.title : ent.d_name, sizeof(g->title) - 1);
                    strncpy(g->serial, gi.disc_id, sizeof(g->serial) - 1);
                }
            } else if (!detect_emu(folder, eboot, ent.d_name) && !not_a_game(ent.d_name, &gi) &&
                       ((g_flags & LIB_FIND_ALL) || ((g_flags & LIB_SHOW_FOUND) && found_has(key)))) {
                /* anything else the XMB shows: a PSN download ("EG") or homebrew */
                int psn = !strcmp(gi.category, "EG");
                Game *g = new_game(PLAT_PSP, psn ? KIND_PSN : KIND_HOMEBREW, eboot, kb(st.st_size));
                IdxEnt *se = psn && gi.disc_id[0] ? idx_find_serial(gi.disc_id, PLAT_PSP) : NULL;
                if (se) {
                    apply_index(g, se);
                } else {
                    strncpy(g->title, gi.title[0] ? gi.title : ent.d_name, sizeof(g->title) - 1);
                    if (psn)
                        strncpy(g->serial, gi.disc_id, sizeof(g->serial) - 1);
                }
                g->listed = 0;
                if (g_flags & LIB_FIND_ALL)
                    found_add(key);
            }
        }
        if (g_progress && (g_game_count & 7) == 0)
            g_progress("PS1 games", g_game_count);
        memset(&ent, 0, sizeof(ent));
    }
    sceIoDclose(d);
}

/* ------------------------------------------------------------- ROMs */

static int rom_plat(const char *name)
{
    const char *x = ext_of(name);
    if (!strcasecmp(x, "gba") || !strcasecmp(x, "agb"))
        return PLAT_GBA;
    if (!strcasecmp(x, "gbc") || !strcasecmp(x, "cgb"))
        return PLAT_GBC;
    if (!strcasecmp(x, "gb") || !strcasecmp(x, "dmg"))
        return PLAT_GB;
    if (!strcasecmp(x, "nes") || !strcasecmp(x, "fds"))
        return PLAT_NES;
    return -1;
}

static void scan_roms(const char *dir, int depth, int emu)
{
    SceUID d = sceIoDopen(dir);
    SceIoDirent ent;
    char path[256], stem[200], key[200];
    if (d < 0)
        return;
    memset(&ent, 0, sizeof(ent));
    while (sceIoDread(d, &ent) > 0) {
        int plat;
        if (ent.d_name[0] == '.') {
            memset(&ent, 0, sizeof(ent));
            continue;
        }
        snprintf(path, sizeof(path), "%s/%s", dir, ent.d_name);
        if (is_dir(&ent)) {
            if (depth > 0)
                scan_roms(path, depth - 1, emu);
        } else if ((plat = rom_plat(ent.d_name)) >= 0) {
            IdxEnt *e;
            Game *g = new_game(plat, KIND_ROM, path, kb(ent.d_stat.st_size));
            g->emu = emu;
            stem_of(ent.d_name, stem, sizeof(stem));
            lib_key_of(stem, key, sizeof(key));
            e = idx_find_key(key, -1);
            if (e && e->plat != 255) {
                apply_index(g, e);
                g->plat = e->plat;
            } else {
                clean_title(stem, g->title, sizeof(g->title));
            }
            if (g_progress && (g_game_count & 7) == 0)
                g_progress("Game Boy and NES games", g_game_count);
        }
        memset(&ent, 0, sizeof(ent));
    }
    sceIoDclose(d);
}

/* every folder of PSP/GAME may hold ROMs (gpSP keeps them in GBA/ROM, NesterJ in roms) */
static void scan_game_roms(const char *dir)
{
    SceUID d = sceIoDopen(dir);
    SceIoDirent ent;
    char folder[256], eboot[256];
    if (d < 0)
        return;
    memset(&ent, 0, sizeof(ent));
    while (sceIoDread(d, &ent) > 0) {
        if (ent.d_name[0] != '.' && is_dir(&ent)) {
            int emu = -1, i;
            snprintf(folder, sizeof(folder), "%s/%s", dir, ent.d_name);
            snprintf(eboot, sizeof(eboot), "%s/EBOOT.PBP", folder);
            int before = g_game_count;
            for (i = 0; i < g_emu_count; i++)
                if (!strcmp(g_emus[i].eboot, eboot))
                    emu = i;
            scan_roms(folder, 3, emu);
            /* ROMs inside a homebrew we don't recognise: that homebrew is probably their emulator */
            if (emu < 0 && g_game_count > before && exists(eboot)) {
                emu = add_emu(eboot, EMU_OTHER, 0, ent.d_name);
                for (i = before; i < g_game_count; i++)
                    g_games[i].emu = emu;
            }
        }
        memset(&ent, 0, sizeof(ent));
    }
    sceIoDclose(d);
}

/* ------------------------------------------------------------- scan / sort */

int tab_of_plat(int plat)
{
    switch (plat) {
    case PLAT_PSP: return TAB_PSP;
    case PLAT_PS1: return TAB_PS1;
    case PLAT_NES: return TAB_NES;
    default:       return TAB_GB;
    }
}

void lib_scan(void (*progress)(const char *, int), int flags)
{
    static const char *devs[] = {"ms0:", "ef0:"};
    static const char *rom_dirs[] = {"ROMS", "ROM", "GBA", "GB", "GBC", "NES"};
    char p[64];
    unsigned i, k;
    int gi;
    g_progress = progress;
    g_game_count = 0;
    g_emu_count = 0;
    g_flags = flags;
    found_load();
    if (flags & LIB_FIND_ALL) {          /* the list is made again from what is there now */
        g_found_dirty = 1;
        g_found_n = 0;
    }
    for (i = 0; i < 2; i++) {
        SceUID d;
        snprintf(p, sizeof(p), "%s/", devs[i]);
        d = sceIoDopen(p);
        if (d < 0)
            continue;
        sceIoDclose(d);
        snprintf(p, sizeof(p), "%s/ISO", devs[i]);
        scan_iso_dir(p, 1);
        snprintf(p, sizeof(p), "%s/PSP/GAME", devs[i]);
        scan_game_dir(p, 1);
        scan_game_roms(p);
        for (k = 0; k < sizeof(rom_dirs) / sizeof(rom_dirs[0]); k++) {
            snprintf(p, sizeof(p), "%s/%s", devs[i], rom_dirs[k]);
            scan_roms(p, 2, -1);
        }
    }
    if (flags & LIB_FIND_ALL)
        found_save();
    /* a homebrew with ROMs inside is their emulator, not a game */
    for (gi = k = 0; gi < g_game_count; gi++) {
        int e, emu = 0;
        for (e = 0; e < g_emu_count && g_games[gi].kind == KIND_HOMEBREW; e++)
            if (!strcmp(g_emus[e].eboot, g_games[gi].path))
                emu = 1;
        if (!emu)
            g_games[k++] = g_games[gi];
    }
    g_game_count = k;
    lib_looks_apply();
    /* covers made on the PSP before, for games that aren't in the cover pack */
    for (gi = 0; gi < g_game_count; gi++)
        if (!g_games[gi].cover[0])
            autocover_find(&g_games[gi]);
    log_printf("scan: %d games, %d emulators", g_game_count, g_emu_count);
}

static int g_sort_the;

static const char *sort_title(const Game *g)
{
    const char *t = g->title;
    if (g_sort_the && !strncasecmp(t, "The ", 4))
        t += 4;
    return t;
}

static int cmp_games(const void *a, const void *b)
{
    const Game *ga = &g_games[*(const int *)a], *gb = &g_games[*(const int *)b];
    const char *ta = sort_title(ga), *tb = sort_title(gb);
    int la = isalpha((u8)ta[0]), lb = isalpha((u8)tb[0]);
    int r;
    if (la != lb)
        return la - lb;                           /* numbers and symbols first */
    r = strcasecmp(ta, tb);
    return r ? r : strcmp(ga->path, gb->path);
}

void lib_sort(int ignore_the)
{
    int t, i;
    g_sort_the = ignore_the;
    for (t = 0; t < TAB_COUNT; t++) {
        free(g_tabs[t].items);
        g_tabs[t].items = malloc((g_game_count + 1) * sizeof(int));
        g_tabs[t].count = 0;
    }
    for (i = 0; i < g_game_count; i++) {
        Game *g = &g_games[i];
        const char *st;
        TabList *tl = &g_tabs[tab_of_plat(g->plat)];
        tl->items[tl->count++] = i;
        st = sort_title(g);
        g->letter = isalpha((u8)st[0]) ? toupper((u8)st[0]) : '#';
    }
    for (t = 0; t < TAB_COUNT; t++)
        qsort(g_tabs[t].items, g_tabs[t].count, sizeof(int), cmp_games);
}

int lib_find_path(int tab, const char *path)
{
    int i;
    for (i = 0; i < g_tabs[tab].count; i++)
        if (!strcmp(g_games[g_tabs[tab].items[i]].path, path))
            return i;
    return -1;
}

int lib_count_with_covers(void)
{
    int i, n = 0;
    for (i = 0; i < g_game_count; i++)
        n += g_games[i].cover[0] != 0;
    return n;
}

/* ------------------------------------------------------------- per-game looks */

/* data/looks.txt: "U" or "C", a tab, the game's path; one game a line */
static u32 path_key(const char *s)
{
    u32 h = 2166136261u;
    for (; *s; s++) {
        char c = *s;
        if (c >= 'A' && c <= 'Z')
            c += 32;
        h = (h ^ (u8)c) * 16777619u;
    }
    return h;
}

void lib_looks_apply(void)
{
    char path[300], *buf, *p;
    SceUID fd;
    int n, i;
    snprintf(path, sizeof(path), "%s/data/looks.txt", g_app_dir);
    fd = sceIoOpen(path, PSP_O_RDONLY, 0);
    if (fd < 0)
        return;
    buf = malloc(64 * 1024);
    n = sceIoRead(fd, buf, 64 * 1024 - 1);
    sceIoClose(fd);
    buf[n > 0 ? n : 0] = 0;
    for (p = strtok(buf, "\r\n"); p; p = strtok(NULL, "\r\n")) {
        int look = p[0] == 'U' ? LOOK_UMD : p[0] == 'C' ? LOOK_CASE : LOOK_DEFAULT;
        u32 h;
        if (!look || p[1] != '\t')
            continue;
        h = path_key(p + 2);
        for (i = 0; i < g_game_count; i++)
            if (g_games[i].plat == PLAT_PSP && path_key(g_games[i].path) == h)
                g_games[i].look = look;
    }
    free(buf);
}

void lib_set_look(Game *g, int look)
{
    char path[300];
    SceUID fd;
    int i;
    g->look = look;
    snprintf(path, sizeof(path), "%s/data/looks.txt", g_app_dir);
    fd = sceIoOpen(path, PSP_O_WRONLY | PSP_O_CREAT | PSP_O_TRUNC, 0777);
    if (fd < 0)
        return;
    for (i = 0; i < g_game_count; i++) {
        const Game *x = &g_games[i];
        if (x->look) {
            sceIoWrite(fd, x->look == LOOK_UMD ? "U\t" : "C\t", 2);
            sceIoWrite(fd, x->path, strlen(x->path));
            sceIoWrite(fd, "\n", 1);
        }
    }
    sceIoClose(fd);
}
