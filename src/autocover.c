/* Cover Flow PSP - covers made on the PSP from a game's own ICON0 / PIC1 and its title */
#include "autocover.h"
#include "gameinfo.h"
#include "font.h"
#include <png.h>

static u32 path_hash(const char *s)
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

static void cover_name(const Game *g, char *rel, int n)
{
    snprintf(rel, n, "auto/%08x.cvr", (unsigned)path_hash(g->path));
}

int autocover_find(Game *g)
{
    char rel[24], path[320];
    SceIoStat st;
    cover_name(g, rel, sizeof(rel));
    snprintf(path, sizeof(path), "%s/data/covers/%s", g_app_dir, rel);
    if (sceIoGetstat(path, &st) < 0)
        return 0;
    strcpy(g->cover, rel);
    g->xmbart = 1;
    return 1;
}

/* PNG bytes -> RGBA (malloc'd) */
static u8 *decode_png(const u8 *buf, int len, int *w, int *h)
{
    png_image img;
    u8 *out;
    memset(&img, 0, sizeof(img));
    img.version = PNG_IMAGE_VERSION;
    if (!buf || !png_image_begin_read_from_memory(&img, buf, len))
        return NULL;
    if (img.width > 1024 || img.height > 1024) {
        png_image_free(&img);
        return NULL;
    }
    img.format = PNG_FORMAT_RGBA;
    out = malloc(PNG_IMAGE_SIZE(img));
    if (!out || !png_image_finish_read(&img, NULL, out, 0, NULL)) {
        free(out);
        return NULL;
    }
    *w = img.width;
    *h = img.height;
    return out;
}

/* bilinear sample of an RGBA picture at (fx, fy) in its pixels */
static void sample(const u8 *src, int sw, int sh, float fx, float fy, float *out)
{
    int x0 = (int)fx, y0 = (int)fy, x1, y1, c;
    float tx, ty;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x0 > sw - 1) x0 = sw - 1;
    if (y0 > sh - 1) y0 = sh - 1;
    x1 = x0 + 1 < sw ? x0 + 1 : x0;
    y1 = y0 + 1 < sh ? y0 + 1 : y0;
    tx = clampf(fx - x0, 0, 1);
    ty = clampf(fy - y0, 0, 1);
    for (c = 0; c < 4; c++) {
        float a = src[(y0 * sw + x0) * 4 + c], b = src[(y0 * sw + x1) * 4 + c];
        float d = src[(y1 * sw + x0) * 4 + c], e = src[(y1 * sw + x1) * 4 + c];
        out[c] = (a + (b - a) * tx) * (1 - ty) + (d + (e - d) * tx) * ty;
    }
}

/* draws an RGBA picture into the RGB canvas at x, y scaled to dw x dh (alpha-blended) */
static void blit(u8 *rgb, int W, int H, const u8 *src, int sw, int sh, float x, float y, float dw, float dh, float shade)
{
    int px, py;
    for (py = (int)y; py < (int)(y + dh); py++) {
        if (py < 0 || py >= H)
            continue;
        for (px = (int)x; px < (int)(x + dw); px++) {
            float s[4], a;
            u8 *p;
            if (px < 0 || px >= W)
                continue;
            /* average 2x2 samples: these are downscaled a lot */
            {
                float s2[4], fx = (px - x + 0.25f) * sw / dw, fy = (py - y + 0.25f) * sh / dh;
                float ox = 0.5f * sw / dw, oy = 0.5f * sh / dh;
                int c;
                sample(src, sw, sh, fx, fy, s);
                sample(src, sw, sh, fx + ox, fy + oy, s2);
                for (c = 0; c < 4; c++)
                    s[c] = (s[c] + s2[c]) * 0.5f;
            }
            a = s[3] / 255.0f;
            p = rgb + (py * W + px) * 3;
            p[0] = (u8)(p[0] + (s[0] * shade - p[0]) * a);
            p[1] = (u8)(p[1] + (s[1] * shade - p[1]) * a);
            p[2] = (u8)(p[2] + (s[2] * shade - p[2]) * a);
        }
    }
}

/* splits the title into lines that fit; returns the count */
static int wrap_lines(int font, const char *s, float max_w, char lines[][64], int max_lines)
{
    int n = 0;
    char word[64];
    lines[0][0] = 0;
    while (*s && n < max_lines) {
        int k = 0;
        char test[130];
        while (*s == ' ')
            s++;
        while (*s && *s != ' ' && k < 62)
            word[k++] = *s++;
        word[k] = 0;
        if (!k)
            break;
        snprintf(test, sizeof(test), "%s%s%s", lines[n], lines[n][0] ? " " : "", word);
        if (text_width(font, test) <= max_w || !lines[n][0]) {
            strncpy(lines[n], test, 63);
            lines[n][63] = 0;
        } else {
            if (++n >= max_lines)
                break;
            strncpy(lines[n], word, 63);
            lines[n][63] = 0;
        }
    }
    if (n < max_lines && lines[n][0])
        n++;
    return n;
}

/* disc (128 x 128, may be NULL): a UMD label for homebrew, stored beside the cover at x 128 */
static int write_cvr(const char *path, const u8 *rgb, int W, int H, const u8 *disc)
{
    int tw = disc ? 256 : 128, th = H <= 128 ? 128 : 256, x, y;
    u16 *px = malloc(tw * th * 2);
    u8 head[20];
    u32 side, sr = 0, sg = 0, sb = 0;
    SceUID fd;
    if (!px)
        return -1;
    for (y = 0; y < th; y++) {
        const u8 *row = rgb + (y < H ? y : H - 1) * W * 3;
        for (x = 0; x < tw; x++) {
            const u8 *p = x < 128 ? row + (x < W ? x : W - 1) * 3
                                  : disc + ((y < 128 ? y : 127) * 128 + (x - 128)) * 3;
            px[y * tw + x] = (p[0] >> 3) | ((p[1] >> 2) << 5) | ((p[2] >> 3) << 11);
        }
    }
    for (y = 0; y < H; y++)
        for (x = 0; x < 8; x++) {
            const u8 *p = rgb + (y * W + x) * 3;
            sr += p[0];
            sg += p[1];
            sb += p[2];
        }
    side = 0xFF000000 | ((sb * 8 / 10 / (H * 8)) << 16) | ((sg * 8 / 10 / (H * 8)) << 8) | (sr * 8 / 10 / (H * 8));
    memcpy(head, "CVR1", 4);
    head[4] = tw; head[5] = tw >> 8;
    head[6] = th; head[7] = th >> 8;
    head[8] = W; head[9] = W >> 8;
    head[10] = H; head[11] = H >> 8;
    memcpy(head + 12, &side, 4);
    memset(head + 16, 0, 4);
    head[16] = disc ? 1 : 0;
    fd = sceIoOpen(path, PSP_O_WRONLY | PSP_O_CREAT | PSP_O_TRUNC, 0777);
    if (fd < 0) {
        free(px);
        return -2;
    }
    sceIoWrite(fd, head, 20);
    sceIoWrite(fd, px, tw * th * 2);
    sceIoClose(fd);
    free(px);
    return 0;
}

int autocover_make(Game *g)
{
    char rel[24], path[320];
    u8 *icon_png = NULL, *pic_png = NULL, *icon = NULL, *pic = NULL, *rgb, *disc = NULL;
    int il = 0, pl = 0, iw = 0, ih = 0, pw = 0, ph = 0, psp_case = g->plat == PLAT_PSP;
    int W = 128, H = psp_case ? 222 : 128, top = psp_case ? 18 : 0, x, y, i, n;
    char lines[3][64];

    if (g->kind == KIND_ROM)
        return 0;                        /* cartridges have no pictures inside */
    if (g->kind == KIND_ISO) {
        iso_game_file(g->path, "ICON0.PNG", &icon_png, &il);
        if (iso_game_file(g->path, "PIC1.PNG", &pic_png, &pl) < 0)
            iso_game_file(g->path, "PIC0.PNG", &pic_png, &pl);
    } else {
        pbp_section(g->path, PBP_ICON0, &icon_png, &il);
        if (pbp_section(g->path, PBP_PIC1, &pic_png, &pl) < 0)
            pbp_section(g->path, PBP_PIC0, &pic_png, &pl);
    }
    icon = decode_png(icon_png, il, &iw, &ih);
    pic = decode_png(pic_png, pl, &pw, &ph);
    free(icon_png);
    free(pic_png);

    rgb = malloc(W * H * 3);
    if (!rgb) {
        free(icon);
        free(pic);
        return 0;
    }
    /* a dark blue gradient, then the game's background picture filling the case */
    for (y = 0; y < H; y++) {
        float t = (float)y / H;
        for (x = 0; x < W; x++) {
            u8 *p = rgb + (y * W + x) * 3;
            p[0] = (u8)(18 * (1 - t) + 4 * t);
            p[1] = (u8)(32 * (1 - t) + 6 * t);
            p[2] = (u8)(70 * (1 - t) + 14 * t);
        }
    }
    if (pic) {
        float s = fmaxf((float)W / pw, (float)(H - top) / ph), dw = pw * s, dh = ph * s;
        blit(rgb, W, H, pic, pw, ph, (W - dw) * 0.5f, top + (H - top - dh) * 0.5f, dw, dh, 1.0f);
        for (y = top; y < H; y++) {      /* darker towards the bottom, for the title */
            float k = 0.85f - 0.55f * (float)(y - top) / (H - top);
            for (x = 0; x < W; x++) {
                u8 *p = rgb + (y * W + x) * 3;
                p[0] = (u8)(p[0] * k);
                p[1] = (u8)(p[1] * k);
                p[2] = (u8)(p[2] * k);
            }
        }
    }
    if (psp_case) {                      /* the black band with "PSP" across the top */
        for (y = 0; y < top; y++)
            memset(rgb + y * W * 3, 9, W * 3);
        text_blit(FONT_BODY, rgb, W, H, 6, 1, "PSP", 240, 240, 240, 255);
    }
    if (icon) {
        float dw = psp_case ? W - 14 : W - 44, dh = dw * ih / iw;
        float ix = (W - dw) * 0.5f, iy = psp_case ? top + (H - top) * 0.2f : (H - dh) * 0.38f;
        for (y = (int)iy + 3; y < (int)(iy + dh) + 4 && y < H; y++)      /* a soft shadow */
            for (x = (int)ix + 3; x < (int)(ix + dw) + 3 && x < W; x++) {
                u8 *p = rgb + (y * W + x) * 3;
                p[0] = p[0] * 45 / 100;
                p[1] = p[1] * 45 / 100;
                p[2] = p[2] * 45 / 100;
            }
        blit(rgb, W, H, icon, iw, ih, ix, iy, dw, dh, 1.0f);
    }
    /* the title, bottom-aligned */
    {
        int font = psp_case ? FONT_BODY : FONT_SMALL, lh = text_height(font);
        n = wrap_lines(font, g->title, W - 12, lines, psp_case ? 3 : 2);
        for (i = 0; i < n; i++) {
            int ly = H - 8 - (n - i) * lh, lx = (int)((W - text_width(font, lines[i])) * 0.5f);
            text_blit(font, rgb, W, H, lx + 1, ly + 1, lines[i], 0, 0, 0, 170);
            text_blit(font, rgb, W, H, lx, ly, lines[i], 255, 255, 255, 255);
        }
    }
    /* a UMD disc label too (its picture round the ring, its logo below the centre) */
    if (psp_case && (disc = malloc(128 * 128 * 3)) != NULL) {     /* any PSP game can be shown as a UMD */
        for (y = 0; y < 128; y++)
            for (x = 0; x < 128; x++) {
                u8 *p = disc + (y * 128 + x) * 3;
                float t = y / 128.0f;
                p[0] = (u8)(24 * (1 - t) + 6 * t);
                p[1] = (u8)(44 * (1 - t) + 10 * t);
                p[2] = (u8)(96 * (1 - t) + 24 * t);
            }
        if (pic) {
            float s = fmaxf(128.0f / pw, 128.0f / ph), dw = pw * s, dh = ph * s;
            blit(disc, 128, 128, pic, pw, ph, (128 - dw) * 0.5f, (128 - dh) * 0.5f, dw, dh, 1.0f);
        }
        if (icon) {
            float dw = 64, dh = dw * ih / iw, ix = 32, iy = 128 * 0.70f;
            for (y = (int)iy + 2; y < (int)(iy + dh) + 3 && y < 128; y++)
                for (x = (int)ix + 2; x < (int)(ix + dw) + 2 && x < 128; x++) {
                    u8 *p = disc + (y * 128 + x) * 3;
                    p[0] = p[0] * 45 / 100;
                    p[1] = p[1] * 45 / 100;
                    p[2] = p[2] * 45 / 100;
                }
            blit(disc, 128, 128, icon, iw, ih, ix, iy, dw, dh, 1.0f);
        }
    }
    free(icon);
    free(pic);

    snprintf(path, sizeof(path), "%s/data/covers/auto", g_app_dir);
    sceIoMkdir(path, 0777);
    cover_name(g, rel, sizeof(rel));
    snprintf(path, sizeof(path), "%s/data/covers/%s", g_app_dir, rel);
    i = write_cvr(path, rgb, W, H, disc);
    free(rgb);
    free(disc);
    if (i < 0) {
        log_printf("autocover: can't write %s", path);
        return 0;
    }
    strcpy(g->cover, rel);
    g->xmbart = 1;
    log_printf("autocover: %s -> %s", g->title, rel);
    return 1;
}
