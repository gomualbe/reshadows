/* ReShadows -- text drawing with stb_truetype on an SDL renderer. */
#ifndef RS_TEXT_H
#define RS_TEXT_H

#include <SDL3/SDL.h>

typedef struct rs_font rs_font;

/* Load a TTF from a file and bake it at `px` pixels (Latin-1 range). */
rs_font *rs_font_load(SDL_Renderer *r, const char *path, float px);
void     rs_font_free(rs_font *f);

/* Draw UTF-8 text with its top-left at (x, y); returns the advance width. */
float rs_text(rs_font *f, float x, float y, const char *utf8, SDL_Color c);
float rs_text_width(rs_font *f, const char *utf8);
float rs_font_height(rs_font *f);

/* Rasterise `s` centred in a w x h coverage map (max-combined), cap height
 * about `cap` px. For the in-game button glyphs. 0 on success. */
int rs_text_gray(const char *ttf_path, float cap, const char *s, unsigned char *dst, int w, int h);

#endif
