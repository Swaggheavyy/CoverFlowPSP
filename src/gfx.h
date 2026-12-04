#ifndef GFX_H
#define GFX_H

#include "common.h"

typedef struct {
    float u, v;
    u32 c;
    float x, y, z;
} Vtx;

#define VTX_3D (GU_TEXTURE_32BITF | GU_COLOR_8888 | GU_VERTEX_32BITF | GU_TRANSFORM_3D)
#define VTX_2D (GU_TEXTURE_32BITF | GU_COLOR_8888 | GU_VERTEX_32BITF | GU_TRANSFORM_2D)

typedef struct {
    void *data;
    int w, h;          /* power-of-two size given to the GE */
    int tbw;           /* buffer width in pixels */
    int psm;           /* GU_PSM_* */
    const u32 *clut;   /* 256 entries, for GU_PSM_T8 */
    int levels;        /* 1 + mipmaps (covers: half and quarter size) */
    void *mip[2];
} Tex;

void  gfx_init(void);
void  gfx_frame_begin(u32 clear);
void  gfx_frame_end(int vsync);
u32  *gfx_last_frame(void);          /* pixels of the frame just finished (before it is shown) */
void  gfx_bind(const Tex *t, int linear);
/* which mipmap level the next draws use (0 sharpest .. 2); fractions blend two levels */
void  gfx_tex_level(float level);
void  gfx_unbind(void);              /* forget the cached binding (after changing a CLUT) */
Vtx  *gfx_verts(int n);
void  gfx_blend_normal(void);
void  gfx_blend_add(void);
void *gfx_alloc_tex(int bytes);      /* 16-byte aligned, zeroed */
void  gfx_flush(const void *p, int bytes);

/* the sprite atlas (data/ui/sprites.bin) */
extern Tex g_sprites;
int  gfx_load_sprites(const char *path);
void spr(int id, float x, float y, float w, float h, u32 color);
void spr_part(int id, float u0, float v0, float u1, float v1,
              float x, float y, float w, float h, u32 color);
void spr_rot(int id, float cx, float cy, float w, float h, float angle, u32 color);
void rect(float x, float y, float w, float h, u32 color);
void rect_grad_v(float x, float y, float w, float h, u32 top, u32 bottom);
void rect_grad_h(float x, float y, float w, float h, u32 left, u32 right);
void pill(float x, float y, float w, float h, u32 color, int outline);
void panel(float x, float y, float w, float h, u32 color, int outline);
void sprite_uv(int id, float *u0, float *v0, float *u1, float *v1);  /* normalised, for 3D */

#endif
