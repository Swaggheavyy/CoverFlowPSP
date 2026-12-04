/* Cover Flow PSP - the 3D cover flow: cases, reflections, shadows */
#include "flow.h"
#include "gfx.h"
#include "covers.h"
#include "library.h"
#include "sprites.h"
#include "font.h"

#define RANGE 8                 /* cases drawn either side of the selection */
#define FOV   34.0f
static const ScePspFVector3 EYE = {0.0f, 1.30f, 6.75f};
static const ScePspFVector3 AT = {0.0f, 1.02f, 0.0f};

enum { CASE_PSP, CASE_JEWEL, CASE_BOX };

/* per case, set before drawing it: which mipmap of its cover to read, and whether the
 * plastic shine is worth drawing (it can't be seen on cases turned far to the side) */
static float g_lod;
static int g_sheen = 1;

static void bind_cover(const Tex *tx)
{
    gfx_bind(tx, 1);
    gfx_tex_level(g_lod);
}

static void cover_done(void) { gfx_tex_level(0); }

typedef struct {
    float gap, step, angle, back;
} Layout;

/* light comes from the front, a little above */
static const float LX = -0.15f, LY = 0.45f, LZ = 0.88f;

static float g_cx, g_cy, g_cw, g_ch;    /* selected case on screen */

/* ------------------------------------------------------------------ shapes */

static int case_kind(int plat)
{
    if (plat == PLAT_PSP)
        return CASE_PSP;
    if (plat == PLAT_PS1)
        return CASE_JEWEL;
    return CASE_BOX;
}

static void case_size(int plat, const CoverSlot *c, float *w, float *h, float *d)
{
    float aspect;
    switch (plat) {
    case PLAT_PSP:
        *h = 2.0f;
        *w = 2.0f * 0.5766f;
        *d = 0.17f;
        return;
    case PLAT_PS1:
        *h = 1.62f;
        *w = 1.62f * 1.136f;
        *d = 0.14f;
        return;
    case PLAT_NES:
        *h = 1.92f;
        aspect = 0.72f;
        *d = 0.34f;
        break;
    default:
        *h = 1.72f;
        aspect = 0.95f;
        *d = 0.30f;
        break;
    }
    if (c && c->img_h > 0)
        aspect = clampf((float)c->img_w / c->img_h, 0.55f, 1.45f);
    *w = *h * aspect;
}

static Layout tab_layout(int tab)
{
    float w, h, d, proj;
    Layout L;
    int plat = tab == TAB_PSP ? PLAT_PSP : tab == TAB_PS1 ? PLAT_PS1 : tab == TAB_NES ? PLAT_NES : PLAT_GBA;
    case_size(plat, NULL, &w, &h, &d);
    L.angle = 62.0f * M_PI / 180.0f;
    proj = w * cosf(L.angle) + d * sinf(L.angle);
    L.gap = w * 0.5f + 0.42f + proj * 0.5f;
    L.step = proj * 0.6f;
    L.back = 1.25f;
    return L;
}

/* ------------------------------------------------------------------ geometry */

typedef struct {
    float x, z, yaw, cosy, siny;
    float mirror;               /* 1, or -1 for the reflection */
} Xform;

static void xf_point(const Xform *t, float lx, float ly, float lz, float *ox, float *oy, float *oz)
{
    *ox = t->x + lx * t->cosy + lz * t->siny;
    *oy = ly * t->mirror;
    *oz = t->z - lx * t->siny + lz * t->cosy;
}

/* is a face with local normal (nx, 0/ny, nz) and centre c facing the eye? */
static int facing(const Xform *t, float nx, float ny, float nz, float cx, float cy, float cz, float *light)
{
    float wx = nx * t->cosy + nz * t->siny, wz = -nx * t->siny + nz * t->cosy, wy = ny * t->mirror;
    float px, py, pz, ex = EYE.x, ey = EYE.y, ez = EYE.z, dl;  /* geometry is already mirrored */
    xf_point(t, cx, cy, cz, &px, &py, &pz);
    if (wx * (ex - px) + wy * (ey - py) + wz * (ez - pz) <= 0)
        return 0;
    dl = wx * LX + wy * LY * t->mirror + wz * LZ;
    *light = 0.42f + 0.58f * clampf(dl, 0, 1);
    return 1;
}

/* a quad given by four local corners (TL, TR, BL, BR); y0f..y1f is the part of the
 * face's height to draw (0 = bottom, 1 = top) with alpha a_bottom..a_top */
typedef struct {
    float c[4][3];
    float u0, v0, u1, v1;
} Face;

static void draw_face(const Xform *t, const Face *f, u32 rgb, float a_bot, float a_top,
                      float y0f, float y1f)
{
    Vtx *v = gfx_verts(4);
    int i;
    for (i = 0; i < 4; i++) {
        int top = i < 2;
        /* corner i, but with its height moved into [y0f, y1f] of the face */
        float fy = top ? y1f : y0f;
        float lx = f->c[i][0], lz = f->c[i][2];
        float ybot = f->c[2][1], ytop = f->c[0][1];
        float ly = ybot + (ytop - ybot) * fy;
        float a = a_bot + (a_top - a_bot) * fy;
        float vtop = f->v0, vbot = f->v1;
        xf_point(t, lx, ly, lz, &v[i].x, &v[i].y, &v[i].z);
        v[i].u = (i & 1) ? f->u1 : f->u0;
        v[i].v = vbot + (vtop - vbot) * fy;
        v[i].c = WITH_ALPHA(rgb, (int)(a * 255));
    }
    sceGuDrawArray(GU_TRIANGLE_STRIP, VTX_3D, 4, 0, v);
}

static void set_face(Face *f, float x0, float y0, float z0, float x1, float y1, float z1,
                     float x2, float y2, float z2, float x3, float y3, float z3)
{
    f->c[0][0] = x0; f->c[0][1] = y0; f->c[0][2] = z0;
    f->c[1][0] = x1; f->c[1][1] = y1; f->c[1][2] = z1;
    f->c[2][0] = x2; f->c[2][1] = y2; f->c[2][2] = z2;
    f->c[3][0] = x3; f->c[3][1] = y3; f->c[3][2] = z3;
    f->u0 = f->v0 = 0;
    f->u1 = f->v1 = 1;
}

static void face_uv_sprite(Face *f, int spr_id)
{
    sprite_uv(spr_id, &f->u0, &f->v0, &f->u1, &f->v1);
}

static void face_uv_cover(Face *f, const CoverSlot *c)
{
    f->u0 = 0.5f / c->tex.w;
    f->v0 = 0.5f / c->tex.h;
    f->u1 = (c->img_w - 0.5f) / c->tex.w;
    f->v1 = (c->img_h - 0.5f) / c->tex.h;
}

static u32 grey(float k) { int v = (int)(255 * clampf(k, 0, 1)); return RGBA(v, v, v, 255); }

/* ------------------------------------------------------------------ UMD discs */

/* A homebrew game as a real UMD: the white shell (round top, square bottom), the printed
 * disc in its window with the game's own disc label, the white UMD hub, and a name plate
 * underneath with the title. Sprites: 128 x 128, disc window radius 59 at the centre
 * (tools/gen_assets.py). */
#define UMD_W     1.50f              /* the shell is square */
#define UMD_D     0.08f
#define LBL_H     0.25f              /* the name plate */
#define LBL_GAP   0.07f
#define UMD_BASE  (LBL_H + LBL_GAP)
#define UMD_TOTAL (UMD_BASE + UMD_W)

typedef struct {
    const Xform *t;
    float a0, a1;                    /* alpha at the floor, and at UMD_TOTAL * 0.6 and above */
} Paint;

static void p_vert(Vtx *v, const Paint *p, float lx, float ly, float lz, float u, float vv, u32 rgb)
{
    float k = clampf(ly / (UMD_TOTAL * 0.6f), 0, 1), a = p->a0 + (p->a1 - p->a0) * k;
    xf_point(p->t, lx, ly, lz, &v->x, &v->y, &v->z);
    v->u = u;
    v->v = vv;
    v->c = WITH_ALPHA(rgb, (int)(a * 255));
}

static void p_quad(const Paint *p, float x0, float y0, float x1, float y1, float z,
                   float u0, float v0, float u1, float v1, u32 rgb)
{
    Vtx *v = gfx_verts(4);
    p_vert(&v[0], p, x0, y1, z, u0, v0, rgb);
    p_vert(&v[1], p, x1, y1, z, u1, v0, rgb);
    p_vert(&v[2], p, x0, y0, z, u0, v1, rgb);
    p_vert(&v[3], p, x1, y0, z, u1, v1, rgb);
    sceGuDrawArray(GU_TRIANGLE_STRIP, VTX_3D, 4, 0, v);
}

static void p_sprite(const Paint *p, int id, float x0, float y0, float x1, float y1, float z, u32 rgb)
{
    float u0, v0, u1, v1;
    sprite_uv(id, &u0, &v0, &u1, &v1);
    gfx_bind(&g_sprites, 1);
    p_quad(p, x0, y0, x1, y1, z, u0, v0, u1, v1, rgb);
}

/* a round disc of texture: centre (uc, vc), radii (ur, vr) in the bound texture */
static void p_disc(const Paint *p, float cx, float cy, float r, float z, float uc, float vc, float ur, float vr, u32 rgb)
{
    const int N = 36;
    Vtx *v = gfx_verts(N + 2);
    int i;
    p_vert(&v[0], p, cx, cy, z, uc, vc, rgb);
    for (i = 0; i <= N; i++) {
        float a = i * 2 * M_PI / N, c = cosf(a), s = sinf(a);
        p_vert(&v[i + 1], p, cx + c * r, cy + s * r, z, uc + c * ur, vc - s * vr, rgb);
    }
    sceGuDrawArray(GU_TRIANGLE_FAN, VTX_3D, N + 2, 0, v);
}

/* a line of text on the plate, centred, shrunk (then shortened with "...") to fit */
static void p_text(const Paint *p, const char *title, float cx, float cy, float max_w, float h, float z, u32 rgb)
{
    static GlyphBox gb[100];
    char s[100];
    int n, i, len, lh = text_height(FONT_BODY);
    float w, scale = h / lh;
    Vtx *v;
    strncpy(s, title, sizeof(s) - 1);
    s[sizeof(s) - 1] = 0;
    w = text_width(FONT_BODY, s);
    if (w * scale > max_w)
        scale = fmaxf(max_w / w, scale * 0.62f);
    len = strlen(s);
    while (len > 1 && text_width(FONT_BODY, s) * scale > max_w) {
        len--;
        while (len > 1 && s[len - 1] == ' ')
            len--;
        strcpy(s + len, "...");
    }
    w = text_width(FONT_BODY, s);
    n = text_glyphs(FONT_BODY, s, gb, 100);
    if (!n)
        return;
    gfx_bind(font_texture(), 1);
    v = gfx_verts(n * 6);
    for (i = 0; i < n; i++) {
        float x0 = cx + (gb[i].x - w * 0.5f) * scale, x1 = x0 + gb[i].w * scale;
        float y1 = cy + (lh * 0.5f - gb[i].y) * scale, y0 = y1 - gb[i].h * scale;
        p_vert(&v[i * 6 + 0], p, x0, y1, z, gb[i].u0, gb[i].v0, rgb);
        p_vert(&v[i * 6 + 1], p, x1, y1, z, gb[i].u1, gb[i].v0, rgb);
        p_vert(&v[i * 6 + 2], p, x0, y0, z, gb[i].u0, gb[i].v1, rgb);
        p_vert(&v[i * 6 + 3], p, x1, y1, z, gb[i].u1, gb[i].v0, rgb);
        p_vert(&v[i * 6 + 4], p, x1, y0, z, gb[i].u1, gb[i].v1, rgb);
        p_vert(&v[i * 6 + 5], p, x0, y0, z, gb[i].u0, gb[i].v1, rgb);
    }
    sceGuDrawArray(GU_TRIANGLES, VTX_3D, n * 6, 0, v);
}

/* everything on the UMD's face that's the same for every game (shell, hub, rim shading,
 * shine), baked into one picture with half- and quarter-size copies: data/ui/umd.bin */
static Tex g_umd_tex;
static int g_umd_ok;

int flow_init(void)
{
    char path[300];
    unsigned char h[12];
    SceUID fd;
    int w, hh, levels, bytes, i;
    snprintf(path, sizeof(path), "%s/data/ui/umd.bin", g_app_dir);
    fd = sceIoOpen(path, PSP_O_RDONLY, 0);
    if (fd < 0)
        return -1;
    sceIoRead(fd, h, 12);
    w = h[4] | h[5] << 8;
    hh = h[6] | h[7] << 8;
    levels = h[8];
    if (memcmp(h, "CFUM", 4) != 0 || levels < 1 || levels > 3 || w > 256 || hh > 256) {
        sceIoClose(fd);
        return -2;
    }
    bytes = 0;
    for (i = 0; i < levels; i++)
        bytes += (w >> i) * (hh >> i) * 4;
    g_umd_tex.data = gfx_alloc_tex(bytes);
    sceIoRead(fd, g_umd_tex.data, bytes);
    sceIoClose(fd);
    gfx_flush(g_umd_tex.data, bytes);
    g_umd_tex.w = w;
    g_umd_tex.h = hh;
    g_umd_tex.tbw = w;
    g_umd_tex.psm = GU_PSM_8888;
    g_umd_tex.levels = levels;
    if (levels > 1)
        g_umd_tex.mip[0] = (u8 *)g_umd_tex.data + w * hh * 4;
    if (levels > 2)
        g_umd_tex.mip[1] = (u8 *)g_umd_tex.mip[0] + (w / 2) * (hh / 2) * 4;
    g_umd_ok = 1;
    return 0;
}

/* the shell's outline, anticlockwise from the right end of its round top */
static int umd_outline(float pts[][2], float hw)
{
    const int N = 14;
    float cy = UMD_BASE + hw, rc = UMD_W * 6.0f / 128.0f;
    int n = 0, i;
    for (i = 0; i <= N; i++) {
        float a = M_PI * i / N;
        pts[n][0] = hw * cosf(a);
        pts[n][1] = cy + hw * sinf(a);
        n++;
    }
    pts[n][0] = -hw;          pts[n][1] = UMD_BASE + rc; n++;
    pts[n][0] = -hw + rc;     pts[n][1] = UMD_BASE;      n++;
    pts[n][0] = hw - rc;      pts[n][1] = UMD_BASE;      n++;
    pts[n][0] = hw;           pts[n][1] = UMD_BASE + rc; n++;
    pts[n][0] = pts[0][0];    pts[n][1] = pts[0][1];     n++;      /* closed */
    return n;
}

/* the thin side wall between the front and the back of an outline: this is all the
 * thickness needs (it used to be whole extra layers of the shape) */
static void p_edge(const Paint *p, float pts[][2], int n, float zf, float zb, u32 rgb, float bright)
{
    const unsigned short *r = sprite_rects[SPR_WHITE];
    float u = (r[0] + 4.0f) / g_sprites.w, vv = (r[1] + 4.0f) / g_sprites.h;
    Vtx *v = gfx_verts(n * 2);
    int i;
    gfx_bind(&g_sprites, 1);
    for (i = 0; i < n; i++) {
        int a = i > 0 ? i - 1 : n - 2, b = i < n - 1 ? i + 1 : 1;
        float dx = pts[b][0] - pts[a][0], dy = pts[b][1] - pts[a][1];
        float nx = dy, ny = -dx, len = sqrtf(nx * nx + ny * ny) + 1e-6f;
        float wx, wz, dl, k;
        nx /= len;
        ny /= len;
        wx = nx * p->t->cosy;
        wz = -nx * p->t->siny;
        dl = wx * LX + ny * LY + wz * LZ;
        k = (0.5f + 0.5f * clampf(dl, 0, 1)) * bright;
        p_vert(&v[i * 2], p, pts[i][0], pts[i][1], zf, u, vv, color_scale(rgb, k));
        p_vert(&v[i * 2 + 1], p, pts[i][0], pts[i][1], zb, u, vv, color_scale(rgb, k * 0.8f));
    }
    sceGuDrawArray(GU_TRIANGLE_STRIP, VTX_3D, n * 2, 0, v);
}

/* a PSP game as a real UMD: the game's disc label in the window, the white shell over it,
 * a name plate with the title underneath. Three textured layers in all. */
static void draw_umd(const Game *g, CoverSlot *cv, CoverSlot *def, const Xform *t, int refl, float bright, float alpha)
{
    Paint p;
    float hw = UMD_W * 0.5f, light, k;
    float cx = 0, cy = UMD_BASE + UMD_W * 0.5f, r = UMD_W * 60.0f / 128.0f, front = UMD_D * 0.5f;
    float lw = UMD_W * 0.94f;
    float pts[24][2], plate[5][2];
    CoverSlot *art = cv && cv->ready ? cv : def;
    int n;
    if (!facing(t, 0, 0, 1, 0, UMD_TOTAL * 0.5f, front, &light))
        return;
    light = lerpf(light, 1.0f, 0.4f);
    k = light * bright;
    p.t = t;
    p.a0 = refl ? 0.26f * alpha : alpha;
    p.a1 = refl ? 0.0f : alpha;

    /* thickness: the side walls of the shell and of the plate */
    n = umd_outline(pts, hw);
    p_edge(&p, pts, n, front, -front, RGBA(232, 234, 240, 255), bright);
    plate[0][0] = lw * 0.5f;  plate[0][1] = LBL_H;
    plate[1][0] = -lw * 0.5f; plate[1][1] = LBL_H;
    plate[2][0] = -lw * 0.5f; plate[2][1] = 0;
    plate[3][0] = lw * 0.5f;  plate[3][1] = 0;
    plate[4][0] = lw * 0.5f;  plate[4][1] = LBL_H;
    p_edge(&p, plate, 5, front, -front, RGBA(214, 216, 222, 255), bright);

    /* the printed disc: the game's own disc label (or the middle of its cover) */
    if (art) {
        float uc, vc, ur, vr;
        if (art->disc) {
            uc = 192.0f / art->tex.w;
            vc = 64.0f / art->tex.h;
            ur = 63.0f / art->tex.w;
            vr = 63.0f / art->tex.h;
        } else {
            float rad = art->img_w * 0.47f;
            uc = art->img_w * 0.5f / art->tex.w;
            vc = art->img_h * 0.40f / art->tex.h;
            ur = rad / art->tex.w;
            vr = rad / art->tex.h;
        }
        bind_cover(&art->tex);
        p_disc(&p, cx, cy, r, front, uc, vc, ur, vr, grey(k));
        cover_done();
    }
    /* the shell, hub, rim shading and shine: one baked picture, mipmapped */
    if (g_umd_ok) {
        gfx_bind(&g_umd_tex, 1);
        gfx_tex_level(g_lod);
        p_quad(&p, -hw, UMD_BASE, hw, UMD_BASE + UMD_W, front, 0.5f / g_umd_tex.w, 0.5f / g_umd_tex.h,
               1 - 0.5f / g_umd_tex.w, 1 - 0.5f / g_umd_tex.h, grey(k));
        gfx_tex_level(0);
    }
    /* the plate with the title */
    p_sprite(&p, SPR_UMD_LABEL, -lw * 0.5f, 0, lw * 0.5f, LBL_H, front, grey(k));
    if (!refl || g_lod < 1)
        p_text(&p, g->title, 0, LBL_H * 0.5f, lw * 0.88f, LBL_H * 0.58f, front,
               color_scale(RGBA(52, 56, 66, 255), 0.6f + 0.4f * bright));
}

/* shown as a UMD: your choice for this game, else Settings > Homebrew Look for homebrew and
 * for games whose cover was made from their XMB pictures (no boxart) */
static int is_umd(const Game *g, const FlowStyle *st)
{
    if (g->plat != PLAT_PSP)
        return 0;
    if (g->look == LOOK_UMD)
        return 1;
    if (g->look == LOOK_CASE)
        return 0;
    return (g->homebrew || g->xmbart) && st->umd_homebrew;
}

/* draws one case. refl: reflection pass. bright: 0..1 overall light. alpha: 0..1 */
static void draw_case(const Game *g, CoverSlot *cv, CoverSlot *def, const Xform *t,
                      int cases, int refl, float bright, float alpha)
{
    float w, h, d, hw, hd, light;
    float ra = refl ? 0.26f * alpha : alpha;      /* reflection starts this bright at the floor */
    float y1 = refl ? 0.5f : 1.0f;                /* reflections: only the bottom half */
    float atop = refl ? 0.0f : alpha;
    int kind = case_kind(g->plat);
    Face f;
    CoverSlot *front = cv && cv->ready ? cv : def;
    case_size(g->plat, front, &w, &h, &d);
    if (!cases)
        d = 0.02f;
    hw = w * 0.5f;
    hd = d * 0.5f;

    /* ---- sides (drawn first; the front covers their edges) */
    if (cases) {
        u32 side_rgb = kind == CASE_BOX && front ? (front->side | 0xFF000000) : RGBA(26, 26, 30, 255);
        /* left = spine */
        set_face(&f, -hw, h, -hd, -hw, h, hd, -hw, 0, -hd, -hw, 0, hd);
        if (facing(t, -1, 0, 0, -hw, h * 0.5f, 0, &light)) {
            if (kind == CASE_PSP || kind == CASE_JEWEL) {
                face_uv_sprite(&f, kind == CASE_PSP ? SPR_SPINE_PSP : SPR_SPINE_PS1);
                gfx_bind(&g_sprites, 1);
                draw_face(t, &f, grey(light * bright), ra, atop, 0, y1);
            } else {
                face_uv_sprite(&f, SPR_WHITE);
                f.u0 = f.u1 = (f.u0 + f.u1) * 0.5f;
                gfx_bind(&g_sprites, 1);
                draw_face(t, &f, color_scale(side_rgb, light * bright * 0.9f), ra, atop, 0, y1);
            }
        }
        /* right edge */
        set_face(&f, hw, h, hd, hw, h, -hd, hw, 0, hd, hw, 0, -hd);
        if (facing(t, 1, 0, 0, hw, h * 0.5f, 0, &light)) {
            u32 c = kind == CASE_JEWEL ? RGBA(150, 152, 160, 255) : side_rgb;
            face_uv_sprite(&f, SPR_WHITE);
            f.u0 = f.u1 = (f.u0 + f.u1) * 0.5f;
            gfx_bind(&g_sprites, 1);
            draw_face(t, &f, color_scale(c, light * bright * 0.85f), ra * (kind == CASE_JEWEL ? 0.8f : 1), atop, 0, y1);
        }
        /* top */
        if (!refl) {
            set_face(&f, -hw, h, -hd, hw, h, -hd, -hw, h, hd, hw, h, hd);
            if (facing(t, 0, 1, 0, 0, h, 0, &light)) {
                face_uv_sprite(&f, SPR_WHITE);
                f.u0 = f.u1 = (f.u0 + f.u1) * 0.5f;
                gfx_bind(&g_sprites, 1);
                /* draw_face maps 'height' between corner 2 and 0; the top is flat, so use full range */
                draw_face(t, &f, color_scale(kind == CASE_BOX ? side_rgb : RGBA(48, 48, 54, 255), light * bright),
                          alpha, alpha, 0, 1);
            }
        }
    }

    /* ---- front */
    set_face(&f, -hw, h, hd, hw, h, hd, -hw, 0, hd, hw, 0, hd);
    if (!facing(t, 0, 0, 1, 0, h * 0.5f, hd, &light))
        return;
    light = lerpf(light, 1.0f, 0.35f);
    if (kind == CASE_JEWEL && cases) {
        /* dark tray behind the clear lid, the moulded hinge, then the insert */
        float hx = -hw + w * 0.085f;
        Face hf;
        face_uv_sprite(&f, SPR_WHITE);
        f.u0 = f.u1 = (f.u0 + f.u1) * 0.5f;
        gfx_bind(&g_sprites, 1);
        draw_face(t, &f, grey(0.10f * bright), ra, atop, 0, y1);
        set_face(&hf, -hw, h, hd, hx, h, hd, -hw, 0, hd, hx, 0, hd);
        face_uv_sprite(&hf, SPR_HINGE);
        draw_face(t, &hf, grey(light * bright), ra, atop, 0, y1);
        if (front) {
            Face cf;
            float m = h * 0.02f;
            set_face(&cf, hx + 0.01f, h - m, hd, hw - m, h - m, hd, hx + 0.01f, m, hd, hw - m, m, hd);
            face_uv_cover(&cf, front);
            bind_cover(&front->tex);
            draw_face(t, &cf, grey(light * bright), ra, atop, 0, y1);
            cover_done();
        }
    } else if (front) {
        face_uv_cover(&f, front);
        bind_cover(&front->tex);
        draw_face(t, &f, grey(light * bright), ra, atop, 0, y1);
        cover_done();
    }
    /* a freshly loaded cover fades in over the plain case */
    if (cv && cv->ready && cv->fade < 1.0f && def && !refl) {
        Face cf = f;
        if (kind == CASE_JEWEL && cases) {
            float hx = -hw + w * 0.085f, m = h * 0.02f;
            set_face(&cf, hx + 0.01f, h - m, hd, hw - m, h - m, hd, hx + 0.01f, m, hd, hw - m, m, hd);
        }
        face_uv_cover(&cf, def);
        bind_cover(&def->tex);
        draw_face(t, &cf, grey(light * bright), alpha * (1 - cv->fade), alpha * (1 - cv->fade), 0, 1);
        cover_done();
    }
    /* plastic sheen on PSP and PS1 cases */
    if (cases && !refl && g_sheen && (kind == CASE_PSP || kind == CASE_JEWEL)) {
        face_uv_sprite(&f, SPR_SHEEN);
        gfx_bind(&g_sprites, 1);
        gfx_blend_add();
        draw_face(t, &f, grey(1), 0.20f * alpha * bright, 0.20f * alpha * bright, 0, 1);
        gfx_blend_normal();
    }
}

static void draw_shadow(const Game *g, CoverSlot *cv, const Xform *t, float alpha, int umd)
{
    float w, h, d, ux0, uy0, ux1, uy1;
    Vtx *v;
    static const float cs[4][2] = {{-1, -1}, {1, -1}, {-1, 1}, {1, 1}};
    int i;
    case_size(g->plat, cv, &w, &h, &d);
    if (umd) {
        w = UMD_W * 0.9f;
        d = UMD_D;
    }
    sprite_uv(SPR_SHADOW, &ux0, &uy0, &ux1, &uy1);
    gfx_bind(&g_sprites, 1);
    v = gfx_verts(4);
    for (i = 0; i < 4; i++) {
        float lx = cs[i][0] * w * 0.62f, lz = cs[i][1] * (d * 0.5f + 0.22f);
        xf_point(t, lx, 0.004f, lz, &v[i].x, &v[i].y, &v[i].z);
        v[i].u = cs[i][0] < 0 ? ux0 : ux1;
        v[i].v = cs[i][1] < 0 ? uy0 : uy1;
        v[i].c = RGBA(0, 0, 0, (int)(170 * alpha));
    }
    sceGuDrawArray(GU_TRIANGLE_STRIP, VTX_3D, 4, 0, v);
}

/* ------------------------------------------------------------------ layout */

typedef struct {
    int game;
    float d;
    Xform t;
    float bright, alpha;
    float lod;
} Item;

static void place(const Layout *L, float d, const FlowStyle *st, Xform *t, float *bright, float *alpha)
{
    float ad = fabsf(d), s = d < 0 ? -1.0f : 1.0f;
    float k = ad < 1 ? ad : 1;
    float ease = k * k * (3 - 2 * k);
    float yaw, sway;
    t->x = s * (L->gap * ease + (ad > 1 ? (ad - 1) * L->step : 0));
    t->z = -L->back * ease + 0.38f * (1 - ease);
    yaw = -s * L->angle * ease;
    sway = sinf(st->time * 0.9f) * 0.07f * (1 - ease);
    t->yaw = yaw + sway;
    if (st->lift > 0) {               /* info card: the flow slides left and the case turns to face it */
        t->x -= 1.55f * st->lift;
        t->z -= 0.2f * st->lift;
        t->yaw += 0.32f * st->lift * (1 - ease);
    }
    if (st->launch > 0 && ad < 0.5f) {
        t->z += st->launch * 3.0f;
        t->yaw *= 1 - st->launch;
    }
    t->cosy = cosf(t->yaw);
    t->siny = sinf(t->yaw);
    t->mirror = 1;
    *bright = 1.0f - 0.22f * ease - 0.05f * (ad > 1 ? ad - 1 : 0);
    *alpha = clampf((RANGE + 0.5f - ad) / 1.5f, 0, 1) * st->alpha;
    if (st->launch > 0 && ad >= 0.5f)
        *alpha *= 1 - st->launch;
}

static void project_center(const Xform *t, const Game *g, CoverSlot *cv)
{
    /* projects the selected case's front corners to the screen */
    ScePspFMatrix4 proj, view, m;
    float w, h, d, xs[2], ys[2];
    int i, j;
    case_size(g->plat, cv, &w, &h, &d);
    sceGumMatrixMode(GU_PROJECTION);
    sceGumStoreMatrix(&proj);
    sceGumMatrixMode(GU_VIEW);
    sceGumStoreMatrix(&view);
    gumMultMatrix(&m, &proj, &view);
    xs[0] = ys[0] = 1e9f;
    xs[1] = ys[1] = -1e9f;
    for (i = 0; i < 2; i++)
        for (j = 0; j < 2; j++) {
            float px, py, pz, cx, cy, cw;
            xf_point(t, (i ? 0.5f : -0.5f) * w, j ? h : 0, d * 0.5f, &px, &py, &pz);
            cx = m.x.x * px + m.y.x * py + m.z.x * pz + m.w.x;
            cy = m.x.y * px + m.y.y * py + m.z.y * pz + m.w.y;
            cw = m.x.w * px + m.y.w * py + m.z.w * pz + m.w.w;
            if (cw <= 0.001f)
                continue;
            cx = (cx / cw * 0.5f + 0.5f) * SCR_W;
            cy = (0.5f - cy / cw * 0.5f) * SCR_H;
            if (cx < xs[0]) xs[0] = cx;
            if (cx > xs[1]) xs[1] = cx;
            if (cy < ys[0]) ys[0] = cy;
            if (cy > ys[1]) ys[1] = cy;
        }
    g_cx = xs[0];
    g_cy = ys[0];
    g_cw = xs[1] - xs[0];
    g_ch = ys[1] - ys[0];
}

void flow_center_rect(float *x, float *y, float *w, float *h)
{
    *x = g_cx;
    *y = g_cy;
    *w = g_cw;
    *h = g_ch;
}

void flow_render(int tab, float pos, const FlowStyle *st)
{
    TabList *tl = &g_tabs[tab];
    Layout L = tab_layout(tab);
    Item items[2 * RANGE + 3];
    int n = 0, i, j, center = (int)floorf(pos + 0.5f);
    if (!tl->count)
        return;

    sceGumMatrixMode(GU_PROJECTION);
    sceGumLoadIdentity();
    sceGumPerspective(FOV, (float)SCR_W / SCR_H, 0.5f, 100.0f);
    sceGumMatrixMode(GU_VIEW);
    sceGumLoadIdentity();
    sceGumLookAt((ScePspFVector3 *)&EYE, (ScePspFVector3 *)&AT, &(ScePspFVector3){0, 1, 0});
    sceGumMatrixMode(GU_MODEL);
    sceGumLoadIdentity();
    sceGumUpdateMatrix();

    for (i = center - RANGE - 1; i <= center + RANGE + 1; i++) {
        float d = i - pos;
        if (i < 0 || i >= tl->count || fabsf(d) > RANGE + 0.5f)
            continue;
        items[n].game = tl->items[i];
        items[n].d = d;
        place(&L, d, st, &items[n].t, &items[n].bright, &items[n].alpha);
        n++;
    }
    /* how small each cover is on screen decides which mipmap it reads: the selected
     * case the full picture, side cases the half-size one (a fraction of the reading
     * for the GE, and no visible difference at that size) */
    for (i = 0; i < n; i++) {
        Game *g = &g_games[items[i].game];
        CoverSlot *c = covers_get(items[i].game);
        float w, h, d, depth = EYE.z - items[i].t.z, ppu, sw, sh, r;
        int tw = c ? c->img_w : 128, th = c ? c->img_h : 222;
        case_size(g->plat, c, &w, &h, &d);
        if (is_umd(g, st)) {             /* a UMD: its disc and face are 128 pixels across */
            w = h = UMD_W;
            tw = th = 128;
        }
        ppu = (SCR_H * 0.5f) / tanf(FOV * 0.5f * M_PI / 180.0f) / (depth > 0.5f ? depth : 0.5f);
        sw = w * fabsf(items[i].t.cosy) * ppu + 1;
        sh = h * ppu + 1;
        r = sqrtf((tw / sw) * (th / sh));
        items[i].lod = clampf(floorf(log2f(r) - 0.6f + 0.5f), 0, 2);
    }
    /* far first */
    for (i = 1; i < n; i++)
        for (j = i; j > 0 && fabsf(items[j].d) > fabsf(items[j - 1].d); j--) {
            Item tmp = items[j];
            items[j] = items[j - 1];
            items[j - 1] = tmp;
        }

    if (st->reflections) {
        for (i = 0; i < n; i++) {
            Game *g = &g_games[items[i].game];
            Xform t = items[i].t;
            t.mirror = -1;
            g_lod = clampf(items[i].lod + 1, 0, 2);       /* reflections are faint and faded */
            g_sheen = 0;
            if (is_umd(g, st))
                draw_umd(g, covers_get(items[i].game), covers_default(g->plat), &t, 1, items[i].bright * 0.9f, items[i].alpha);
            else
            draw_case(g, covers_get(items[i].game), covers_default(g->plat), &t, st->cases, 1,
                      items[i].bright * 0.9f, items[i].alpha);
        }
    }
    for (i = 0; i < n; i++)
        draw_shadow(&g_games[items[i].game], covers_get(items[i].game), &items[i].t, items[i].alpha,
                    is_umd(&g_games[items[i].game], st));
    for (i = 0; i < n; i++) {
        Game *g = &g_games[items[i].game];
        CoverSlot *cv = covers_get(items[i].game);
        if (cv && cv->fade < 1)
            cv->fade = clampf(cv->fade + 0.09f, 0, 1);
        g_lod = items[i].lod;
        g_sheen = fabsf(items[i].d) < 2.0f;
        if (is_umd(g, st))
            draw_umd(g, cv, covers_default(g->plat), &items[i].t, 0, items[i].bright, items[i].alpha);
        else
            draw_case(g, cv, covers_default(g->plat), &items[i].t, st->cases, 0, items[i].bright, items[i].alpha);
        if (fabsf(items[i].d) < 0.5f)
            project_center(&items[i].t, g, cv);
    }
}
