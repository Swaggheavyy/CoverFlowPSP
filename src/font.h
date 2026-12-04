#ifndef FONT_H
#define FONT_H

#include "common.h"
#include "gfx.h"

enum { FONT_SMALL, FONT_BODY, FONT_TITLE, FONT_BIG, FONT_COUNT };

int   font_load(const char *path);
float text_width(int font, const char *s);
int   text_height(int font);           /* line height in pixels */
/* y is the top of the line */
float text_draw(int font, float x, float y, const char *s, u32 color);
void  text_draw_center(int font, float cx, float y, const char *s, u32 color);
void  text_draw_right(int font, float rx, float y, const char *s, u32 color);
/* draws at most max_w wide, ending in "..." if it had to cut; returns width drawn */
float text_draw_fit(int font, float x, float y, const char *s, float max_w, u32 color);
void  text_draw_center_fit(int font, float cx, float y, const char *s, float max_w, u32 color);
/* glyph boxes for one line, in pixels (pen at 0, line top at 0), with atlas uv 0..1:
 * for text drawn in 3D (the UMD label). Returns the glyph count. */
typedef struct {
    float x, y, w, h, u0, v0, u1, v1;
} GlyphBox;
int   text_glyphs(int font, const char *s, GlyphBox *out, int max);
Tex  *font_texture(void);
/* draws text into an RGB picture in memory (covers made on the PSP); y is the line top */
void  text_blit(int font, u8 *rgb, int w, int h, int x, int y, const char *s, int r, int g, int b, int alpha);
/* word-wraps into max_lines lines; returns the number of lines used */
int   text_draw_wrap(int font, float x, float y, const char *s, float max_w, int max_lines, u32 color);

#endif
