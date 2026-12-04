/* Cover Flow PSP - GU setup and 2D drawing helpers */
#include "gfx.h"
#include "sprites.h"
#include <malloc.h>

/* three 32-bit screens (triple buffering); the depth buffer the GE wants an address for
 * sits after them and is never written (no depth test: cases are drawn far to near) */
#define FB_BYTES 0x88000
#define FB0  ((void *)0x000000)
#define FB1  ((void *)0x088000)
#define FB2  ((void *)0x110000)
#define ZB   ((void *)0x198000)
#define VRAM_UNCACHED 0x44000000

static unsigned int __attribute__((aligned(64))) g_list[2][128 * 1024];
static int g_list_idx;
static void *const g_fb[3] = {FB0, FB1, FB2};
static int g_draw = 0, g_queued = 1, g_prev = 2;   /* drawing / last shown or queued / the one before */
static unsigned int g_queued_vcount;
static u32 *g_last_frame;
static const Tex *g_bound;
static float g_level = -1;      /* mipmap level in use */

Tex g_sprites;

u32 color_scale(u32 c, float k)
{
    int r = (int)((c & 255) * k), g = (int)(((c >> 8) & 255) * k), b = (int)(((c >> 16) & 255) * k);
    if (r > 255) r = 255;
    if (g > 255) g = 255;
    if (b > 255) b = 255;
    return (c & 0xFF000000) | (b << 16) | (g << 8) | r;
}

u32 color_mix(u32 a, u32 b, float t)
{
    u32 out = 0;
    int i;
    for (i = 0; i < 32; i += 8) {
        float va = (a >> i) & 255, vb = (b >> i) & 255;
        out |= ((u32)(va + (vb - va) * t) & 255) << i;
    }
    return out;
}

void gfx_init(void)
{
    sceGuInit();
    sceGuStart(GU_DIRECT, g_list[0]);
    sceGuDrawBuffer(GU_PSM_8888, FB0, BUF_W);
    sceGuDispBuffer(SCR_W, SCR_H, FB1, BUF_W);
    sceGuDepthBuffer(ZB, BUF_W);
    sceGuDepthMask(GU_TRUE);
    sceGuOffset(2048 - SCR_W / 2, 2048 - SCR_H / 2);
    sceGuViewport(2048, 2048, SCR_W, SCR_H);
    sceGuDepthRange(65535, 0);
    sceGuScissor(0, 0, SCR_W, SCR_H);
    sceGuEnable(GU_SCISSOR_TEST);
    sceGuDisable(GU_DEPTH_TEST);
    sceGuDisable(GU_CULL_FACE);
    sceGuShadeModel(GU_SMOOTH);
    sceGuEnable(GU_TEXTURE_2D);
    sceGuEnable(GU_BLEND);
    sceGuEnable(GU_CLIP_PLANES);
    sceGuBlendFunc(GU_ADD, GU_SRC_ALPHA, GU_ONE_MINUS_SRC_ALPHA, 0, 0);
    sceGuTexFunc(GU_TFX_MODULATE, GU_TCC_RGBA);
    sceGuTexWrap(GU_CLAMP, GU_CLAMP);
    sceGuTexScale(1.0f, 1.0f);
    sceGuTexOffset(0.0f, 0.0f);
    sceGuFinish();
    sceGuSync(0, 0);
    sceDisplayWaitVblankStart();
    sceGuDisplay(GU_TRUE);
    g_draw = 0;
    g_queued = 1;
    g_prev = 2;
}

void gfx_frame_begin(u32 clear)
{
    g_list_idx ^= 1;
    sceGuStart(GU_DIRECT, g_list[g_list_idx]);
    sceGuDrawBufferList(GU_PSM_8888, g_fb[g_draw], BUF_W);
    sceGuClearColor(clear);
    sceGuClear(GU_COLOR_BUFFER_BIT);
    g_bound = NULL;
    g_level = -1;
    gfx_tex_level(0);
}

/* Triple buffering. The finished screen is handed to the display for the next refresh,
 * and drawing goes straight on into the third buffer, so a frame that takes a little
 * over 1/60 s shows at the next refresh instead of waiting a whole extra one (which is
 * what halves the frame rate to 30 with two buffers). Never more than one new screen
 * per refresh, so it is still capped at 60 and never tears. */
void gfx_frame_end(int vsync)
{
    int next;
    (void)vsync;
    sceGuFinish();
    sceGuSync(0, 0);
    g_last_frame = (u32 *)(VRAM_UNCACHED + (u32)g_fb[g_draw]);
    /* the screen queued last time must have reached the display before another is queued:
     * then the buffer we draw into next (the one before it) is no longer on screen */
    if (sceDisplayGetVcount() == g_queued_vcount)
        sceDisplayWaitVblankStart();
    sceDisplaySetFrameBuf((void *)(0x04000000 + (u32)g_fb[g_draw]), BUF_W, PSP_DISPLAY_PIXEL_FORMAT_8888,
                          PSP_DISPLAY_SETBUF_NEXTFRAME);
    g_queued_vcount = sceDisplayGetVcount();
    next = g_prev;
    g_prev = g_queued;
    g_queued = g_draw;
    g_draw = next;
}

u32 *gfx_last_frame(void) { return g_last_frame; }

void gfx_unbind(void) { g_bound = NULL; }

void gfx_bind(const Tex *t, int linear)
{
    if (t == g_bound)
        return;
    if (t->psm == GU_PSM_T8 && t->clut) {
        sceGuClutMode(GU_PSM_8888, 0, 0xFF, 0);
        sceGuClutLoad(256 / 8, t->clut);
    }
    if (t->levels > 1) {
        int i;
        sceGuTexMode(t->psm, t->levels - 1, 0, 0);
        sceGuTexImage(0, t->w, t->h, t->tbw, t->data);
        for (i = 1; i < t->levels; i++)
            sceGuTexImage(i, t->w >> i, t->h >> i, t->tbw >> i, t->mip[i - 1]);
        sceGuTexFilter(GU_LINEAR_MIPMAP_NEAREST, GU_LINEAR);   /* one level per case: cheapest */
    } else {
        sceGuTexMode(t->psm, 0, 0, 0);
        sceGuTexImage(0, t->w, t->h, t->tbw, t->data);
        sceGuTexFilter(linear ? GU_LINEAR : GU_NEAREST, linear ? GU_LINEAR : GU_NEAREST);
    }
    sceGuTexFlush();
    g_bound = t;
}

void gfx_tex_level(float level)
{
    if (fabsf(level - g_level) < 0.04f)
        return;
    g_level = level;
    sceGuTexLevelMode(GU_TEXTURE_CONST, level);
}

Vtx *gfx_verts(int n) { return (Vtx *)sceGuGetMemory(n * sizeof(Vtx)); }

void gfx_blend_normal(void) { sceGuBlendFunc(GU_ADD, GU_SRC_ALPHA, GU_ONE_MINUS_SRC_ALPHA, 0, 0); }
void gfx_blend_add(void) { sceGuBlendFunc(GU_ADD, GU_SRC_ALPHA, GU_FIX, 0, 0xFFFFFFFF); }

void *gfx_alloc_tex(int bytes)
{
    void *p = memalign(16, bytes);
    if (p)
        memset(p, 0, bytes);
    return p;
}

void gfx_flush(const void *p, int bytes) { sceKernelDcacheWritebackRange(p, bytes); }

int gfx_load_sprites(const char *path)
{
    SceUID fd = sceIoOpen(path, PSP_O_RDONLY, 0);
    unsigned char head[8];
    int w, h;
    if (fd < 0)
        return -1;
    if (sceIoRead(fd, head, 8) != 8 || memcmp(head, "CFSP", 4) != 0) {
        sceIoClose(fd);
        return -2;
    }
    w = head[4] | head[5] << 8;
    h = head[6] | head[7] << 8;
    g_sprites.data = gfx_alloc_tex(w * h * 4);
    if (!g_sprites.data) {
        sceIoClose(fd);
        return -3;
    }
    sceIoRead(fd, g_sprites.data, w * h * 4);
    sceIoClose(fd);
    gfx_flush(g_sprites.data, w * h * 4);
    g_sprites.w = w;
    g_sprites.h = h;
    g_sprites.tbw = w;
    g_sprites.psm = GU_PSM_8888;
    g_sprites.clut = NULL;
    return 0;
}

void sprite_uv(int id, float *u0, float *v0, float *u1, float *v1)
{
    const unsigned short *r = sprite_rects[id];
    /* half-texel inset so bilinear filtering never reaches the neighbour */
    *u0 = (r[0] + 0.5f) / g_sprites.w;
    *v0 = (r[1] + 0.5f) / g_sprites.h;
    *u1 = (r[0] + r[2] - 0.5f) / g_sprites.w;
    *v1 = (r[1] + r[3] - 0.5f) / g_sprites.h;
}

/* 2D sprite from a sub-rectangle of an atlas entry; u/v are 0..1 within the sprite */
void spr_part(int id, float u0, float v0, float u1, float v1,
              float x, float y, float w, float h, u32 color)
{
    const unsigned short *r = sprite_rects[id];
    Vtx *v;
    if (w <= 0 || h <= 0 || (color >> 24) == 0)
        return;
    gfx_bind(&g_sprites, 1);
    v = gfx_verts(2);
    v[0].u = r[0] + u0 * r[2];
    v[0].v = r[1] + v0 * r[3];
    v[0].c = color;
    v[0].x = x;
    v[0].y = y;
    v[0].z = 0;
    v[1].u = r[0] + u1 * r[2];
    v[1].v = r[1] + v1 * r[3];
    v[1].c = color;
    v[1].x = x + w;
    v[1].y = y + h;
    v[1].z = 0;
    sceGuDrawArray(GU_SPRITES, VTX_2D, 2, 0, v);
}

void spr(int id, float x, float y, float w, float h, u32 color)
{
    spr_part(id, 0, 0, 1, 1, x, y, w, h, color);
}

void spr_rot(int id, float cx, float cy, float w, float h, float a, u32 color)
{
    const unsigned short *r = sprite_rects[id];
    float c = cosf(a), s = sinf(a);
    float hx = w * 0.5f, hy = h * 0.5f;
    static const float cs[4][2] = {{-1, -1}, {1, -1}, {-1, 1}, {1, 1}};
    Vtx *v;
    int i;
    gfx_bind(&g_sprites, 1);
    v = gfx_verts(4);
    for (i = 0; i < 4; i++) {
        float px = cs[i][0] * hx, py = cs[i][1] * hy;
        v[i].u = r[0] + (cs[i][0] > 0 ? r[2] : 0);
        v[i].v = r[1] + (cs[i][1] > 0 ? r[3] : 0);
        v[i].c = color;
        v[i].x = cx + px * c - py * s;
        v[i].y = cy + px * s + py * c;
        v[i].z = 0;
    }
    sceGuDrawArray(GU_TRIANGLE_STRIP, VTX_2D, 4, 0, v);
}

void rect(float x, float y, float w, float h, u32 color)
{
    spr_part(SPR_WHITE, 0.25f, 0.25f, 0.75f, 0.75f, x, y, w, h, color);
}

static void quad_grad(float x, float y, float w, float h, u32 c0, u32 c1, u32 c2, u32 c3)
{
    const unsigned short *r = sprite_rects[SPR_WHITE];
    float u = r[0] + 4, vv = r[1] + 4;
    Vtx *v;
    gfx_bind(&g_sprites, 1);
    v = gfx_verts(4);
    v[0] = (Vtx){u, vv, c0, x, y, 0};
    v[1] = (Vtx){u, vv, c1, x + w, y, 0};
    v[2] = (Vtx){u, vv, c2, x, y + h, 0};
    v[3] = (Vtx){u, vv, c3, x + w, y + h, 0};
    sceGuDrawArray(GU_TRIANGLE_STRIP, VTX_2D, 4, 0, v);
}

void rect_grad_v(float x, float y, float w, float h, u32 top, u32 bottom)
{
    quad_grad(x, y, w, h, top, top, bottom, bottom);
}

void rect_grad_h(float x, float y, float w, float h, u32 left, u32 right)
{
    quad_grad(x, y, w, h, left, right, left, right);
}

/* rounded pill from the 32x24 pill sprite: two caps and a stretched middle */
void pill(float x, float y, float w, float h, u32 color, int outline)
{
    int id = outline ? SPR_PILL_LINE : SPR_PILL;
    float cap = 12.0f * h / 24.0f;
    if (w < 2 * cap)
        w = 2 * cap;
    spr_part(id, 0, 0, 12.0f / 32, 1, x, y, cap, h, color);
    spr_part(id, 12.0f / 32, 0, 20.0f / 32, 1, x + cap, y, w - 2 * cap, h, color);
    spr_part(id, 20.0f / 32, 0, 1, 1, x + w - cap, y, cap, h, color);
}

/* rounded panel, 9-slice of the 32x32 panel sprite (10px corners) */
void panel(float x, float y, float w, float h, u32 color, int outline)
{
    int id = outline ? SPR_PANEL_LINE : SPR_PANEL;
    const float c = 10.0f, t = 10.0f / 32;
    float xs[4] = {x, x + c, x + w - c, x + w};
    float ys[4] = {y, y + c, y + h - c, y + h};
    float us[4] = {0, t, 1 - t, 1};
    int i, j;
    for (j = 0; j < 3; j++)
        for (i = 0; i < 3; i++)
            spr_part(id, us[i], us[j], us[i + 1], us[j + 1], xs[i], ys[j], xs[i + 1] - xs[i], ys[j + 1] - ys[j], color);
}
