#include "text.h"
#include "i18n.h"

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
    s = rs_tr(s);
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

/* Grayscale text for in-game glyphs: `s` centred in a w x h coverage map,
 * cap height about `cap` pixels, combined with what is there by max(). */
int rs_text_gray(const char *ttf_path, float cap, const char *s, unsigned char *dst, int w, int h) {
    static unsigned char *ttf;
    static stbtt_fontinfo info;
    static char loaded[1024];
    if (!ttf || strcmp(loaded, ttf_path) != 0) {
        size_t n = 0;
        unsigned char *t = read_all(ttf_path, &n);
        if (!t) return -1;
        if (ttf) SDL_free(ttf);
        ttf = t;
        SDL_strlcpy(loaded, ttf_path, sizeof loaded);
        if (!stbtt_InitFont(&info, ttf, 0)) { SDL_free(ttf); ttf = NULL; return -1; }
    }
    int x0, y0, x1, y1;
    if (!stbtt_GetCodepointBox(&info, 'H', &x0, &y0, &x1, &y1)) return -1;
    const float sc = cap / (float)(y1 - y0);
    /* measure */
    int len = 0, adv_total = 0, minx = 1 << 30, maxx = -(1 << 30);
    for (const char *p = s; *p; p++, len++) {
        int adv, lsb, bx0, by0, bx1, by1;
        stbtt_GetCodepointHMetrics(&info, (unsigned char)*p, &adv, &lsb);
        stbtt_GetCodepointBox(&info, (unsigned char)*p, &bx0, &by0, &bx1, &by1);
        if (adv_total + bx0 < minx) minx = adv_total + bx0;
        if (adv_total + bx1 > maxx) maxx = adv_total + bx1;
        adv_total += adv;
    }
    if (!len) return 0;
    const float ox = (float)w / 2.0f - (float)(minx + maxx) / 2.0f * sc;
    const float base = (float)h / 2.0f + cap / 2.0f;
    float pen = 0;
    for (const char *p = s; *p; p++) {
        const int cp = (unsigned char)*p;
        int adv, lsb, gx0, gy0, gx1, gy1;
        stbtt_GetCodepointHMetrics(&info, cp, &adv, &lsb);
        const float fx = ox + pen * sc;
        const float sx = fx - SDL_floorf(fx);
        stbtt_GetCodepointBitmapBoxSubpixel(&info, cp, sc, sc, sx, 0, &gx0, &gy0, &gx1, &gy1);
        const int gw = gx1 - gx0, gh = gy1 - gy0;
        if (gw > 0 && gh > 0) {
            unsigned char *g = (unsigned char *)malloc((size_t)gw * gh);
            stbtt_MakeCodepointBitmapSubpixel(&info, g, gw, gh, gw, sc, sc, sx, 0, cp);
            const int bx = (int)SDL_floorf(fx) + gx0, by = (int)SDL_floorf(base) + gy0;
            for (int y = 0; y < gh; y++)
                for (int x = 0; x < gw; x++) {
                    const int X = bx + x, Y = by + y;
                    if (X < 0 || Y < 0 || X >= w || Y >= h) continue;
                    const unsigned char v = g[y * gw + x];
                    if (v > dst[Y * w + X]) dst[Y * w + X] = v;
                }
            free(g);
        }
        pen += (float)adv;
    }
    return 0;
}
