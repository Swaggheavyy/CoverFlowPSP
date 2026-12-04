/* Cover Flow PSP - bitmap text from data/ui/font.bin (Inter, SIL OFL 1.1) */
#include "font.h"
#include "gfx.h"

typedef struct {
    u16 x, y;
    u8 w, h;
    signed char ox, oy;   /* offset from the pen position on the baseline */
    u16 adv16;            /* advance * 16 */
} Glyph;

typedef struct {
    u8 px, line_h, ascent, pad;
    Glyph g[256];
} FontFace;

static FontFace g_faces[FONT_COUNT];
static Tex g_font_tex;
static u32 __attribute__((aligned(16))) g_font_clut[256];

int font_load(const char *path)
{
    SceUID fd = sceIoOpen(path, PSP_O_RDONLY, 0);
    unsigned char head[12];
    int aw, ah, n, i, c;
    if (fd < 0)
        return -1;
    sceIoRead(fd, head, 12);
    if (memcmp(head, "CFNT", 4) != 0) {
        sceIoClose(fd);
        return -2;
    }
    aw = head[4] | head[5] << 8;
    ah = head[6] | head[7] << 8;
    n = head[8];
    for (i = 0; i < n && i < FONT_COUNT; i++) {
        unsigned char fh[4];
        unsigned char gl[256][10];
        sceIoRead(fd, fh, 4);
        g_faces[i].px = fh[0];
        g_faces[i].line_h = fh[1];
        g_faces[i].ascent = fh[2];
        sceIoRead(fd, gl, sizeof(gl));
        for (c = 0; c < 256; c++) {
            Glyph *g = &g_faces[i].g[c];
            g->x = gl[c][0] | gl[c][1] << 8;
            g->y = gl[c][2] | gl[c][3] << 8;
            g->w = gl[c][4];
            g->h = gl[c][5];
            g->ox = (signed char)gl[c][6];
            g->oy = (signed char)gl[c][7];
            g->adv16 = gl[c][8] | gl[c][9] << 8;
        }
    }
    g_font_tex.data = gfx_alloc_tex(aw * ah);
    sceIoRead(fd, g_font_tex.data, aw * ah);
    sceIoClose(fd);
    gfx_flush(g_font_tex.data, aw * ah);
    for (i = 0; i < 256; i++)
        g_font_clut[i] = ((u32)i << 24) | 0x00FFFFFF;
    gfx_flush(g_font_clut, sizeof(g_font_clut));
    g_font_tex.w = aw;
    g_font_tex.h = ah;
    g_font_tex.tbw = aw;
    g_font_tex.psm = GU_PSM_T8;
    g_font_tex.clut = g_font_clut;
    return 0;
}

int text_height(int f) { return g_faces[f].line_h; }

float text_width(int f, const char *s)
{
    const FontFace *ff = &g_faces[f];
    float w = 0;
    for (; *s; s++)
        w += ff->g[(u8)*s].adv16 / 16.0f;
    return w;
}

float text_draw(int f, float x, float y, const char *s, u32 color)
{
    const FontFace *ff = &g_faces[f];
    int n = 0, len = strlen(s), i;
    float pen = x, base = y + ff->ascent;
    Vtx *v;
    if (!len || (color >> 24) == 0)
        return text_width(f, s);
    gfx_bind(&g_font_tex, 1);
    v = gfx_verts(len * 2);
    for (i = 0; i < len; i++) {
        const Glyph *g = &ff->g[(u8)s[i]];
        if (g->w) {
            /* snap to whole pixels: small text stays crisp */
            float gx = floorf(pen + g->ox + 0.5f), gy = floorf(base + g->oy + 0.5f);
            v[n].u = g->x;
            v[n].v = g->y;
            v[n].c = color;
            v[n].x = gx;
            v[n].y = gy;
            v[n].z = 0;
            v[n + 1].u = g->x + g->w;
            v[n + 1].v = g->y + g->h;
            v[n + 1].c = color;
            v[n + 1].x = gx + g->w;
            v[n + 1].y = gy + g->h;
            v[n + 1].z = 0;
            n += 2;
        }
        pen += g->adv16 / 16.0f;
    }
    if (n)
        sceGuDrawArray(GU_SPRITES, VTX_2D, n, 0, v);
    return pen - x;
}

void text_draw_center(int f, float cx, float y, const char *s, u32 color)
{
    text_draw(f, floorf(cx - text_width(f, s) * 0.5f), y, s, color);
}

void text_draw_right(int f, float rx, float y, const char *s, u32 color)
{
    text_draw(f, floorf(rx - text_width(f, s)), y, s, color);
}

static int fit_len(int f, const char *s, float max_w, int *cut)
{
    const FontFace *ff = &g_faces[f];
    float w = 0, dots = text_width(f, "...");
    int i, len = strlen(s), last_fit = 0;
    *cut = 0;
    if (text_width(f, s) <= max_w)
        return len;
    for (i = 0; i < len; i++) {
        w += ff->g[(u8)s[i]].adv16 / 16.0f;
        if (w + dots > max_w)
            break;
        last_fit = i + 1;
    }
    while (last_fit > 0 && s[last_fit - 1] == ' ')
        last_fit--;
    *cut = 1;
    return last_fit;
}

float text_draw_fit(int f, float x, float y, const char *s, float max_w, u32 color)
{
    char buf[256];
    int cut, n = fit_len(f, s, max_w, &cut);
    if (n > 250)
        n = 250;
    memcpy(buf, s, n);
    buf[n] = 0;
    if (cut)
        strcat(buf, "...");
    return text_draw(f, x, y, buf, color);
}

void text_draw_center_fit(int f, float cx, float y, const char *s, float max_w, u32 color)
{
    char buf[256];
    int cut, n = fit_len(f, s, max_w, &cut);
    if (n > 250)
        n = 250;
    memcpy(buf, s, n);
    buf[n] = 0;
    if (cut)
        strcat(buf, "...");
    text_draw_center(f, cx, y, buf, color);
}

int text_draw_wrap(int f, float x, float y, const char *s, float max_w, int max_lines, u32 color)
{
    char line[256];
    int lines = 0;
    while (*s && lines < max_lines) {
        int len = 0, last_space = -1;
        float w = 0;
        while (s[len]) {
            float cw = g_faces[f].g[(u8)s[len]].adv16 / 16.0f;
            if (w + cw > max_w && len > 0)
                break;
            if (s[len] == ' ')
                last_space = len;
            w += cw;
            len++;
        }
        if (s[len] && last_space > 0)
            len = last_space;
        if (lines == max_lines - 1 && s[len]) {
            text_draw_fit(f, x, y, s, max_w, color);
            return lines + 1;
        }
        if (len > 250)
            len = 250;
        memcpy(line, s, len);
        line[len] = 0;
        text_draw(f, x, y, line, color);
        s += len;
        while (*s == ' ')
            s++;
        y += g_faces[f].line_h;
        lines++;
    }
    return lines;
}

void text_blit(int f, u8 *rgb, int w, int h, int x, int y, const char *s, int r, int g, int b, int alpha)
{
    const FontFace *ff = &g_faces[f];
    const u8 *atlas = g_font_tex.data;
    float pen = x;
    int base = y + ff->ascent;
    if (!atlas)
        return;
    for (; *s; s++) {
        const Glyph *gl = &ff->g[(u8)*s];
        int gx = (int)floorf(pen + gl->ox + 0.5f), gy = base + gl->oy, i, j;
        for (j = 0; j < gl->h; j++) {
            int py = gy + j;
            if (py < 0 || py >= h)
                continue;
            for (i = 0; i < gl->w; i++) {
                int px = gx + i, a;
                u8 *p;
                if (px < 0 || px >= w)
                    continue;
                a = atlas[(gl->y + j) * g_font_tex.tbw + gl->x + i] * alpha / 255;
                if (!a)
                    continue;
                p = rgb + (py * w + px) * 3;
                p[0] += (r - p[0]) * a / 255;
                p[1] += (g - p[1]) * a / 255;
                p[2] += (b - p[2]) * a / 255;
            }
        }
        pen += gl->adv16 / 16.0f;
    }
}

Tex *font_texture(void) { return &g_font_tex; }

int text_glyphs(int f, const char *s, GlyphBox *out, int max)
{
    const FontFace *ff = &g_faces[f];
    float pen = 0;
    int n = 0;
    for (; *s && n < max; s++) {
        const Glyph *g = &ff->g[(u8)*s];
        if (g->w) {
            GlyphBox *b = &out[n++];
            b->x = pen + g->ox;
            b->y = ff->ascent + g->oy;
            b->w = g->w;
            b->h = g->h;
            b->u0 = (g->x + 0.5f) / g_font_tex.w;
            b->v0 = (g->y + 0.5f) / g_font_tex.h;
            b->u1 = (g->x + g->w - 0.5f) / g_font_tex.w;
            b->v1 = (g->y + g->h - 0.5f) / g_font_tex.h;
        }
        pen += g->adv16 / 16.0f;
    }
    return n;
}
