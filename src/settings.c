/* Cover Flow PSP - settings.ini next to the EBOOT */
#include "settings.h"

Settings g_set;

const char *color_names[NUM_COLORS] = {"Blue", "Purple", "Pink", "Red", "Orange", "Green", "Teal", "Silver"};
const u32 color_values[NUM_COLORS] = {
    RGBA(40, 120, 255, 255), RGBA(140, 80, 255, 255), RGBA(255, 80, 190, 255), RGBA(255, 60, 70, 255),
    RGBA(255, 140, 30, 255), RGBA(40, 210, 120, 255), RGBA(30, 200, 220, 255), RGBA(190, 196, 210, 255),
};

static const char *last_keys[TAB_COUNT] = {"last_psp", "last_ps1", "last_gb", "last_nes"};

static void defaults(void)
{
    memset(&g_set, 0, sizeof(g_set));
    g_set.color = 0;
    g_set.cases = 1;
    g_set.reflections = 1;
    g_set.animated = 1;
    g_set.ignore_the = 1;
    g_set.prefer_retroarch = 1;
    g_set.show_info = 1;
    g_set.background = 0;
    g_set.sfx_style = 1;
    g_set.sfx_volume = 7;
    g_set.music = 1;
    g_set.music_volume = 5;
    g_set.homebrew_look = 1;
    g_set.show_found = 1;
    g_set.show_fps = 0;
    g_set.tab = TAB_PSP;
}

void settings_load(void)
{
    char path[300], *buf, *p;
    SceUID fd;
    int n, i;
    defaults();
    snprintf(path, sizeof(path), "%s/settings.ini", g_app_dir);
    fd = sceIoOpen(path, PSP_O_RDONLY, 0);
    if (fd < 0)
        return;
    buf = malloc(8192);
    n = sceIoRead(fd, buf, 8191);
    sceIoClose(fd);
    if (n < 0)
        n = 0;
    buf[n] = 0;
    p = buf;
    while (*p) {
        char *line = p, *eq;
        while (*p && *p != '\n')
            p++;
        if (*p)
            *p++ = 0;
        if (line[0] && line[strlen(line) - 1] == '\r')
            line[strlen(line) - 1] = 0;
        eq = strchr(line, '=');
        if (!eq || line[0] == '#')
            continue;
        *eq = 0;
#define INT_KEY(k, field) if (!strcmp(line, k)) g_set.field = atoi(eq + 1);
        INT_KEY("color", color)
        INT_KEY("cases", cases)
        INT_KEY("reflections", reflections)
        INT_KEY("animated", animated)
        INT_KEY("ignore_the", ignore_the)
        INT_KEY("prefer_retroarch", prefer_retroarch)
        INT_KEY("show_info", show_info)
        INT_KEY("tab", tab)
        INT_KEY("background", background)
        INT_KEY("sfx_style", sfx_style)
        INT_KEY("sfx_volume", sfx_volume)
        INT_KEY("music", music)
        INT_KEY("music_volume", music_volume)
        INT_KEY("homebrew_look", homebrew_look)
        INT_KEY("show_found", show_found)
        INT_KEY("show_fps", show_fps)
        INT_KEY("tip_shown", tip_shown)
        for (i = 0; i < TAB_COUNT; i++)
            if (!strcmp(line, last_keys[i]))
                strncpy(g_set.last[i], eq + 1, sizeof(g_set.last[i]) - 1);
    }
    free(buf);
    if (g_set.color < 0 || g_set.color >= NUM_COLORS)
        g_set.color = 0;
    if (g_set.tab < 0 || g_set.tab >= TAB_COUNT)
        g_set.tab = 0;
}

void settings_save(void)
{
    char path[300], *buf;
    int n = 0, i;
    SceUID fd;
    buf = malloc(8192);
    n += sprintf(buf + n, "# Cover Flow PSP settings\n");
    n += sprintf(buf + n, "color=%d\ncases=%d\nreflections=%d\nanimated=%d\nignore_the=%d\nprefer_retroarch=%d\nshow_info=%d\ntab=%d\n",
                 g_set.color, g_set.cases, g_set.reflections, g_set.animated, g_set.ignore_the,
                 g_set.prefer_retroarch, g_set.show_info, g_set.tab);
    n += sprintf(buf + n, "background=%d\nsfx_style=%d\nsfx_volume=%d\nmusic=%d\nmusic_volume=%d\n",
                 g_set.background, g_set.sfx_style, g_set.sfx_volume, g_set.music, g_set.music_volume);
    n += sprintf(buf + n, "homebrew_look=%d\nshow_found=%d\nshow_fps=%d\ntip_shown=%d\n", g_set.homebrew_look,
                 g_set.show_found, g_set.show_fps, g_set.tip_shown);
    for (i = 0; i < TAB_COUNT; i++)
        n += sprintf(buf + n, "%s=%s\n", last_keys[i], g_set.last[i]);
    snprintf(path, sizeof(path), "%s/settings.ini", g_app_dir);
    fd = sceIoOpen(path, PSP_O_WRONLY | PSP_O_CREAT | PSP_O_TRUNC, 0777);
    if (fd >= 0) {
        sceIoWrite(fd, buf, n);
        sceIoClose(fd);
    }
    free(buf);
}
