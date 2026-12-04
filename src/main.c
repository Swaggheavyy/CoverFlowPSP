/* Cover Flow PSP - a cover flow launcher for PSP, PS1, Game Boy and NES games
 * Inspired by RetroFlow (PS Vita) and Cover Flow Pro (PS3). */
#include "common.h"
#include "gfx.h"
#include "font.h"
#include "library.h"
#include "covers.h"
#include "flow.h"
#include "launch.h"
#include "settings.h"
#include "input.h"
#include "audio.h"
#include "bg.h"
#include "autocover.h"
#include "sprites.h"

PSP_MODULE_INFO("CoverFlowPSP", PSP_MODULE_USER, 1, 1);
PSP_MAIN_THREAD_ATTR(PSP_THREAD_ATTR_USER | PSP_THREAD_ATTR_VFPU);
PSP_HEAP_SIZE_KB(-2048);

const char *plat_names[PLAT_COUNT] = {"PSP", "PS1", "GBA", "GB", "GBC", "NES"};
const char *plat_ids[PLAT_COUNT] = {"psp", "ps1", "gba", "gb", "gbc", "nes"};
const char *tab_names[TAB_COUNT] = {"PSP", "PS1", "GAME BOY", "NES"};
static const char *plat_full[PLAT_COUNT] = {"PlayStation Portable", "PlayStation", "Game Boy Advance",
                                            "Game Boy", "Game Boy Color", "Nintendo Entertainment System"};
static const int tab_logo[TAB_COUNT] = {SPR_LOGO_PSP, SPR_LOGO_PS1, SPR_LOGO_GB, SPR_LOGO_NES};
char g_app_dir[256] = "ms0:/PSP/GAME/CoverFlowPSP";

static volatile int g_running = 1;

/* ------------------------------------------------------------------ state */

enum { OV_NONE, OV_INFO, OV_SETTINGS, OV_ABOUT, OV_NOTICE };

static int g_tab;
static int g_sel[TAB_COUNT];
static float g_pos[TAB_COUNT];
static float g_time;
static float g_tab_fade = 1;
static float g_title_fade = 1;
static int g_overlay = OV_NONE;
static float g_overlay_t;          /* 0..1 open amount */
static int g_menu_row, g_menu_top;
static float g_launch = -1;        /* <0 idle, else 0..1 launch animation */
static char g_toast[160];
static float g_toast_t;
static char g_letter;
static float g_letter_t;
static u32 g_ui;                   /* UI colour */
static const char *g_np_last;      /* "now playing" chip */
static float g_np_t;
static char g_support[128];        /* data/support.txt: the tip jar line in About */

static const u32 COL_CROSS = RGBA(124, 178, 255, 255), COL_CIRCLE = RGBA(255, 104, 104, 255),
                 COL_TRI = RGBA(70, 226, 166, 255), COL_SQUARE = RGBA(255, 130, 210, 255);

/* ------------------------------------------------------------------ small UI pieces */

static void tri(float cx, float cy, float s, int up, u32 c)
{
    const unsigned short *r = sprite_rects[SPR_WHITE];
    Vtx *v = gfx_verts(3);
    float u = r[0] + 4, vv = r[1] + 4, dy = up ? -s * 0.5f : s * 0.5f;
    gfx_bind(&g_sprites, 1);
    v[0] = (Vtx){u, vv, c, cx, cy + dy, 0};
    v[1] = (Vtx){u, vv, c, cx - s * 0.6f, cy - dy, 0};
    v[2] = (Vtx){u, vv, c, cx + s * 0.6f, cy - dy, 0};
    sceGuDrawArray(GU_TRIANGLES, VTX_2D, 3, 0, v);
}

static float badge(float x, float y, const char *txt, u32 col)
{
    float w = text_width(FONT_SMALL, txt) + 10;
    if (w < 16)
        w = 16;
    spr_part(SPR_BADGE_LINE, 0, 0, 0.3f, 1, x, y, 5, 14, col);
    spr_part(SPR_BADGE_LINE, 0.3f, 0, 0.7f, 1, x + 5, y, w - 10, 14, col);
    spr_part(SPR_BADGE_LINE, 0.7f, 0, 1, 1, x + w - 5, y, 5, 14, col);
    text_draw_center(FONT_SMALL, x + w * 0.5f, y + 0.5f, txt, col);
    return w;
}

/* text with a soft dark halo, readable over any background */
static void text_shadow(int f, float x, float y, const char *s, u32 col)
{
    u32 sh = RGBA(0, 0, 0, (int)(((col >> 24) & 255) * 0.55f));
    text_draw(f, x + 1, y + 1, s, sh);
    text_draw(f, x, y, s, col);
}

enum { H_CROSS, H_CIRCLE, H_TRI, H_SQUARE, H_BADGE, H_BADGE2, H_UPDOWN };

typedef struct {
    int kind;
    const char *a, *b;    /* badge text(s) */
    const char *label;
} Hint;

static float hint_icon_width(const Hint *h)
{
    float w;
    switch (h->kind) {
    case H_BADGE: w = text_width(FONT_SMALL, h->a) + 10; return w < 16 ? 16 : w;
    case H_BADGE2: return text_width(FONT_SMALL, h->a) + 10 + 3 + text_width(FONT_SMALL, h->b) + 10;
    case H_UPDOWN: return 16;
    default: return 14;
    }
}

static float hint_width(const Hint *h) { return hint_icon_width(h) + 5 + text_width(FONT_SMALL, h->label); }

/* the button hints: floating along the bottom, no bar (like Cover Flow Pro) */
static void draw_hints(const Hint *hs, int n, float y, float alpha)
{
    float total = 0, x, gap;
    int i;
    u32 txt = WITH_ALPHA(RGBA(228, 232, 242, 255), (int)(255 * alpha));
    u32 dim = WITH_ALPHA(RGBA(205, 210, 222, 255), (int)(235 * alpha));
    if (alpha <= 0.01f)
        return;
    /* a faint shade so the hints sit on bright backgrounds too */
    rect_grad_v(0, y - 14, SCR_W, SCR_H - y + 14, RGBA(0, 0, 0, 0), RGBA(0, 0, 0, (int)(120 * alpha)));
    for (i = 0; i < n; i++)
        total += hint_width(&hs[i]);
    gap = (SCR_W - 30 - total) / (n > 1 ? n - 1 : 1);
    if (gap > 24)
        gap = 24;
    x = floorf(SCR_W * 0.5f - (total + gap * (n - 1)) * 0.5f);
    for (i = 0; i < n; i++) {
        const Hint *h = &hs[i];
        float cy = y + 10, w = hint_icon_width(h);
        switch (h->kind) {
        case H_CROSS: spr(SPR_BTN_CROSS, x - 1, cy - 7.5f, 15, 15, WITH_ALPHA(COL_CROSS, (int)(255 * alpha))); break;
        case H_CIRCLE: spr(SPR_BTN_CIRCLE, x - 1, cy - 7.5f, 15, 15, WITH_ALPHA(COL_CIRCLE, (int)(255 * alpha))); break;
        case H_TRI: spr(SPR_BTN_TRIANGLE, x - 1, cy - 7.5f, 15, 15, WITH_ALPHA(COL_TRI, (int)(255 * alpha))); break;
        case H_SQUARE: spr(SPR_BTN_SQUARE, x - 1, cy - 7.5f, 15, 15, WITH_ALPHA(COL_SQUARE, (int)(255 * alpha))); break;
        case H_BADGE: badge(x, cy - 7, h->a, dim); break;
        case H_BADGE2: {
            float w1 = badge(x, cy - 7, h->a, dim);
            badge(x + w1 + 3, cy - 7, h->b, dim);
            break;
        }
        case H_UPDOWN:
            tri(x + 4, cy - 1, 7, 1, dim);
            tri(x + 12, cy + 1, 7, 0, dim);
            break;
        }
        text_shadow(FONT_SMALL, x + w + 5, y + 3.5f, h->label, txt);
        x += hint_width(h) + gap;
    }
}

static void format_size(u32 kbytes, char *out, int n)
{
    if (kbytes >= 1024 * 1024)
        snprintf(out, n, "%.1f GB", kbytes / (1024.0f * 1024.0f));
    else if (kbytes >= 10 * 1024)
        snprintf(out, n, "%d MB", (int)(kbytes / 1024));
    else if (kbytes >= 1024)
        snprintf(out, n, "%.1f MB", kbytes / 1024.0f);
    else
        snprintf(out, n, "%d KB", (int)kbytes);
}

static void toast(const char *msg)
{
    strncpy(g_toast, msg, sizeof(g_toast) - 1);
    g_toast_t = 4.0f;
    log_printf("message: %s", msg);
}

static void set_ui_color(void)
{
    g_ui = color_values[g_set.color];
    bg_set_color(g_ui);
}

/* ------------------------------------------------------------------ tabs */

static int tab_visible(int t) { return g_tabs[t].count > 0; }

static int visible_tabs(void)
{
    int t, n = 0;
    for (t = 0; t < TAB_COUNT; t++)
        n += tab_visible(t);
    return n;
}

static void switch_tab(int dir)
{
    int t = g_tab, i;
    for (i = 0; i < TAB_COUNT; i++) {
        t = (t + dir + TAB_COUNT) % TAB_COUNT;
        if (tab_visible(t))
            break;
    }
    if (t != g_tab) {
        g_tab = t;
        g_tab_fade = 0;
        g_title_fade = 0;
        g_set.tab = t;
        sfx_play(SND_TAB);
    }
}

static float tab_content_width(int t)
{
    int s = tab_logo[t];
    return s >= 0 ? sprite_rects[s][2] : text_width(FONT_BODY, tab_names[t]);
}

/* the console tabs: logos in pills, only for consoles that have games */
static void draw_tabs(float alpha)
{
    float widths[TAB_COUNT], total = 0, x;
    int t, n = visible_tabs();
    const float gap = 6, h = 23, y = 6;
    if (!n)
        return;
    for (t = 0; t < TAB_COUNT; t++) {
        widths[t] = tab_visible(t) ? tab_content_width(t) + 26 : 0;
        total += widths[t];
    }
    total += gap * (n - 1);
    x = floorf(SCR_W * 0.5f - total * 0.5f);
    if (n > 1)
        badge(x - 26, y + 4.5f, "L", WITH_ALPHA(RGBA(210, 215, 228, 255), (int)(220 * alpha)));
    for (t = 0; t < TAB_COUNT; t++) {
        int on = t == g_tab, s = tab_logo[t];
        float cx = x + widths[t] * 0.5f;
        if (!tab_visible(t))
            continue;
        pill(x, y, widths[t], h, WITH_ALPHA(on ? RGBA(10, 16, 32, 255) : RGBA(14, 16, 24, 255), (int)((on ? 215 : 140) * alpha)), 0);
        if (on) {
            gfx_blend_add();
            pill(x - 1, y - 1, widths[t] + 2, h + 2, WITH_ALPHA(g_ui, (int)(90 * alpha)), 1);
            gfx_blend_normal();
            pill(x, y, widths[t], h, WITH_ALPHA(color_mix(g_ui, 0xFFFFFF, 0.2f), (int)(255 * alpha)), 1);
        }
        if (s >= 0) {
            float lw = sprite_rects[s][2], lh = sprite_rects[s][3];
            spr(s, floorf(cx - lw * 0.5f), floorf(y + (h - lh) * 0.5f), lw, lh,
                WITH_ALPHA(0xFFFFFF, (int)((on ? 255 : 120) * alpha)));
        } else {
            text_draw_center(FONT_BODY, cx, y + 4, tab_names[t],
                             WITH_ALPHA(on ? 0xFFFFFF : RGBA(170, 176, 190, 255), (int)(255 * alpha)));
        }
        x += widths[t] + gap;
    }
    if (n > 1)
        badge(x - gap + 10, y + 4.5f, "R", WITH_ALPHA(RGBA(210, 215, 228, 255), (int)(220 * alpha)));
}

/* ------------------------------------------------------------------ settings */

typedef struct {
    const char *label;
    char value[48];
} MenuRow;

enum { M_COLOR, M_BG, M_SFX, M_SFXVOL, M_MUSIC, M_MUSICVOL, M_CASES, M_HBLOOK, M_REFL, M_ANIM, M_FIND,
       M_FOUND, M_THE, M_EMU, M_INFO, M_FPS, M_ABOUT, M_EXIT, M_COUNT };
#define MENU_VISIBLE 11

static void menu_values(MenuRow *r)
{
    static const char *labels[M_COUNT] = {"UI Color", "Background", "Sound Effects", "Effects Volume", "Music",
                                          "Music Volume", "Game Cases", "Homebrew Look", "Reflections",
                                          "Moving Background", "Find New Games", "Show All Homebrew / PSN",
                                          "Ignore \"The\" When Sorting", "Game Boy / NES Opens In",
                                          "Show Game Info", "Show FPS", "About Cover Flow PSP", "Exit to XMB"};
    int i;
    for (i = 0; i < M_COUNT; i++) {
        r[i].label = labels[i];
        r[i].value[0] = 0;
    }
    strcpy(r[M_COLOR].value, color_names[g_set.color]);
    snprintf(r[M_BG].value, sizeof(r[0].value), "%s", bg_name(g_set.background));
    strcpy(r[M_SFX].value, sfx_style_names[g_set.sfx_style]);
    snprintf(r[M_SFXVOL].value, sizeof(r[0].value), "%d", g_set.sfx_volume);
    if (g_set.music == 0)
        strcpy(r[M_MUSIC].value, "Off");
    else if (g_set.music == 1)
        strcpy(r[M_MUSIC].value, music_count() ? "All (Shuffle)" : "No music found");
    else
        snprintf(r[M_MUSIC].value, sizeof(r[0].value), "%s", music_name(g_set.music - 2));
    snprintf(r[M_MUSICVOL].value, sizeof(r[0].value), "%d", g_set.music_volume);
    strcpy(r[M_CASES].value, g_set.cases ? "3D Cases" : "Flat Covers");
    strcpy(r[M_HBLOOK].value, g_set.homebrew_look ? "UMD Disc" : "Game Case");
    strcpy(r[M_FOUND].value, g_set.show_found ? "On" : "Off");
    strcpy(r[M_FPS].value, g_set.show_fps ? "On" : "Off");
    strcpy(r[M_REFL].value, g_set.reflections ? "On" : "Off");
    strcpy(r[M_ANIM].value, g_set.animated ? "On" : "Off");
    strcpy(r[M_THE].value, g_set.ignore_the ? "On" : "Off");
    strcpy(r[M_EMU].value, g_set.prefer_retroarch ? "RetroArch First" : "Own Emulator First");
    strcpy(r[M_INFO].value, g_set.show_info ? "On" : "Off");
}

static void draw_settings(float a)
{
    MenuRow rows[M_COUNT];
    float x = 72, y = 16, w = SCR_W - 144, h = 222, ry;
    int i;
    menu_values(rows);
    rect(0, 0, SCR_W, SCR_H, RGBA(0, 0, 0, (int)(150 * a)));
    panel(x, y, w, h, RGBA(10, 14, 26, (int)(246 * a)), 0);
    panel(x, y, w, h, WITH_ALPHA(g_ui, (int)(170 * a)), 1);
    text_draw(FONT_BODY, x + 14, y + 8, "Settings", WITH_ALPHA(0xFFFFFF, (int)(255 * a)));
    ry = y + 30;
    for (i = g_menu_top; i < M_COUNT && i < g_menu_top + MENU_VISIBLE; i++) {
        int on = i == g_menu_row;
        u32 tc = WITH_ALPHA(on ? 0xFFFFFF : RGBA(190, 196, 210, 255), (int)(255 * a));
        if (on) {
            pill(x + 6, ry - 1, w - 12, 15, WITH_ALPHA(g_ui, (int)(95 * a)), 0);
            pill(x + 6, ry - 1, w - 12, 15, WITH_ALPHA(g_ui, (int)(200 * a)), 1);
        }
        text_draw(FONT_SMALL, x + 16, ry, rows[i].label, tc);
        if (rows[i].value[0]) {
            float vw = text_draw_fit(FONT_SMALL, 0, -100, rows[i].value, 140, 0);
            text_draw_fit(FONT_SMALL, x + w - 26 - vw, ry, rows[i].value, 140, tc);
            if (on) {
                text_draw(FONT_SMALL, x + w - 36 - vw, ry, "<", tc);
                text_draw(FONT_SMALL, x + w - 20, ry, ">", tc);
            }
        }
        ry += 16.5f;
    }
    /* there is more above / below */
    if (g_menu_top > 0)
        tri(x + w - 18, y + 14, 7, 1, WITH_ALPHA(RGBA(190, 196, 210, 255), (int)(255 * a)));
    if (g_menu_top + MENU_VISIBLE < M_COUNT)
        tri(x + w - 18, y + h - 8, 7, 0, WITH_ALPHA(RGBA(190, 196, 210, 255), (int)(255 * a)));
}

static void draw_about(float a)
{
    char line[160];
    float x = 70, y = 20, w = SCR_W - 140, h = 226, ty, cw;
    int t, cfw = launch_cfw_version(), i;
    rect(0, 0, SCR_W, SCR_H, RGBA(0, 0, 0, (int)(110 * a)));
    panel(x, y, w, h, RGBA(10, 14, 26, (int)(240 * a)), 0);
    panel(x, y, w, h, WITH_ALPHA(g_ui, (int)(170 * a)), 1);
    spr(SPR_LOGO_APP, x + 12, y + 6, sprite_rects[SPR_LOGO_APP][2] * 0.6f, sprite_rects[SPR_LOGO_APP][3] * 0.6f,
        WITH_ALPHA(color_mix(g_ui, 0xFFFFFF, 0.7f), (int)(255 * a)));
    text_draw(FONT_SMALL, x + w - 34, y + 12, "v" APP_VERSION, WITH_ALPHA(RGBA(170, 176, 190, 255), (int)(255 * a)));
    /* the creator */
    cw = text_draw(FONT_SMALL, x + 16, y + 44, "Created by ", WITH_ALPHA(RGBA(170, 176, 190, 255), (int)(255 * a)));
    text_draw(FONT_BODY, x + 16 + cw, y + 42, "SwaggHeavyy", WITH_ALPHA(color_mix(g_ui, 0xFFFFFF, 0.6f), (int)(255 * a)));
    ty = y + 64;
    for (t = 0; t < TAB_COUNT; t++) {
        snprintf(line, sizeof(line), "%s: %d games", tab_names[t], g_tabs[t].count);
        text_draw(FONT_SMALL, x + 16, ty, line, WITH_ALPHA(RGBA(215, 220, 232, 255), (int)(255 * a)));
        ty += 14;
    }
    if (cfw)
        snprintf(line, sizeof(line), "Custom firmware: found (version 0x%08X)", cfw);
    else
        snprintf(line, sizeof(line), "Custom firmware: not found - games can't be started");
    text_draw(FONT_SMALL, x + 16, ty + 4, line, WITH_ALPHA(RGBA(215, 220, 232, 255), (int)(255 * a)));
    ty += 20;
    if (!g_emu_count)
        text_draw(FONT_SMALL, x + 16, ty, "Emulators: none found", WITH_ALPHA(RGBA(215, 220, 232, 255), (int)(255 * a)));
    for (i = 0; i < g_emu_count && i < (g_support[0] ? 2 : 3); i++) {
        snprintf(line, sizeof(line), "Emulator: %s", g_emus[i].name);
        text_draw_fit(FONT_SMALL, x + 16, ty, line, w - 32, WITH_ALPHA(RGBA(215, 220, 232, 255), (int)(255 * a)));
        ty += 13;
    }
    if (g_support[0])          /* free forever; the tip jar, for anyone who wants to */
        text_draw_fit(FONT_SMALL, x + 16, y + h - 50, g_support, w - 32,
                      WITH_ALPHA(color_mix(g_ui, 0xFFFFFF, 0.55f), (int)(255 * a)));
    text_draw_wrap(FONT_SMALL, x + 16, y + h - 32, "Inspired by RetroFlow and Cover Flow Pro. Covers from RetroFlow "
                   "and libretro. Font: Inter (OFL).", w - 32, 2, WITH_ALPHA(RGBA(140, 146, 160, 255), (int)(255 * a)));
}

/* data/support.txt: one line for the About page */
static void support_load(void)
{
    char path[300];
    SceUID fd;
    int n, i;
    snprintf(path, sizeof(path), "%s/data/support.txt", g_app_dir);
    fd = sceIoOpen(path, PSP_O_RDONLY, 0);
    if (fd < 0)
        return;
    n = sceIoRead(fd, g_support, sizeof(g_support) - 1);
    sceIoClose(fd);
    g_support[n > 0 ? n : 0] = 0;
    for (i = 0; g_support[i]; i++)
        if (g_support[i] == '\r' || g_support[i] == '\n') {
            g_support[i] = 0;
            break;
        }
}

/* the first time there's no cover pack: how to get the real boxart */
static void draw_notice(float a)
{
    float x = 60, y = 50, w = SCR_W - 120, h = 156;
    rect(0, 0, SCR_W, SCR_H, RGBA(0, 0, 0, (int)(130 * a)));
    panel(x, y, w, h, RGBA(10, 14, 26, (int)(244 * a)), 0);
    panel(x, y, w, h, WITH_ALPHA(g_ui, (int)(170 * a)), 1);
    text_draw(FONT_BODY, x + 16, y + 12, "Want the real box art?", WITH_ALPHA(0xFFFFFF, (int)(255 * a)));
    text_draw_wrap(FONT_SMALL, x + 16, y + 40,
                   "Your games' covers were made from their own XMB pictures, so PSP games show as UMDs. "
                   "For the real box art, connect your PSP to a computer with internet and run "
                   "Cover Flow PSP Setup (it's in the download, see the Read Me).", w - 32, 6,
                   WITH_ALPHA(RGBA(205, 212, 226, 255), (int)(255 * a)));
    text_draw_wrap(FONT_SMALL, x + 16, y + h - 34, "You can switch any game between UMD and case in its info "
                   "(press Triangle, then Square).", w - 32, 2, WITH_ALPHA(RGBA(150, 158, 176, 255), (int)(255 * a)));
}

/* shown as a UMD? your choice for this game, else Settings > Homebrew Look for homebrew and for
 * games whose cover was made from their XMB pictures */
static int default_umd(const Game *g)
{
    return (g->homebrew || g->xmbart) && g_set.homebrew_look;
}

static int game_is_umd(const Game *g)
{
    if (g->plat != PLAT_PSP)
        return 0;
    if (g->look)
        return g->look == LOOK_UMD;
    return default_umd(g);
}

static void toggle_look(Game *g)
{
    int want_umd = !game_is_umd(g);
    lib_set_look(g, want_umd == default_umd(g) ? LOOK_DEFAULT : want_umd ? LOOK_UMD : LOOK_CASE);
    sfx_play(SND_CHANGE);
}

static void draw_info(const Game *g, float a)
{
    char line[200], size[24];
    float x = 236, y = 38, w = SCR_W - x - 12, h = 186, ty, lw = 64;
    const char *fname = strrchr(g->path, '/');
    int e;
    /* an EBOOT.PBP says little on its own: show its folder too ("AOE II/EBOOT.PBP") */
    if (fname && !strcasecmp(fname + 1, "EBOOT.PBP")) {
        const char *p = fname - 1;
        while (p > g->path && *p != '/')
            p--;
        if (*p == '/')
            fname = p;
    }
    u32 lab = WITH_ALPHA(RGBA(140, 148, 166, 255), (int)(255 * a));
    u32 val = WITH_ALPHA(RGBA(225, 230, 240, 255), (int)(255 * a));
    x += (1 - a) * 40;
    panel(x, y, w, h, RGBA(8, 12, 24, (int)(225 * a)), 0);
    panel(x, y, w, h, WITH_ALPHA(g_ui, (int)(170 * a)), 1);
    ty = y + 9;
    ty += text_draw_wrap(FONT_BODY, x + 12, ty, g->title, w - 24, 3, WITH_ALPHA(0xFFFFFF, (int)(255 * a))) * text_height(FONT_BODY);
    snprintf(line, sizeof(line), "%s%s%s", g->kind == KIND_HOMEBREW ? "PSP Homebrew" :
             g->kind == KIND_PSN ? "PlayStation Network" : plat_full[g->plat],
             g->year[0] ? "  \xB7  " : "", g->year);
    text_draw_fit(FONT_SMALL, x + 12, ty + 2, line, w - 24, WITH_ALPHA(color_mix(g_ui, 0xFFFFFF, 0.45f), (int)(255 * a)));
    ty += 22;
#define ROW(label, value) do { text_draw(FONT_SMALL, x + 12, ty, label, lab); \
        text_draw_fit(FONT_SMALL, x + 12 + lw, ty, value, w - 24 - lw, val); ty += 14; } while (0)
    if (g->dev[0])
        ROW("Developer", g->dev);
    if (g->pub[0])
        ROW("Publisher", g->pub);
    if (g->serial[0])
        ROW(g->kind == KIND_ROM ? "Game code" : "Disc ID", g->serial);
    format_size(g->size_kb, size, sizeof(size));
    ROW("Size", size);
    ROW("File", fname ? fname + 1 : g->path);
    ROW("Storage", !strncasecmp(g->path, "ef0", 3) ? "Internal storage" : "Memory Stick");
    if (g->kind == KIND_ROM) {
        e = launch_pick_emu(g, g_set.prefer_retroarch);
        ROW("Opens in", e >= 0 ? g_emus[e].name : "No emulator found");
    } else {
        ROW("Opens in", g->kind == KIND_ISO ? "Custom firmware (ISO)" : g->kind == KIND_HOMEBREW ? "Its own EBOOT" :
                        g->kind == KIND_PSN ? "Custom firmware (PSN)"
                                                                       : "PS1 emulator (POPS)");
    }
    if (g->plat == PLAT_PSP)
        ROW("Shown as", game_is_umd(g) ? "UMD Disc" : "Game Case");
    if (!g->cover[0])
        ROW("Cover", "None yet (plain case)");
    else if (g->xmbart)
        ROW("Cover", "From its XMB pictures");
}

/* ------------------------------------------------------------------ autotest (PPSSPP screenshots) */

static char *g_script;
static int g_script_wait;

static void save_bmp(const char *name)
{
    char path[300];
    u32 *fb = gfx_last_frame();
    static u8 row[SCR_W * 3];
    u8 head[54];
    SceUID fd;
    int y, x, size = 54 + SCR_W * SCR_H * 3;
    if (!fb)
        return;
    snprintf(path, sizeof(path), "%s/shots", g_app_dir);
    sceIoMkdir(path, 0777);
    snprintf(path, sizeof(path), "%s/shots/%s.bmp", g_app_dir, name);
    fd = sceIoOpen(path, PSP_O_WRONLY | PSP_O_CREAT | PSP_O_TRUNC, 0777);
    if (fd < 0)
        return;
    memset(head, 0, sizeof(head));
    head[0] = 'B';
    head[1] = 'M';
    memcpy(head + 2, &size, 4);
    head[10] = 54;
    head[14] = 40;
    *(int *)(head + 18) = SCR_W;
    *(int *)(head + 22) = SCR_H;
    head[26] = 1;
    head[28] = 24;
    sceIoWrite(fd, head, 54);
    for (y = SCR_H - 1; y >= 0; y--) {
        for (x = 0; x < SCR_W; x++) {
            u32 p = fb[y * BUF_W + x];
            row[x * 3] = (p >> 16) & 255;
            row[x * 3 + 1] = (p >> 8) & 255;
            row[x * 3 + 2] = p & 255;
        }
        sceIoWrite(fd, row, sizeof(row));
    }
    sceIoClose(fd);
    log_printf("shot %s", name);
}

static void script_load(void)
{
    char path[300];
    SceIoStat st;
    SceUID fd;
    snprintf(path, sizeof(path), "%s/autotest.txt", g_app_dir);
    if (sceIoGetstat(path, &st) < 0 || st.st_size > 16000)
        return;
    g_script = calloc(1, (int)st.st_size + 1);
    fd = sceIoOpen(path, PSP_O_RDONLY, 0);
    sceIoRead(fd, g_script, (int)st.st_size);
    sceIoClose(fd);
}

static u32 button_named(const char *s)
{
    static const struct { const char *n; u32 b; } names[] = {
        {"CROSS", PSP_CTRL_CROSS}, {"CIRCLE", PSP_CTRL_CIRCLE}, {"TRIANGLE", PSP_CTRL_TRIANGLE},
        {"SQUARE", PSP_CTRL_SQUARE}, {"LEFT", PSP_CTRL_LEFT}, {"RIGHT", PSP_CTRL_RIGHT}, {"UP", PSP_CTRL_UP},
        {"DOWN", PSP_CTRL_DOWN}, {"L", PSP_CTRL_LTRIGGER}, {"R", PSP_CTRL_RTRIGGER}, {"START", PSP_CTRL_START},
        {"SELECT", PSP_CTRL_SELECT},
    };
    unsigned i;
    for (i = 0; i < sizeof(names) / sizeof(names[0]); i++)
        if (!strcmp(s, names[i].n))
            return names[i].b;
    return 0;
}

/* runs after a frame is finished: may take a screenshot of it, or queue a button for the next */
static void script_step(void)
{
    char line[96], cmd[32], arg[64];
    int n;
    if (!g_script || !*g_script)
        return;
    if (g_script_wait > 0) {
        g_script_wait--;
        return;
    }
    while (*g_script) {
        char *e = g_script;
        n = 0;
        while (*e && *e != '\n' && n < (int)sizeof(line) - 1)
            line[n++] = *e++;
        line[n] = 0;
        g_script = *e ? e + 1 : e;
        if (n && line[n - 1] == '\r')
            line[n - 1] = 0;
        cmd[0] = arg[0] = 0;
        if (sscanf(line, "%31s %63s", cmd, arg) < 1 || cmd[0] == '#')
            continue;
        if (!strcmp(cmd, "wait")) {
            g_script_wait = atoi(arg);
            return;
        }
        if (!strcmp(cmd, "press")) {
            input_inject(button_named(arg));
            g_script_wait = 1;
            return;
        }
        if (!strcmp(cmd, "shot"))
            save_bmp(arg);
        if (!strcmp(cmd, "record")) {
            char p[300];
            snprintf(p, sizeof(p), "%s/shots", g_app_dir);
            sceIoMkdir(p, 0777);
            snprintf(p, sizeof(p), "%s/shots/audio.wav", g_app_dir);
            audio_record(p, atoi(arg));
        }
        if (!strcmp(cmd, "quit"))
            g_running = 0;
    }
}

/* ------------------------------------------------------------------ main loop pieces */

static void select_index(int i)
{
    TabList *tl = &g_tabs[g_tab];
    if (!tl->count)
        return;
    if (i < 0)
        i = 0;
    if (i >= tl->count)
        i = tl->count - 1;
    if (i != g_sel[g_tab]) {
        g_title_fade = 0.35f;
        sfx_play(SND_MOVE);
    }
    g_sel[g_tab] = i;
    /* long jumps: don't stream through every case on the way */
    if (g_pos[g_tab] < i - 9)
        g_pos[g_tab] = i - 9;
    if (g_pos[g_tab] > i + 9)
        g_pos[g_tab] = i + 9;
}

static void jump_letter(int dir)
{
    TabList *tl = &g_tabs[g_tab];
    int i = g_sel[g_tab];
    char cur;
    if (!tl->count)
        return;
    cur = g_games[tl->items[i]].letter;
    if (dir > 0) {
        while (i < tl->count - 1 && g_games[tl->items[i]].letter == cur)
            i++;
    } else {
        /* to the start of this letter, or of the previous one if already there */
        if (i > 0 && g_games[tl->items[i - 1]].letter != cur) {
            i--;
            cur = g_games[tl->items[i]].letter;
        }
        while (i > 0 && g_games[tl->items[i - 1]].letter == cur)
            i--;
    }
    if (i != g_sel[g_tab]) {
        g_sel[g_tab] = i;
        if (g_pos[g_tab] < i - 9)
            g_pos[g_tab] = i - 9;
        if (g_pos[g_tab] > i + 9)
            g_pos[g_tab] = i + 9;
        g_title_fade = 0.35f;
        sfx_play(SND_CHANGE);
    }
    g_letter = g_games[tl->items[i]].letter;
    g_letter_t = 1.0f;
}

static Game *current_game(void)
{
    TabList *tl = &g_tabs[g_tab];
    return tl->count ? &g_games[tl->items[g_sel[g_tab]]] : NULL;
}

static void remember_selection(void)
{
    int t;
    for (t = 0; t < TAB_COUNT; t++)
        if (g_tabs[t].count)
            strncpy(g_set.last[t], g_games[g_tabs[t].items[g_sel[t]]].path, sizeof(g_set.last[t]) - 1);
    g_set.tab = g_tab;
}

static void restore_selection(void)
{
    int t;
    for (t = 0; t < TAB_COUNT; t++) {
        int i = g_set.last[t][0] ? lib_find_path(t, g_set.last[t]) : -1;
        g_sel[t] = i < 0 ? 0 : i;
        g_pos[t] = g_sel[t];
    }
    g_tab = g_set.tab;
    if (!tab_visible(g_tab)) {
        for (t = 0; t < TAB_COUNT; t++)
            if (tab_visible(t)) {
                g_tab = t;
                break;
            }
    }
}

/* splash while scanning */
static u32 g_last_progress;

static void draw_splash2(const char *what, int found, const char *sub)
{
    char line[80];
    float lw = sprite_rects[SPR_LOGO_APP][2], lh = sprite_rects[SPR_LOGO_APP][3];
    gfx_frame_begin(0xFF000000);
    bg_draw(0.016f, g_time, 0);
    spr(SPR_LOGO_APP, floorf(SCR_W / 2 - lw / 2), 78, lw, lh, WITH_ALPHA(color_mix(g_ui, 0xFFFFFF, 0.75f), 255));
    if (found >= 0)
        snprintf(line, sizeof(line), "Finding %s...  %d", what, found);
    else
        snprintf(line, sizeof(line), "%s", what);
    text_draw_center(FONT_SMALL, SCR_W / 2, 150, line, RGBA(190, 198, 215, 255));
    if (sub)
        text_draw_center(FONT_SMALL, SCR_W / 2, 168, sub, RGBA(130, 138, 156, 255));
    gfx_frame_end(0);
}

static void draw_splash(const char *what, int found)
{
    draw_splash2(what, found, NULL);
}

static void scan_progress(const char *what, int found)
{
    u32 now = sceKernelGetSystemTimeLow();
    if (now - g_last_progress < 60000)
        return;
    g_last_progress = now;
    draw_splash(what, found);
}

static void do_scan(void)
{
    draw_splash("Finding your games...", -1);
    lib_scan(scan_progress, g_set.show_found ? LIB_FIND_ALL | LIB_SHOW_FOUND : 0);
    lib_sort(g_set.ignore_the);
}

/* covers for the games the PC Setup didn't cover (new games, or Setup never run), made from each
 * game's own XMB pictures. Made once: they're kept in data/covers/auto. O skips the rest for now. */
static int make_missing_covers(int can_skip)
{
    int i, todo = 0, made = 0, done = 0;
    char line[96];
    for (i = 0; i < g_game_count; i++)
        if (!g_games[i].cover[0] && g_games[i].kind != KIND_ROM)
            todo++;
    for (i = 0; i < g_game_count && todo; i++) {
        Game *g = &g_games[i];
        SceCtrlData pad;
        if (g->cover[0] || g->kind == KIND_ROM)
            continue;
        snprintf(line, sizeof(line), "Making covers from your games' XMB pictures...  %d of %d", ++done, todo);
        draw_splash2(line, -1, can_skip ? "Only this once. Press O to skip (the rest are made next time)." : NULL);
        if (can_skip && sceCtrlPeekBufferPositive(&pad, 1) > 0 && (pad.Buttons & PSP_CTRL_CIRCLE)) {
            log_printf("covers: skipped after %d", made);
            break;
        }
        made += autocover_make(g);
    }
    return made;
}

/* Settings > Find New Games: everything the XMB shows, and covers for what isn't in the pack */
static void find_new_games(void)
{
    int i, made = 0, found = 0;
    char line[96];
    draw_splash("Looking for new games...", -1);
    lib_scan(scan_progress, LIB_FIND_ALL | LIB_SHOW_FOUND);
    for (i = 0; i < g_game_count; i++)
        if (!g_games[i].listed)
            found++;
    made = make_missing_covers(0);
    g_set.show_found = 1;
    lib_sort(g_set.ignore_the);
    if (!found)
        snprintf(line, sizeof(line), "Every game on your PSP is already in the list.");
    else if (made)
        snprintf(line, sizeof(line), "Found %d game%s the PC Setup didn't list. %d new cover%s made.",
                 found, found == 1 ? "" : "s", made, made == 1 ? "" : "s");
    else
        snprintf(line, sizeof(line), "Found %d game%s the PC Setup didn't list.", found, found == 1 ? "" : "s");
    toast(line);
    log_printf("find new games: %d found, %d covers made", found, made);
}

static int exit_callback(int a, int b, void *c)
{
    (void)a; (void)b; (void)c;
    g_running = 0;
    return 0;
}

static int callback_thread(SceSize args, void *argp)
{
    int cb = sceKernelCreateCallback("Exit Callback", exit_callback, NULL);
    (void)args; (void)argp;
    sceKernelRegisterExitCallback(cb);
    sceKernelSleepThreadCB();
    return 0;
}

static int wrap(int v, int dir, int n) { return n > 0 ? (v + dir + n) % n : 0; }

/* left / right / cross on a settings row */
static void menu_change(int row, int dir)
{
    int changed = 1;
    switch (row) {
    case M_COLOR:
        g_set.color = wrap(g_set.color, dir, NUM_COLORS);
        set_ui_color();
        break;
    case M_BG:
        g_set.background = wrap(g_set.background, dir, bg_count());
        bg_select(g_set.background);
        break;
    case M_SFX:
        g_set.sfx_style = wrap(g_set.sfx_style, dir, NUM_SFX_STYLES);
        sfx_set_style(g_set.sfx_style);
        break;
    case M_SFXVOL:
        g_set.sfx_volume = clampf(g_set.sfx_volume + dir, 0, 10);
        sfx_set_volume(g_set.sfx_volume);
        break;
    case M_MUSIC:
        g_set.music = wrap(g_set.music, dir, music_count() + 2);
        music_select(g_set.music);
        break;
    case M_MUSICVOL:
        g_set.music_volume = clampf(g_set.music_volume + dir, 0, 10);
        music_set_volume(g_set.music_volume);
        break;
    case M_CASES: g_set.cases ^= 1; break;
    case M_HBLOOK: g_set.homebrew_look ^= 1; break;
    case M_FPS: g_set.show_fps ^= 1; break;
    case M_FOUND:
        g_set.show_found ^= 1;
        remember_selection();
        covers_pause(1);
        do_scan();
        covers_reset();
        covers_pause(0);
        restore_selection();
        break;
    case M_REFL: g_set.reflections ^= 1; break;
    case M_ANIM: g_set.animated ^= 1; break;
    case M_THE:
        g_set.ignore_the ^= 1;
        remember_selection();
        covers_pause(1);
        lib_sort(g_set.ignore_the);
        covers_reset();
        covers_pause(0);
        restore_selection();
        break;
    case M_EMU: g_set.prefer_retroarch ^= 1; break;
    case M_INFO: g_set.show_info ^= 1; break;
    default: changed = 0; break;
    }
    if (changed) {
        sfx_play(SND_CHANGE);
        settings_save();
    }
}

/* ------------------------------------------------------------------ main */

int main(int argc, char *argv[])
{
    Input in;
    char path[300];
    u32 last;
    int th;

    if (argc > 0 && argv[0]) {
        char *slash;
        strncpy(g_app_dir, argv[0], sizeof(g_app_dir) - 1);
        slash = strrchr(g_app_dir, '/');
        if (slash)
            *slash = 0;
    }
    {
        /* some loaders pass an odd argv[0]: fall back to the usual folder */
        SceIoStat st;
        snprintf(path, sizeof(path), "%s/data/ui/font.bin", g_app_dir);
        if (sceIoGetstat(path, &st) < 0)
            strcpy(g_app_dir, "ms0:/PSP/GAME/CoverFlowPSP");
    }
    th = sceKernelCreateThread("callbacks", callback_thread, 0x11, 0xFA0, 0, 0);
    if (th >= 0)
        sceKernelStartThread(th, 0, 0);

    log_open();
    settings_load();
    srand(sceKernelGetSystemTimeLow());
    gfx_init();
    input_init();
    snprintf(path, sizeof(path), "%s/data/ui/font.bin", g_app_dir);
    if (font_load(path) < 0)
        log_printf("font missing: %s", path);
    snprintf(path, sizeof(path), "%s/data/ui/sprites.bin", g_app_dir);
    if (gfx_load_sprites(path) < 0)
        log_printf("sprites missing: %s", path);
    bg_init();
    flow_init();
    if (g_set.background >= bg_count())
        g_set.background = 0;
    bg_select(g_set.background);
    set_ui_color();
    script_load();

    audio_init();
    sfx_set_volume(g_set.sfx_volume);
    sfx_set_style(g_set.sfx_style);
    music_scan();
    music_set_volume(g_set.music_volume);
    if (g_set.music > music_count() + 1)
        g_set.music = 1;
    music_select(g_set.music);

    support_load();
    {
        int have_pack = lib_load_index() >= 0;
        do_scan();
        make_missing_covers(1);
        if (!have_pack && !g_set.tip_shown && g_game_count)
            g_overlay = OV_NOTICE;
    }
    covers_init();
    restore_selection();
    log_printf("ready: %d games (%d with covers)", g_game_count, lib_count_with_covers());

    last = sceKernelGetSystemTimeLow();
    while (g_running) {
        u32 now = sceKernelGetSystemTimeLow();
        float dt = clampf((now - last) / 1000000.0f, 0.0f, 0.1f);
        TabList *tl = &g_tabs[g_tab];
        Game *cur;
        FlowStyle fs;
        last = now;
        g_time += dt;
        input_update(&in, dt);

        /* ---------------- input */
        if (g_launch >= 0) {
            /* launching: no input */
        } else if (g_overlay == OV_SETTINGS) {
            if (in.pressed & PSP_CTRL_UP) {
                g_menu_row = wrap(g_menu_row, -1, M_COUNT);
                sfx_play(SND_MOVE);
            }
            if (in.pressed & PSP_CTRL_DOWN) {
                g_menu_row = wrap(g_menu_row, 1, M_COUNT);
                sfx_play(SND_MOVE);
            }
            if (g_menu_row < g_menu_top)
                g_menu_top = g_menu_row;
            if (g_menu_row >= g_menu_top + MENU_VISIBLE)
                g_menu_top = g_menu_row - MENU_VISIBLE + 1;
            if (in.pressed & PSP_CTRL_LEFT)
                menu_change(g_menu_row, -1);
            if (in.pressed & PSP_CTRL_RIGHT)
                menu_change(g_menu_row, 1);
            if (in.pressed & PSP_CTRL_CROSS) {
                if (g_menu_row == M_FIND) {
                    sfx_play(SND_CONFIRM);
                    remember_selection();
                    covers_pause(1);
                    find_new_games();
                    covers_reset();
                    covers_pause(0);
                    restore_selection();
                    settings_save();
                    g_overlay = OV_NONE;
                } else if (g_menu_row == M_ABOUT) {
                    sfx_play(SND_OPEN);
                    g_overlay = OV_ABOUT;
                } else if (g_menu_row == M_EXIT) {
                    g_running = 0;
                } else {
                    menu_change(g_menu_row, 1);
                }
            }
            if (in.pressed & (PSP_CTRL_CIRCLE | PSP_CTRL_START)) {
                g_overlay = OV_NONE;
                sfx_play(SND_CLOSE);
            }
        } else if (g_overlay == OV_NOTICE) {
            if (in.pressed & (PSP_CTRL_CIRCLE | PSP_CTRL_CROSS | PSP_CTRL_START)) {
                g_overlay = OV_NONE;
                g_set.tip_shown = 1;
                settings_save();
                sfx_play(SND_CLOSE);
            }
        } else if (g_overlay == OV_ABOUT) {
            if (in.pressed & (PSP_CTRL_CIRCLE | PSP_CTRL_CROSS | PSP_CTRL_START)) {
                g_overlay = OV_SETTINGS;
                sfx_play(SND_CLOSE);
            }
        } else {
            if (g_overlay == OV_NONE) {
                if (in.pressed & PSP_CTRL_LEFT)
                    select_index(g_sel[g_tab] - 1);
                if (in.pressed & PSP_CTRL_RIGHT)
                    select_index(g_sel[g_tab] + 1);
                if (in.pressed & PSP_CTRL_UP)
                    jump_letter(-1);
                if (in.pressed & (PSP_CTRL_DOWN | PSP_CTRL_SQUARE))
                    jump_letter(1);
                if (in.pressed & PSP_CTRL_LTRIGGER)
                    switch_tab(-1);
                if (in.pressed & PSP_CTRL_RTRIGGER)
                    switch_tab(1);
                if (in.pressed & PSP_CTRL_START) {
                    g_overlay = OV_SETTINGS;
                    g_menu_row = g_menu_top = 0;
                    sfx_play(SND_OPEN);
                }
                if ((in.pressed & PSP_CTRL_TRIANGLE) && current_game()) {
                    g_overlay = OV_INFO;
                    sfx_play(SND_OPEN);
                }
                if ((in.pressed & PSP_CTRL_SELECT) && g_set.music == 1)
                    music_next();
            } else if (g_overlay == OV_INFO) {
                if (in.pressed & (PSP_CTRL_CIRCLE | PSP_CTRL_TRIANGLE)) {
                    g_overlay = OV_NONE;
                    sfx_play(SND_CLOSE);
                }
                if (in.pressed & PSP_CTRL_LEFT)
                    select_index(g_sel[g_tab] - 1);
                if (in.pressed & PSP_CTRL_RIGHT)
                    select_index(g_sel[g_tab] + 1);
                if ((in.pressed & PSP_CTRL_SQUARE) && current_game() && current_game()->plat == PLAT_PSP)
                    toggle_look(current_game());
            }
            if ((in.pressed & PSP_CTRL_CROSS) && current_game() && g_launch < 0) {
                g_launch = 0;
                sfx_play(SND_CONFIRM);
            }
        }

        /* ---------------- animate */
        tl = &g_tabs[g_tab];
        g_pos[g_tab] = approach(g_pos[g_tab], g_sel[g_tab], 13.0f, dt);
        if (fabsf(g_pos[g_tab] - g_sel[g_tab]) < 0.001f)
            g_pos[g_tab] = g_sel[g_tab];
        covers_focus(g_tab, g_sel[g_tab]);
        g_tab_fade = approach(g_tab_fade, 1, 9, dt);
        g_title_fade = approach(g_title_fade, 1, 14, dt);
        g_overlay_t = approach(g_overlay_t, g_overlay == OV_INFO ? 1 : 0, 12, dt);
        if (g_toast_t > 0)
            g_toast_t -= dt;
        if (g_letter_t > 0)
            g_letter_t -= dt * 1.4f;
        {
            const char *np = music_now_playing();
            if (np && np != g_np_last)
                g_np_t = 3.5f;
            g_np_last = np;
            if (g_np_t > 0)
                g_np_t -= dt;
        }
        cur = current_game();

        /* ---------------- draw */
        gfx_frame_begin(0xFF000000);
        bg_draw(dt, g_time, g_set.animated);
        if (tl->count) {
            fs.cases = g_set.cases;
            fs.reflections = g_set.reflections;
            fs.alpha = g_tab_fade;
            fs.launch = g_launch > 0 ? g_launch : 0;
            fs.time = g_time;
            fs.lift = g_overlay_t;
            fs.umd_homebrew = g_set.homebrew_look;
            flow_render(g_tab, g_pos[g_tab], &fs);
        }
        {
            float ui_a = 1.0f - (g_launch > 0 ? g_launch : 0);
            draw_tabs(ui_a);
            if (cur) {
                float ta = g_title_fade * ui_a * (1 - g_overlay_t);
                float tw = text_width(FONT_TITLE, cur->title);
                if (tw > 440)
                    tw = 440;
                text_draw_center_fit(FONT_TITLE, SCR_W / 2, 33, cur->title, 440, WITH_ALPHA(0xFFFFFF, (int)(255 * ta)));
                gfx_blend_add();
                spr(SPR_GLOWLINE, SCR_W / 2 - tw / 2 - 40, 55, tw + 80, 8, WITH_ALPHA(g_ui, (int)(200 * ta)));
                gfx_blend_normal();
                if (g_set.show_info) {
                    char line[160], size[24];
                    format_size(cur->size_kb, size, sizeof(size));
                    snprintf(line, sizeof(line), "%s%s%s  \xB7  %s  \xB7  %d of %d",
                             cur->kind == KIND_HOMEBREW ? "Homebrew" : cur->kind == KIND_PSN ? "PSN" : plat_names[cur->plat],
                             cur->year[0] ? "  \xB7  " : "", cur->year, size,
                             g_sel[g_tab] + 1, tl->count);
                    text_draw_center(FONT_SMALL, SCR_W / 2, 229, line,
                                     WITH_ALPHA(RGBA(176, 184, 200, 255), (int)(255 * ui_a * (1 - g_overlay_t) *
                                                                                 (1 - clampf(g_np_t * 2, 0, 1)))));
                }
            }
            if (!cur) {
                float lw = sprite_rects[SPR_LOGO_APP][2], lh = sprite_rects[SPR_LOGO_APP][3];
                spr(SPR_LOGO_APP, floorf(SCR_W / 2 - lw / 2), 40, lw, lh, WITH_ALPHA(color_mix(g_ui, 0xFFFFFF, 0.75f), 230));
                panel(56, 104, SCR_W - 112, 96, RGBA(6, 10, 20, 205), 0);
                panel(56, 104, SCR_W - 112, 96, WITH_ALPHA(g_ui, 150), 1);
                text_draw_center(FONT_TITLE, SCR_W / 2, 110, "No games found", 0xFFFFFFFF);
                text_draw_wrap(FONT_SMALL, 70, 140, "Put PSP games (.iso / .cso) in ISO, PS1 games in PSP/GAME, and "
                               "GBA, Game Boy and NES ROMs in ROMS or your emulator's folder. Then run Cover Flow PSP "
                               "Setup on your PC, or choose Find New Games in Settings.", SCR_W - 140, 5, RGBA(190, 198, 215, 255));
            }
            if (g_overlay_t > 0.01f && cur)
                draw_info(cur, g_overlay_t);
            if (g_letter_t > 0 && g_letter) {
                char s[2] = {g_letter, 0};
                float a = clampf(g_letter_t * 1.5f, 0, 1);
                panel(SCR_W / 2 - 34, 92, 68, 68, RGBA(6, 10, 20, (int)(190 * a)), 0);
                panel(SCR_W / 2 - 34, 92, 68, 68, WITH_ALPHA(g_ui, (int)(220 * a)), 1);
                text_draw_center(FONT_BIG, SCR_W / 2, 92 + 34 - text_height(FONT_BIG) * 0.5f, s, WITH_ALPHA(0xFFFFFF, (int)(255 * a)));
            }
            if (g_overlay == OV_INFO) {
                Hint h[4] = {{H_CROSS, 0, 0, "Launch"}, {H_CIRCLE, 0, 0, "Back"}, {H_SQUARE, 0, 0, "Show as UMD"},
                             {H_BADGE2, "<", ">", "Previous / Next"}};
                if (cur && cur->plat == PLAT_PSP) {
                    h[2].label = game_is_umd(cur) ? "Show as Case" : "Show as UMD";
                    draw_hints(h, 4, 249, ui_a);
                } else {
                    h[2] = h[3];
                    draw_hints(h, 3, 249, ui_a);
                }
            } else if (g_overlay == OV_NOTICE) {
                static const Hint h[] = {{H_CROSS, 0, 0, "OK"}};
                draw_hints(h, 1, 249, 1);
            } else if (g_overlay == OV_SETTINGS || g_overlay == OV_ABOUT) {
                static const Hint h[] = {{H_UPDOWN, 0, 0, "Choose"}, {H_BADGE2, "<", ">", "Change"}, {H_CIRCLE, 0, 0, "Close"}};
                draw_hints(h, 3, 249, 1);
            } else if (!cur) {
                static const Hint h[] = {{H_BADGE, "START", 0, "Settings"}};
                draw_hints(h, 1, 249, ui_a);
            } else {
                static const Hint h[] = {{H_CROSS, 0, 0, "Launch"}, {H_TRI, 0, 0, "Info"}, {H_UPDOWN, 0, 0, "A-Z"},
                                         {H_BADGE2, "L", "R", "Tabs"}, {H_BADGE, "SELECT", 0, "Next Song"},
                                         {H_BADGE, "START", 0, "Settings"}};
                int n = 6;
                Hint hs[6];
                memcpy(hs, h, sizeof(h));
                if (visible_tabs() < 2) {              /* one console: no tabs to switch */
                    memmove(&hs[3], &hs[4], sizeof(Hint) * 2);
                    n--;
                }
                if (g_set.music != 1) {               /* "next song" only while shuffling */
                    memmove(&hs[n - 2], &hs[n - 1], sizeof(Hint));
                    n--;
                }
                draw_hints(hs, n, 249, ui_a);
            }
            if (g_np_t > 0 && g_np_last && g_overlay == OV_NONE && cur) {
                char line[80];
                float a = clampf(g_np_t * 2, 0, 1) * ui_a, w;
                snprintf(line, sizeof(line), "Now Playing  \xB7  %s", g_np_last);
                w = text_width(FONT_SMALL, line) + 20;
                /* takes the info line's place for a moment */
                pill(SCR_W / 2 - w / 2, 226, w, 17, RGBA(8, 12, 24, (int)(215 * a)), 0);
                pill(SCR_W / 2 - w / 2, 226, w, 17, WITH_ALPHA(g_ui, (int)(160 * a)), 1);
                text_draw_center(FONT_SMALL, SCR_W / 2, 228, line, WITH_ALPHA(RGBA(220, 226, 238, 255), (int)(255 * a)));
            }
            if (g_overlay == OV_SETTINGS)
                draw_settings(1);
            if (g_overlay == OV_ABOUT)
                draw_about(1);
            if (g_overlay == OV_NOTICE)
                draw_notice(1);
            if (g_toast_t > 0) {
                float a = clampf(g_toast_t * 2, 0, 1), w = text_width(FONT_SMALL, g_toast) + 30;
                if (w > SCR_W - 30)
                    w = SCR_W - 30;
                panel(SCR_W / 2 - w / 2, 196, w, 26, RGBA(8, 10, 20, (int)(235 * a)), 0);
                panel(SCR_W / 2 - w / 2, 196, w, 26, WITH_ALPHA(COL_CIRCLE, (int)(200 * a)), 1);
                text_draw_center_fit(FONT_SMALL, SCR_W / 2, 202, g_toast, w - 20, WITH_ALPHA(0xFFFFFF, (int)(255 * a)));
            }
            if (g_launch > 0)
                rect(0, 0, SCR_W, SCR_H, RGBA(0, 0, 0, (int)(255 * clampf(g_launch * 1.3f - 0.3f, 0, 1))));
            if (g_set.show_fps) {
                /* frames counted over half a second */
                static int frames;
                static float acc, fps;
                char s[16];
                frames++;
                acc += dt;
                if (acc >= 0.5f) {
                    fps = frames / acc;
                    frames = 0;
                    acc = 0;
                }
                snprintf(s, sizeof(s), "%d FPS", (int)(fps + 0.5f));
                pill(4, 34, text_width(FONT_SMALL, s) + 14, 15, RGBA(0, 0, 0, 170), 0);
                text_draw(FONT_SMALL, 11, 35, s, fps >= 55 ? RGBA(120, 240, 150, 255) : fps >= 40 ? RGBA(250, 220, 90, 255)
                                                                                           : RGBA(255, 120, 110, 255));
            }
        }
        gfx_frame_end(1);
        script_step();

        /* ---------------- launching */
        if (g_launch >= 0) {
            g_launch += dt * 2.0f;
            music_duck(1.0f - g_launch);
            if (g_launch >= 1.0f) {
                char msg[160];
                remember_selection();
                settings_save();
                covers_pause(1);
                audio_shutdown();
                launch_game(cur, g_set.prefer_retroarch, msg, sizeof(msg));
                /* still here: it didn't start */
                audio_init();                     /* the music picks up again by itself */
                sfx_set_style(g_set.sfx_style);
                music_duck(1.0f);
                covers_pause(0);
                toast(msg);
                sfx_play(SND_CLOSE);
                g_launch = -1;
            }
        }
    }
    remember_selection();
    settings_save();
    audio_shutdown();
    log_printf("bye");
    sceGuTerm();
    sceKernelExitGame();
    return 0;
}
