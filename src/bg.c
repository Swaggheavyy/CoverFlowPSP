/* Cover Flow PSP - backgrounds.
 * Stage, Aqua, Aurora and Space are pictures of brightness (data/ui/bg_*.bin) shown
 * through a 256-colour ramp made from the UI colour; Waves and Plain are drawn live;
 * your own .png / .jpg files in data/backgrounds are shown as they are. */
#include "bg.h"
#include "gfx.h"
#include "sprites.h"
#include <png.h>
#include <stdio.h>
#include <jpeglib.h>
#include <setjmp.h>

#define MAX_CUSTOM 24

static const char *builtin_names[BG_BUILTIN] = {"Stage", "Waves", "Aqua", "Aurora", "Space", "Plain"};
static const char *builtin_files[BG_BUILTIN] = {"stage", NULL, "aqua", "aurora", "space", NULL};

static char g_custom_path[MAX_CUSTOM][160];
static char g_custom_name[MAX_CUSTOM][40];
static int g_custom_count;

static int g_sel = -1;
static Tex g_tex;                  /* T8 brightness, or a 565 picture */
static u8 *g_t8;                   /* 512 x 512 */
static u16 *g_565;                 /* 512 x 512 */
static u32 __attribute__((aligned(16))) g_clut[256];
static u32 g_ui = 0xFFFF7828;
static int g_horizon = 150;
static int g_have_tex;

/* ------------------------------------------------------------------ files */

static int cmp_name(const void *a, const void *b) { return strcasecmp((const char *)a, (const char *)b); }

int bg_init(void)
{
    char dir[300];
    SceUID d;
    SceIoDirent ent;
    int i;
    g_t8 = gfx_alloc_tex(512 * 512);
    snprintf(dir, sizeof(dir), "%s/data/backgrounds", g_app_dir);
    sceIoMkdir(dir, 0777);
    d = sceIoDopen(dir);
    g_custom_count = 0;
    if (d >= 0) {
        memset(&ent, 0, sizeof(ent));
        while (sceIoDread(d, &ent) > 0 && g_custom_count < MAX_CUSTOM) {
            const char *x = strrchr(ent.d_name, '.');
            if (x && (!strcasecmp(x, ".png") || !strcasecmp(x, ".jpg") || !strcasecmp(x, ".jpeg")))
                snprintf(g_custom_path[g_custom_count++], sizeof(g_custom_path[0]), "%s/%s", dir, ent.d_name);
            memset(&ent, 0, sizeof(ent));
        }
        sceIoDclose(d);
    }
    qsort(g_custom_path, g_custom_count, sizeof(g_custom_path[0]), cmp_name);
    for (i = 0; i < g_custom_count; i++) {
        const char *n = strrchr(g_custom_path[i], '/') + 1, *dot = strrchr(n, '.');
        int len = dot - n;
        if (len > (int)sizeof(g_custom_name[0]) - 1)
            len = sizeof(g_custom_name[0]) - 1;
        memcpy(g_custom_name[i], n, len);
        g_custom_name[i][len] = 0;
    }
    log_printf("backgrounds: %d of your own", g_custom_count);
    return g_custom_count;
}

int bg_count(void) { return BG_BUILTIN + g_custom_count; }

const char *bg_name(int i)
{
    if (i < BG_BUILTIN)
        return builtin_names[i];
    i -= BG_BUILTIN;
    return i < g_custom_count ? g_custom_name[i] : "";
}

static int load_t8(const char *name)
{
    char path[300];
    unsigned char h[12];
    SceUID fd;
    int w, hh;
    snprintf(path, sizeof(path), "%s/data/ui/bg_%s.bin", g_app_dir, name);
    fd = sceIoOpen(path, PSP_O_RDONLY, 0);
    if (fd < 0)
        return -1;
    sceIoRead(fd, h, 12);
    w = h[4] | h[5] << 8;
    hh = h[6] | h[7] << 8;
    g_horizon = h[10] | h[11] << 8;
    if (w != 512 || hh > 512) {
        sceIoClose(fd);
        return -2;
    }
    sceIoRead(fd, g_t8, w * hh);
    sceIoClose(fd);
    gfx_flush(g_t8, 512 * 512);
    g_tex.data = g_t8;
    g_tex.w = 512;
    g_tex.h = 512;
    g_tex.tbw = 512;
    g_tex.psm = GU_PSM_T8;
    g_tex.clut = g_clut;
    return 0;
}

/* scales an RGB picture to fill 480 x 272 (cropping the overflow) into the 565 texture */
static void fill_565(const u8 *rgb, int w, int h)
{
    float s = fmaxf(480.0f / w, 272.0f / h);
    float ox = (w * s - 480) * 0.5f, oy = (h * s - 272) * 0.5f;
    int x, y;
    if (!g_565)
        g_565 = gfx_alloc_tex(512 * 512 * 2);
    for (y = 0; y < 272; y++) {
        int sy = (int)((y + oy) / s);
        if (sy >= h)
            sy = h - 1;
        for (x = 0; x < 480; x++) {
            int sx = (int)((x + ox) / s);
            const u8 *p;
            if (sx >= w)
                sx = w - 1;
            p = rgb + (sy * w + sx) * 3;
            g_565[y * 512 + x] = (p[0] >> 3) | ((p[1] >> 2) << 5) | ((p[2] >> 3) << 11);
        }
        for (; x < 512; x++)
            g_565[y * 512 + x] = g_565[y * 512 + 479];
    }
    gfx_flush(g_565, 512 * 512 * 2);
    g_tex.data = g_565;
    g_tex.w = 512;
    g_tex.h = 512;
    g_tex.tbw = 512;
    g_tex.psm = GU_PSM_5650;
    g_tex.clut = NULL;
    g_horizon = 150;
}

static int load_png(const char *path)
{
    png_image img;
    u8 *buf;
    memset(&img, 0, sizeof(img));
    img.version = PNG_IMAGE_VERSION;
    if (!png_image_begin_read_from_file(&img, path))
        return -1;
    if (img.width > 2048 || img.height > 2048) {
        png_image_free(&img);
        return -2;
    }
    img.format = PNG_FORMAT_RGB;
    buf = malloc(PNG_IMAGE_SIZE(img));
    if (!buf) {
        png_image_free(&img);
        return -3;
    }
    if (!png_image_finish_read(&img, NULL, buf, 0, NULL)) {
        free(buf);
        return -4;
    }
    fill_565(buf, img.width, img.height);
    free(buf);
    return 0;
}

typedef struct {
    struct jpeg_error_mgr pub;
    jmp_buf jump;
} JErr;

static void jpeg_fail(j_common_ptr c) { longjmp(((JErr *)c->err)->jump, 1); }

static int load_jpg(const char *path)
{
    struct jpeg_decompress_struct ci;
    JErr err;
    FILE *f = fopen(path, "rb");
    u8 *buf = NULL;
    int row = 0, w, h;
    if (!f)
        return -1;
    ci.err = jpeg_std_error(&err.pub);
    err.pub.error_exit = jpeg_fail;
    if (setjmp(err.jump)) {
        jpeg_destroy_decompress(&ci);
        fclose(f);
        free(buf);
        return -2;
    }
    jpeg_create_decompress(&ci);
    jpeg_stdio_src(&ci, f);
    jpeg_read_header(&ci, TRUE);
    ci.out_color_space = JCS_RGB;
    /* decode at a fraction of the size when the picture is big: faster, less memory */
    ci.scale_num = 1;
    ci.scale_denom = 1;
    while (ci.scale_denom < 8 && (int)ci.image_width / (int)(ci.scale_denom * 2) >= 480 &&
           (int)ci.image_height / (int)(ci.scale_denom * 2) >= 272)
        ci.scale_denom *= 2;
    jpeg_start_decompress(&ci);
    w = ci.output_width;
    h = ci.output_height;
    buf = malloc(w * h * 3);
    while (ci.output_scanline < ci.output_height) {
        u8 *rows[1] = {buf + row * w * 3};
        row += jpeg_read_scanlines(&ci, rows, 1);
    }
    jpeg_finish_decompress(&ci);
    jpeg_destroy_decompress(&ci);
    fclose(f);
    fill_565(buf, w, h);
    free(buf);
    return 0;
}

void bg_select(int i)
{
    int r = 0;
    if (i < 0 || i >= bg_count())
        i = 0;
    if (i == g_sel)
        return;
    g_sel = i;
    g_have_tex = 0;
    g_horizon = 150;
    if (i < BG_BUILTIN) {
        if (builtin_files[i])
            g_have_tex = load_t8(builtin_files[i]) == 0;
    } else {
        const char *p = g_custom_path[i - BG_BUILTIN];
        const char *x = strrchr(p, '.');
        r = !strcasecmp(x, ".png") ? load_png(p) : load_jpg(p);
        g_have_tex = r == 0;
        if (r)
            log_printf("background %s failed (%d)", p, r);
    }
    gfx_unbind();
}

void bg_set_color(u32 c)
{
    int i;
    float cr = (c & 255) / 255.0f, cg = ((c >> 8) & 255) / 255.0f, cb = ((c >> 16) & 255) / 255.0f;
    const float k = 180.0f / 255.0f;
    for (i = 0; i < 256; i++) {
        float g = i / 255.0f, r, gg, b;
        if (g < k) {
            r = cr * g / k;
            gg = cg * g / k;
            b = cb * g / k;
        } else {
            float t = (g - k) / (1 - k);
            r = cr + (1 - cr) * t;
            gg = cg + (1 - cg) * t;
            b = cb + (1 - cb) * t;
        }
        g_clut[i] = RGBA((int)(r * 255), (int)(gg * 255), (int)(b * 255), 255);
    }
    gfx_flush(g_clut, sizeof(g_clut));
    gfx_unbind();
    g_ui = c;
}

/* ------------------------------------------------------------------ drawing */

static float frand(void) { return (rand() & 0xFFFF) / 65535.0f; }

static void draw_picture(void)
{
    int i;
    Vtx *v;
    gfx_bind(&g_tex, 1);
    v = gfx_verts(16);
    for (i = 0; i < 8; i++) {          /* 64-pixel strips: kinder to the texture cache */
        float x0 = i * 64, x1 = x0 + 64 > SCR_W ? SCR_W : x0 + 64;
        v[i * 2] = (Vtx){x0, 0, 0xFFFFFFFF, x0, 0, 0};
        v[i * 2 + 1] = (Vtx){x1, SCR_H, 0xFFFFFFFF, x1, SCR_H, 0};
    }
    sceGuDrawArray(GU_SPRITES, VTX_2D, 16, 0, v);
}

/* a soft band of light across the screen, waving */
static void wave_band(float t, float y0, float amp, float k, float speed, float thick, float ph, u32 col, int a)
{
    const unsigned short *r = sprite_rects[SPR_WHITE];
    const int N = 33;
    float u = r[0] + 4, vv = r[1] + 4;
    Vtx *v = gfx_verts(N * 4);
    int i;
    gfx_bind(&g_sprites, 1);
    for (i = 0; i < N; i++) {
        float x = i * (SCR_W / (float)(N - 1));
        float y = y0 + amp * sinf(k * x + speed * t + ph) + amp * 0.45f * sinf(k * 2.3f * x - speed * 0.6f * t + ph * 1.7f);
        float th = thick * (0.65f + 0.35f * sinf(k * 1.4f * x + speed * 0.8f * t + ph));
        /* upper half: clear -> bright; lower half: bright -> clear */
        v[i * 2] = (Vtx){u, vv, WITH_ALPHA(col, 0), x, y - th, 0};
        v[i * 2 + 1] = (Vtx){u, vv, WITH_ALPHA(col, a), x, y, 0};
        v[N * 2 + i * 2] = (Vtx){u, vv, WITH_ALPHA(col, a), x, y, 0};
        v[N * 2 + i * 2 + 1] = (Vtx){u, vv, WITH_ALPHA(col, 0), x, y + th * 1.6f, 0};
    }
    sceGuDrawArray(GU_TRIANGLE_STRIP, VTX_2D, N * 2, 0, v);
    sceGuDrawArray(GU_TRIANGLE_STRIP, VTX_2D, N * 2, 0, v + N * 2);
}

/* an aurora curtain: bright along its lower edge, fading up */
static void curtain(float t, float base, float height, float ph, u32 col, int a)
{
    const unsigned short *r = sprite_rects[SPR_WHITE];
    const int N = 41;
    float u = r[0] + 4, vv = r[1] + 4;
    Vtx *v = gfx_verts(N * 2);
    int i;
    gfx_bind(&g_sprites, 1);
    for (i = 0; i < N; i++) {
        float x = i * (SCR_W / (float)(N - 1));
        float y = base + 14 * sinf(x * 0.012f + t * 0.25f + ph) + 6 * sinf(x * 0.031f - t * 0.4f + ph * 2);
        float h = height * (0.6f + 0.4f * sinf(x * 0.02f + t * 0.3f + ph * 3));
        float k = 0.55f + 0.45f * sinf(x * 0.017f - t * 0.5f + ph);
        v[i * 2] = (Vtx){u, vv, WITH_ALPHA(col, 0), x, y - h, 0};
        v[i * 2 + 1] = (Vtx){u, vv, WITH_ALPHA(col, (int)(a * k)), x, y, 0};
    }
    sceGuDrawArray(GU_TRIANGLE_STRIP, VTX_2D, N * 2, 0, v);
}

#define NPART 48
static struct {
    float x, y, vx, vy, size, phase, speed;
} g_p[NPART];
static int g_p_kind = -1;

static void particles_reset(int kind)
{
    int i;
    for (i = 0; i < NPART; i++) {
        g_p[i].x = frand() * SCR_W;
        g_p[i].y = frand() * SCR_H;
        g_p[i].size = 2 + frand() * 7;
        g_p[i].phase = frand() * 6.28f;
        g_p[i].speed = 0.6f + frand() * 1.6f;
        g_p[i].vx = (frand() - 0.5f) * 4;
        g_p[i].vy = -(3 + g_p[i].size * 1.6f) * (0.5f + frand());
        if (kind == BG_AQUA)
            g_p[i].vy = -(10 + g_p[i].size * 3) * (0.6f + frand() * 0.6f);
        if (kind == BG_SPACE) {
            g_p[i].vx = -(1.5f + g_p[i].size * 1.2f);
            g_p[i].vy = 0;
        }
    }
    g_p_kind = kind;
}

static void sparks(float dt, float t, u32 col, int max_a)
{
    int i;
    for (i = 0; i < NPART; i++) {
        float tw, a;
        g_p[i].y += g_p[i].vy * dt;
        g_p[i].x += (g_p[i].vx + sinf(t * 0.5f + g_p[i].phase) * 3) * dt;
        if (g_p[i].y < -10) {
            g_p[i].y = SCR_H + 10;
            g_p[i].x = frand() * SCR_W;
        }
        tw = 0.5f + 0.5f * sinf(t * g_p[i].speed * 2 + g_p[i].phase);
        a = (0.25f + 0.75f * tw) * (g_p[i].size < 4 ? max_a : max_a * 0.45f);
        spr(g_p[i].size < 4 ? SPR_SPARK : SPR_DOT, g_p[i].x, g_p[i].y, g_p[i].size * 2, g_p[i].size * 2,
            WITH_ALPHA(col, (int)a));
    }
}

void bg_draw(float dt, float t, int animated)
{
    int kind = g_sel < BG_BUILTIN ? g_sel : -1, i;
    u32 soft = color_mix(g_ui, 0xFFFFFF, 0.35f);
    if (kind != g_p_kind)
        particles_reset(kind);

    if (kind == BG_WAVES || kind == BG_PLAIN || !g_have_tex) {
        rect_grad_v(0, 0, SCR_W, g_horizon, color_scale(g_ui, 0.10f) | 0xFF000000, color_scale(g_ui, 0.32f) | 0xFF000000);
        rect_grad_v(0, g_horizon, SCR_W, SCR_H - g_horizon, color_scale(g_ui, 0.16f) | 0xFF000000, 0xFF000000);
    } else {
        draw_picture();
    }
    if (kind < 0) {
        /* your picture: darken the top and bottom so the text stays readable */
        rect_grad_v(0, 0, SCR_W, 70, RGBA(0, 0, 0, 150), RGBA(0, 0, 0, 0));
        rect_grad_v(0, SCR_H - 110, SCR_W, 110, RGBA(0, 0, 0, 0), RGBA(0, 0, 0, 190));
        return;
    }

    gfx_blend_add();
    switch (kind) {
    case BG_STAGE: {
        float pulse = 0.5f + 0.5f * sinf(t * 1.3f);
        spr(SPR_GLOWLINE, 0, g_horizon - 8, SCR_W, 16, WITH_ALPHA(g_ui, (int)(40 + 50 * pulse)));
        spr(SPR_GLOWLINE, 60, g_horizon - 3, SCR_W - 120, 6, WITH_ALPHA(0xFFFFFF, (int)(30 + 40 * pulse)));
        if (animated) {
            static const struct { int id; float x, y, s, ph; } shapes[] = {
                {SPR_GLASS_TRIANGLE, 52, 70, 42, 0.0f}, {SPR_GLASS_CIRCLE, 112, 32, 30, 1.7f},
                {SPR_GLASS_CROSS, 430, 64, 38, 3.1f}, {SPR_GLASS_SQUARE, 372, 30, 28, 4.4f},
            };
            for (i = 0; i < 4; i++) {
                float bob = sinf(t * 0.7f + shapes[i].ph) * 5;
                float rot = sinf(t * 0.35f + shapes[i].ph) * 0.35f;
                spr_rot(shapes[i].id, shapes[i].x, shapes[i].y + bob, shapes[i].s, shapes[i].s, rot,
                        WITH_ALPHA(color_mix(g_ui, 0xFFFFFF, 0.25f), 120));
            }
            sparks(dt, t, soft, 160);
        }
        break;
    }
    case BG_WAVES: {
        float tt = animated ? t : 0;
        spr(SPR_GLOWLINE, 0, g_horizon - 6, SCR_W, 12, WITH_ALPHA(g_ui, 60));
        wave_band(tt, 96, 16, 0.010f, 0.35f, 26, 0.0f, soft, 110);
        wave_band(tt, 112, 22, 0.007f, -0.25f, 34, 2.1f, g_ui, 120);
        wave_band(tt, 126, 12, 0.013f, 0.45f, 14, 4.2f, 0xFFFFFF, 80);
        wave_band(tt, 140, 18, 0.009f, 0.2f, 20, 1.3f, soft, 70);
        /* and the crisp lines through them, like the XMB's wave */
        wave_band(tt, 104, 18, 0.0085f, 0.3f, 1.6f, 0.7f, 0xFFFFFF, 150);
        wave_band(tt, 121, 14, 0.011f, -0.32f, 1.4f, 3.3f, soft, 140);
        if (animated)
            sparks(dt, t, soft, 90);
        break;
    }
    case BG_AQUA:
        if (animated) {
            for (i = 0; i < 6; i++) {          /* light shafts swaying from the surface */
                float x = 50 + i * 76 + sinf(t * 0.3f + i * 1.3f) * 22;
                float a = 30 + 25 * sinf(t * 0.5f + i * 2.1f);
                spr_rot(SPR_SHAFT, x, 80, 26 + (i % 3) * 10, 190, sinf(t * 0.2f + i) * 0.18f + (x - 240) * -0.0008f,
                        WITH_ALPHA(soft, (int)a));
            }
            for (i = 0; i < 22; i++) {         /* bubbles */
                g_p[i].y += g_p[i].vy * dt;
                g_p[i].x += sinf(t * 2 + g_p[i].phase) * 8 * dt;
                if (g_p[i].y < -10) {
                    g_p[i].y = SCR_H + 10;
                    g_p[i].x = frand() * SCR_W;
                }
                spr(SPR_RING, g_p[i].x, g_p[i].y, g_p[i].size * 1.4f, g_p[i].size * 1.4f, WITH_ALPHA(soft, 110));
            }
        }
        break;
    case BG_AURORA: {
        float tt = animated ? t : 0;
        curtain(tt, 96, 85, 0.0f, color_mix(g_ui, RGBA(80, 255, 170, 255), 0.5f), 170);
        curtain(tt, 80, 65, 2.0f, soft, 130);
        curtain(tt, 108, 50, 4.0f, g_ui, 120);
        if (animated)
            for (i = 0; i < 18; i++) {         /* a few stars twinkle */
                float a = 0.5f + 0.5f * sinf(t * g_p[i].speed * 1.7f + g_p[i].phase);
                spr(SPR_SPARK, fmodf(g_p[i].x, SCR_W), fmodf(g_p[i].y, 120), 6, 6, WITH_ALPHA(0xFFFFFF, (int)(120 * a)));
            }
        break;
    }
    case BG_SPACE:
        if (animated)
            for (i = 0; i < NPART; i++) {      /* stars drifting past, the near ones faster */
                g_p[i].x += g_p[i].vx * dt;
                if (g_p[i].x < -6) {
                    g_p[i].x = SCR_W + 6;
                    g_p[i].y = frand() * SCR_H;
                }
                spr(g_p[i].size < 6 ? SPR_SPARK : SPR_DOT, g_p[i].x, g_p[i].y, g_p[i].size * 1.2f, g_p[i].size * 1.2f,
                    WITH_ALPHA(soft, (int)(60 + g_p[i].size * 12)));
            }
        break;
    case BG_PLAIN:
        spr(SPR_GLOWLINE, 0, g_horizon - 6, SCR_W, 12, WITH_ALPHA(g_ui, 50));
        break;
    }
    gfx_blend_normal();
}
