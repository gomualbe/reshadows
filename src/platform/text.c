#include "text.h"

#include <stdlib.h>
#include <string.h>

#define STB_TRUETYPE_IMPLEMENTATION
#include "stb_truetype.h"

#define FIRST 32
#define COUNT 224 /* 32..255: ASCII + Latin-1 (Italian, French, German, Spanish) */
#define ATLAS 1024

struct rs_font {
    SDL_Renderer *r;
    SDL_Texture *tex;
    stbtt_bakedchar ch[COUNT];
    float px, ascent;
};

static unsigned char *read_all(const char *path, size_t *n) {
    return (unsigned char *)SDL_LoadFile(path, n);
}

rs_font *rs_font_load(SDL_Renderer *r, const char *path, float px) {
    size_t n = 0;
    unsigned char *ttf = read_all(path, &n);
    if (!ttf) return NULL;
    rs_font *f = (rs_font *)calloc(1, sizeof *f);
    unsigned char *alpha = (unsigned char *)malloc(ATLAS * ATLAS);
    f->r = r;
    f->px = px;
    stbtt_BakeFontBitmap(ttf, 0, px, alpha, ATLAS, ATLAS, FIRST, COUNT, f->ch);
    stbtt_fontinfo info;
    int asc = 0, desc = 0, gap = 0;
    stbtt_InitFont(&info, ttf, 0);
    stbtt_GetFontVMetrics(&info, &asc, &desc, &gap);
    f->ascent = asc * stbtt_ScaleForPixelHeight(&info, px);
    SDL_free(ttf);

    uint32_t *rgba = (uint32_t *)malloc(ATLAS * ATLAS * 4);
    for (int i = 0; i < ATLAS * ATLAS; i++) rgba[i] = 0x00FFFFFFu | ((uint32_t)alpha[i] << 24);
    free(alpha);
    f->tex = SDL_CreateTexture(r, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, ATLAS, ATLAS);
    SDL_UpdateTexture(f->tex, NULL, rgba, ATLAS * 4);
    SDL_SetTextureBlendMode(f->tex, SDL_BLENDMODE_BLEND);
    SDL_SetTextureScaleMode(f->tex, SDL_SCALEMODE_LINEAR);
    free(rgba);
    return f;
}

void rs_font_free(rs_font *f) {
    if (!f) return;
    SDL_DestroyTexture(f->tex);
    free(f);
}

static int next_cp(const char **s) {
    const unsigned char *p = (const unsigned char *)*s;
    int cp;
    if (p[0] < 0x80) { cp = p[0]; *s += 1; }
    else if ((p[0] & 0xE0) == 0xC0 && p[1]) { cp = ((p[0] & 0x1F) << 6) | (p[1] & 0x3F); *s += 2; }
    else if ((p[0] & 0xF0) == 0xE0 && p[1] && p[2]) { cp = '?'; *s += 3; }
    else { cp = '?'; *s += 1; }
    return cp;
}

static float run(rs_font *f, float x, float y, const char *s, SDL_Color c, int draw) {
    float cx = x, cy = y + f->ascent;
    if (draw) SDL_SetTextureColorMod(f->tex, c.r, c.g, c.b), SDL_SetTextureAlphaMod(f->tex, c.a);
    while (*s) {
        int cp = next_cp(&s);
        if (cp < FIRST || cp >= FIRST + COUNT) cp = '?';
        stbtt_aligned_quad q;
        stbtt_GetBakedQuad(f->ch, ATLAS, ATLAS, cp - FIRST, &cx, &cy, &q, 1);
        if (draw) {
            SDL_FRect src = {q.s0 * ATLAS, q.t0 * ATLAS, (q.s1 - q.s0) * ATLAS, (q.t1 - q.t0) * ATLAS};
            SDL_FRect dst = {q.x0, q.y0, q.x1 - q.x0, q.y1 - q.y0};
            SDL_RenderTexture(f->r, f->tex, &src, &dst);
        }
    }
    return cx - x;
}

float rs_text(rs_font *f, float x, float y, const char *s, SDL_Color c) { return f ? run(f, x, y, s, c, 1) : 0; }
float rs_text_width(rs_font *f, const char *s) { return f ? run(f, 0, 0, s, (SDL_Color){0}, 0) : 0; }
float rs_font_height(rs_font *f) { return f ? f->px : 0; }
