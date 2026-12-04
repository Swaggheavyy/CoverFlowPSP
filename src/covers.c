/* Cover Flow PSP - cover textures, loaded on a background thread nearest-first.
 * Only the covers around the selection are kept (NSLOTS fixed buffers), so a
 * tab of 500 games costs the same memory as a tab of 20. */
#include "covers.h"
#include "library.h"

#define NSLOTS      40
/* the largest cover (256 x 256: homebrew carry a disc label beside the case) and its
 * half- and quarter-size mipmaps */
#define SLOT_BYTES  (256 * 256 * 2 + 128 * 128 * 2 + 64 * 64 * 2)
#define LOAD_RANGE  16      /* load this far either side of the selection */
#define PROTECT     9       /* never evict a cover this close (it may be on screen) */

static CoverSlot g_slots[NSLOTS];
static CoverSlot g_defaults[PLAT_COUNT];
static volatile int g_focus_tab, g_focus_pos;
static volatile int g_paused, g_idle;
static int *g_tabpos;       /* game -> position in its tab */
static unsigned char *g_failed;

/* a half-size copy of an RGB565 picture (each pixel the average of four) */
static void half565(const u16 *src, int sw, int sh, u16 *dst)
{
    int x, y, dw = sw / 2, dh = sh / 2;
    for (y = 0; y < dh; y++) {
        const u16 *a = src + (y * 2) * sw, *b = a + sw;
        for (x = 0; x < dw; x++) {
            u16 p = a[x * 2], q = a[x * 2 + 1], r = b[x * 2], s = b[x * 2 + 1];
            int R = ((p & 31) + (q & 31) + (r & 31) + (s & 31) + 2) >> 2;
            int G = (((p >> 5) & 63) + ((q >> 5) & 63) + ((r >> 5) & 63) + ((s >> 5) & 63) + 2) >> 2;
            int B = ((p >> 11) + (q >> 11) + (r >> 11) + (s >> 11) + 2) >> 2;
            dst[y * dw + x] = R | (G << 5) | (B << 11);
        }
    }
}

static int load_cvr(const char *path, CoverSlot *s, int alloc)
{
    SceUID fd = sceIoOpen(path, PSP_O_RDONLY, 0);
    unsigned char h[20];
    int tw, th, bytes;
    if (fd < 0)
        return -1;
    if (sceIoRead(fd, h, 20) != 20 || memcmp(h, "CVR1", 4) != 0) {
        sceIoClose(fd);
        return -2;
    }
    tw = h[4] | h[5] << 8;
    th = h[6] | h[7] << 8;
    bytes = tw * th * 2;
    if (bytes + bytes / 4 + bytes / 16 > SLOT_BYTES || tw < 32 || th < 32) {
        sceIoClose(fd);
        return -3;
    }
    if (alloc)
        s->tex.data = gfx_alloc_tex(bytes + bytes / 4 + bytes / 16);
    if (sceIoRead(fd, s->tex.data, bytes) != bytes) {
        sceIoClose(fd);
        return -4;
    }
    sceIoClose(fd);
    /* mipmaps: side cases are drawn small, and reading a smaller copy is far cheaper
     * for the GE (its texture cache is tiny) and looks smoother */
    s->tex.mip[0] = (u8 *)s->tex.data + bytes;
    s->tex.mip[1] = (u8 *)s->tex.mip[0] + bytes / 4;
    half565(s->tex.data, tw, th, s->tex.mip[0]);
    half565(s->tex.mip[0], tw / 2, th / 2, s->tex.mip[1]);
    s->tex.levels = 3;
    gfx_flush(s->tex.data, bytes + bytes / 4 + bytes / 16);
    s->tex.w = tw;
    s->tex.h = th;
    s->tex.tbw = tw;
    s->tex.psm = GU_PSM_5650;
    s->tex.clut = NULL;
    s->img_w = h[8] | h[9] << 8;
    s->img_h = h[10] | h[11] << 8;
    s->side = h[12] | h[13] << 8 | h[14] << 16 | (u32)h[15] << 24;
    s->disc = (h[16] & 1) && tw >= 256;
    return 0;
}

static void rebuild_tabpos(void)
{
    int t, i;
    free(g_tabpos);
    free(g_failed);
    g_tabpos = malloc((g_game_count + 1) * sizeof(int));
    g_failed = calloc(g_game_count + 1, 1);
    for (t = 0; t < TAB_COUNT; t++)
        for (i = 0; i < g_tabs[t].count; i++)
            g_tabpos[g_tabs[t].items[i]] = i;
}

static int distance(int game, int tab, int pos)
{
    int d;
    if (tab_of_plat(g_games[game].plat) != tab)
        return 1 << 20;
    d = g_tabpos[game] - pos;
    return d < 0 ? -d : d;
}

static int pick_slot(int tab, int pos)
{
    int i, best = -1, best_d = PROTECT;
    for (i = 0; i < NSLOTS; i++)
        if (g_slots[i].game < 0)
            return i;
    for (i = 0; i < NSLOTS; i++) {
        int d = distance(g_slots[i].game, tab, pos);
        if (d > best_d) {
            best_d = d;
            best = i;
        }
    }
    return best;
}

static int loader_thread(SceSize args, void *argp)
{
    char path[320];
    (void)args;
    (void)argp;
    for (;;) {
        int tab, pos, k, want = -1, s;
        TabList *tl;
        if (g_paused || !g_tabpos) {
            g_idle = 1;
            sceKernelDelayThread(10000);
            continue;
        }
        g_idle = 0;
        tab = g_focus_tab;
        pos = g_focus_pos;
        tl = &g_tabs[tab];
        for (k = 0; k <= 2 * LOAD_RANGE && want < 0; k++) {
            int off = (k + 1) / 2 * ((k & 1) ? 1 : -1), i = pos + off, gi;
            if (i < 0 || i >= tl->count)
                continue;
            gi = tl->items[i];
            if (g_games[gi].slot >= 0 || !g_games[gi].cover[0] || g_failed[gi])
                continue;
            want = gi;
        }
        if (want < 0) {
            g_idle = 1;
            sceKernelDelayThread(8000);
            continue;
        }
        s = pick_slot(tab, pos);
        if (s < 0) {
            sceKernelDelayThread(8000);
            continue;
        }
        if (g_slots[s].game >= 0) {
            g_games[g_slots[s].game].slot = -1;
            g_slots[s].game = -1;
        }
        g_slots[s].ready = 0;
        snprintf(path, sizeof(path), "%s/data/covers/%s", g_app_dir, g_games[want].cover);
        if (load_cvr(path, &g_slots[s], 0) == 0) {
            g_slots[s].game = want;
            g_slots[s].fade = 0;
            g_slots[s].ready = 1;
            g_games[want].slot = s;
        } else {
            g_failed[want] = 1;
            log_printf("cover failed: %s", path);
        }
    }
    return 0;
}

void covers_init(void)
{
    char path[320];
    int i;
    SceUID th;
    for (i = 0; i < NSLOTS; i++) {
        g_slots[i].tex.data = gfx_alloc_tex(SLOT_BYTES);
        g_slots[i].game = -1;
        g_slots[i].ready = 0;
    }
    for (i = 0; i < PLAT_COUNT; i++) {
        snprintf(path, sizeof(path), "%s/data/covers/default/%s.cvr", g_app_dir, plat_ids[i]);
        if (load_cvr(path, &g_defaults[i], 1) == 0)
            g_defaults[i].ready = 1;
        else
            log_printf("default cover failed: %s", path);
        g_defaults[i].fade = 1;
    }
    rebuild_tabpos();
    th = sceKernelCreateThread("cover_loader", loader_thread, 0x30, 0x4000, PSP_THREAD_ATTR_USER, NULL);
    if (th >= 0)
        sceKernelStartThread(th, 0, NULL);
}

void covers_focus(int tab, int pos)
{
    g_focus_tab = tab;
    g_focus_pos = pos;
}

CoverSlot *covers_get(int game)
{
    int s = g_games[game].slot;
    if (s < 0 || !g_slots[s].ready || g_slots[s].game != game)
        return NULL;
    return &g_slots[s];
}

CoverSlot *covers_default(int plat)
{
    return g_defaults[plat].ready ? &g_defaults[plat] : NULL;
}

void covers_pause(int pause)
{
    g_paused = pause;
    if (pause)
        while (!g_idle)
            sceKernelDelayThread(2000);
}

void covers_reset(void)
{
    int i;
    for (i = 0; i < NSLOTS; i++) {
        g_slots[i].game = -1;
        g_slots[i].ready = 0;
    }
    rebuild_tabpos();
}
