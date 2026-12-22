/* psprecomp — render backend selection, and the two backends that need no
 * external dependencies. See docs/RENDERER.md.
 *
 * The software backend is not a fallback. It is the reference: every other
 * backend is correct exactly insofar as it agrees with this one on the same
 * display list, and `tests/test_raster.c` pins its behaviour using synthetic
 * lists with no game data and no GPU. A GPU backend that cannot be diffed
 * against something is a backend whose bugs are indistinguishable from the
 * game's.
 *
 * Per pixel, in order: clear mode short-circuits everything; otherwise vertex
 * colour, texture function, alpha test, depth test, blend, write. Stencil,
 * dithering, colour test and logic ops are not implemented.
 */

#include "psprecomp/render.h"
#include "psprecomp/mem.h"

#include <stdlib.h>
#include <string.h>
#include <math.h>

/* ---- shared target state ------------------------------------------------- */

static uint32_t g_fb_addr, g_fb_stride;
static int      g_fb_fmt = 3;
static uint64_t g_pixels;
static uint64_t g_bad_texels;
static int g_sw_fast = 1;   /* fast paths; off only for the differential test */
void psp_render_sw_set_fast(int on) { g_sw_fast = on; }

uint64_t psp_render_pixels(void) { return g_pixels; }
void     psp_render_reset_pixels(void) { g_pixels = 0; g_bad_texels = 0; }
uint64_t psp_render_unsupported_texels(void) { return g_bad_texels; }

/* ---- colour helpers ------------------------------------------------------ */

#define R(c) ((c) & 0xFF)
#define G(c) (((c) >> 8) & 0xFF)
#define B(c) (((c) >> 16) & 0xFF)
#define A(c) ((c) >> 24)

static uint32_t rgba(int r, int g, int b, int a) {
    if (r > 255) r = 255;
    if (g > 255) g = 255;
    if (b > 255) b = 255;
    if (a > 255) a = 255;
    if (r < 0) r = 0;
    if (g < 0) g = 0;
    if (b < 0) b = 0;
    if (a < 0) a = 0;
    return (uint32_t)r | ((uint32_t)g << 8) | ((uint32_t)b << 16) | ((uint32_t)a << 24);
}

static int mul8(int a, int b) { return (a * b + 127) / 255; }

uint32_t psp_color_expand(uint32_t px, int fmt) {
    uint32_t r, g, b, a;
    switch (fmt) {
    case 0:   /* 565 */
        r = px & 0x1F; g = (px >> 5) & 0x3F; b = (px >> 11) & 0x1F;
        return rgba((int)((r << 3) | (r >> 2)), (int)((g << 2) | (g >> 4)),
                    (int)((b << 3) | (b >> 2)), 255);
    case 1:   /* 5551 */
        r = px & 0x1F; g = (px >> 5) & 0x1F; b = (px >> 10) & 0x1F;
        return rgba((int)((r << 3) | (r >> 2)), (int)((g << 3) | (g >> 2)),
                    (int)((b << 3) | (b >> 2)), (px & 0x8000) ? 255 : 0);
    case 2:   /* 4444 */
        r = px & 0xF; g = (px >> 4) & 0xF; b = (px >> 8) & 0xF; a = (px >> 12) & 0xF;
        return rgba((int)((r << 4) | r), (int)((g << 4) | g), (int)((b << 4) | b),
                    (int)((a << 4) | a));
    default:  /* 8888 */
        return px;
    }
}

/* The inverse, for writing 16-bit framebuffers. */
static uint32_t color_pack(uint32_t c, int fmt) {
    switch (fmt) {
    case 0:  return (R(c) >> 3) | ((G(c) >> 2) << 5) | ((B(c) >> 3) << 11);
    case 1:  return (R(c) >> 3) | ((G(c) >> 3) << 5) | ((B(c) >> 3) << 10) | ((A(c) >> 7) << 15);
    case 2:  return (R(c) >> 4) | ((G(c) >> 4) << 4) | ((B(c) >> 4) << 8) | ((A(c) >> 4) << 12);
    default: return c;
    }
}

/* ---- textures ------------------------------------------------------------ */

static const int TEX_BPP[11] = { 16, 16, 16, 32, 4, 8, 16, 32, 4, 8, 8 };

/* Byte offset of texel byte column `xb` in row `y`. A swizzled texture is
 * stored as 16-byte x 8-row blocks, left to right, then top to bottom; that is
 * what makes a row of blocks one contiguous 128-byte run per block. */
static uint32_t tex_offset(const psp_draw_state *st, uint32_t xb, uint32_t y) {
    uint32_t rowb = (uint32_t)st->tex_bw * (uint32_t)TEX_BPP[st->tex_fmt] / 8;
    if (!st->tex_swizzle) return y * rowb + xb;
    uint32_t blocks = rowb / 16;
    return ((y >> 3) * blocks + (xb >> 4)) * 128 + (y & 7) * 16 + (xb & 15);
}

static uint32_t clut_entry(const psp_draw_state *st, uint32_t idx) {
    uint32_t e = ((idx >> st->clut_shift) & (uint32_t)st->clut_mask) |
                 ((uint32_t)st->clut_start << 4);
    if (!st->clut) return 0;
    if (st->clut_fmt == 3) {
        if (e >= 256) return 0;                 /* the CLUT cache is 1 KB */
        const uint8_t *p = st->clut + e * 4;
        return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
    }
    if (e >= 512) return 0;
    const uint8_t *p = st->clut + e * 2;
    return psp_color_expand((uint32_t)p[0] | ((uint32_t)p[1] << 8), st->clut_fmt);
}

static int wrap(int c, int size, int clamp) {
    if (clamp) return c < 0 ? 0 : (c >= size ? size - 1 : c);
    return c & (size - 1);                      /* sizes are powers of two */
}

/* DXT1/3/5. The PSP lays a block out with its colour indices first -- one
 * byte per row, two bits per texel -- then the two 565 endpoint colours, the
 * reverse of the desktop order. DXT3 and DXT5 follow the colour half with
 * their alpha half. Blocks run left to right in rows of tex_bw / 4.
 * ponytail: DXT1 is checked against WTF's backgrounds; the DXT5 alpha layout
 * (endpoints in the last two bytes) is not yet seen in a game. */
static uint32_t dxt_texel(const psp_draw_state *st, uint32_t x, uint32_t y) {
    const uint32_t size = st->tex_fmt == PSP_TPSM_DXT1 ? 8u : 16u;
    const uint32_t blk = st->tex_addr + ((y >> 2) * ((uint32_t)st->tex_bw / 4) + (x >> 2)) * size;
    const uint32_t i = (y & 3) * 4 + (x & 3);

    const uint32_t c0 = psp_read16(blk + 4), c1 = psp_read16(blk + 6);
    const uint32_t a = psp_color_expand(c0, 0), b = psp_color_expand(c1, 0);
    uint32_t out;
    switch ((psp_read32(blk) >> (2 * i)) & 3) {
    case 0:  out = a; break;
    case 1:  out = b; break;
    case 2:
        out = c0 > c1 || st->tex_fmt != PSP_TPSM_DXT1
            ? rgba((2 * R(a) + R(b)) / 3, (2 * G(a) + G(b)) / 3, (2 * B(a) + B(b)) / 3, 255)
            : rgba((R(a) + R(b)) / 2, (G(a) + G(b)) / 2, (B(a) + B(b)) / 2, 255);
        break;
    default:
        out = c0 > c1 || st->tex_fmt != PSP_TPSM_DXT1
            ? rgba((R(a) + 2 * R(b)) / 3, (G(a) + 2 * G(b)) / 3, (B(a) + 2 * B(b)) / 3, 255)
            : 0;                                /* DXT1 three-colour mode: transparent */
        break;
    }
    if (st->tex_fmt == PSP_TPSM_DXT3) {
        const uint32_t al = (psp_read16(blk + 8 + (y & 3) * 2) >> ((x & 3) * 4)) & 0xF;
        out = (out & 0x00FFFFFFu) | ((al * 17) << 24);
    } else if (st->tex_fmt == PSP_TPSM_DXT5) {
        const uint64_t bits = (uint64_t)psp_read16(blk + 12) | ((uint64_t)psp_read32(blk + 8) << 16);
        const int a0 = psp_read8(blk + 14), a1 = psp_read8(blk + 15);
        const int k = (int)(bits >> (3 * i)) & 7;
        int al;
        if (k == 0) al = a0;
        else if (k == 1) al = a1;
        else if (a0 > a1) al = ((8 - k) * a0 + (k - 1) * a1) / 7;
        else if (k < 6) al = ((6 - k) * a0 + (k - 1) * a1) / 5;
        else al = k == 6 ? 0 : 255;
        out = (out & 0x00FFFFFFu) | ((uint32_t)al << 24);
    }
    return out;
}

uint32_t psp_tex_fetch(const psp_draw_state *st, int x, int y) {
    if (st->tex_fmt > PSP_TPSM_DXT5 || st->tex_w <= 0 || st->tex_h <= 0 || st->tex_bw <= 0) {
        g_bad_texels++;
        return 0xFFFF00FFu;                     /* nonsense: loud magenta */
    }
    x = wrap(x, st->tex_w, st->tex_clamp_u);
    y = wrap(y, st->tex_h, st->tex_clamp_v);
    if (st->tex_fmt >= PSP_TPSM_DXT1) return dxt_texel(st, (uint32_t)x, (uint32_t)y);

    const int bpp = TEX_BPP[st->tex_fmt];
    const uint32_t at = st->tex_addr + tex_offset(st, (uint32_t)x * (uint32_t)bpp / 8, (uint32_t)y);
    switch (st->tex_fmt) {
    case PSP_TPSM_565: case PSP_TPSM_5551: case PSP_TPSM_4444:
        return psp_color_expand(psp_read16(at), st->tex_fmt);
    case PSP_TPSM_8888:
        return psp_read32(at);
    case PSP_TPSM_T4:
        return clut_entry(st, (psp_read8(at) >> ((x & 1) * 4)) & 0xF);
    case PSP_TPSM_T8:
        return clut_entry(st, psp_read8(at));
    case PSP_TPSM_T16:
        return clut_entry(st, psp_read16(at));
    default:  /* T32 */
        return clut_entry(st, psp_read32(at));
    }
}

/* The texture function combines the texel `t` with the fragment colour `c`. */
static uint32_t tex_combine(const psp_draw_state *st, uint32_t t, uint32_t c) {
    int r, g, b, a;
    const int ta = st->tex_alpha;
    /* Modulate by opaque white is the texel itself. */
    if (g_sw_fast && c == 0xFFFFFFFFu && st->tex_func == 0 && !st->tex_double)
        return ta ? t : (t | 0xFF000000u);
    switch (st->tex_func) {
    case 0:   /* modulate */
        r = mul8(R(t), R(c)); g = mul8(G(t), G(c)); b = mul8(B(t), B(c));
        a = ta ? mul8(A(t), A(c)) : (int)A(c);
        break;
    case 1:   /* decal */
        if (ta) {
            r = (R(t) * A(t) + R(c) * (255 - A(t)) + 127) / 255;
            g = (G(t) * A(t) + G(c) * (255 - A(t)) + 127) / 255;
            b = (B(t) * A(t) + B(c) * (255 - A(t)) + 127) / 255;
        } else { r = R(t); g = G(t); b = B(t); }
        a = (int)A(c);
        break;
    case 2: { /* blend: towards the environment colour by the texel */
        uint32_t e = st->tex_env;
        r = (R(c) * (255 - R(t)) + R(e) * R(t) + 127) / 255;
        g = (G(c) * (255 - G(t)) + G(e) * G(t) + 127) / 255;
        b = (B(c) * (255 - B(t)) + B(e) * B(t) + 127) / 255;
        a = ta ? mul8(A(t), A(c)) : (int)A(c);
        break;
    }
    case 3:   /* replace */
        r = R(t); g = G(t); b = B(t);
        a = ta ? (int)A(t) : (int)A(c);
        break;
    default:  /* 4: add */
        r = R(t) + R(c); g = G(t) + G(c); b = B(t) + B(c);
        a = ta ? mul8(A(t), A(c)) : (int)A(c);
        break;
    }
    if (st->tex_double) { r *= 2; g *= 2; b *= 2; }
    return rgba(r, g, b, a);
}

static int alpha_pass(const psp_draw_state *st, uint32_t c) {
    int a = (int)A(c) & st->atest_mask, ref = st->atest_ref & st->atest_mask;
    switch (st->atest_func) {
    case 0:  return 0;
    case 1:  return 1;
    case 2:  return a == ref;
    case 3:  return a != ref;
    case 4:  return a < ref;
    case 5:  return a <= ref;
    case 6:  return a > ref;
    default: return a >= ref;
    }
}

/* Blend factor for one channel. Codes 0 and 1 name the *other* colour: as a
 * source factor they are the destination colour, as a destination factor the
 * source colour. Codes 2-9 are alpha-based for both, and 10 is SFIX/DFIX. */
static int factor(int code, int is_src, int ch, uint32_t s, uint32_t d, uint32_t fix) {
    int other = is_src ? (int)((d >> (ch * 8)) & 0xFF) : (int)((s >> (ch * 8)) & 0xFF);
    switch (code) {
    case 0:  return other;
    case 1:  return 255 - other;
    case 2:  return (int)A(s);
    case 3:  return 255 - (int)A(s);
    case 4:  return (int)A(d);
    case 5:  return 255 - (int)A(d);
    case 6:  return 2 * (int)A(s) > 255 ? 255 : 2 * (int)A(s);
    case 7:  return 255 - 2 * (int)A(s) < 0 ? 0 : 255 - 2 * (int)A(s);
    case 8:  return 2 * (int)A(d) > 255 ? 255 : 2 * (int)A(d);
    case 9:  return 255 - 2 * (int)A(d) < 0 ? 0 : 255 - 2 * (int)A(d);
    default: return (int)((fix >> (ch * 8)) & 0xFF);
    }
}

static uint32_t blend(const psp_draw_state *st, uint32_t s, uint32_t d) {
    if (g_sw_fast && st->blend_op == 0 && st->blend_src == 2 && st->blend_dst == 3) {
        /* The usual alpha blend: source * a + destination * (1 - a). */
        const int al = (int)A(s);
        if (al == 255) return s;
        if (al == 0) return d & 0x00FFFFFFu;
        const int ia = 255 - al;
        return rgba(mul8((int)R(s), al) + mul8((int)R(d), ia), mul8((int)G(s), al) + mul8((int)G(d), ia),
                    mul8((int)B(s), al) + mul8((int)B(d), ia), al);
    }
    int out[3];
    for (int ch = 0; ch < 3; ch++) {
        int sc = (int)((s >> (ch * 8)) & 0xFF), dc = (int)((d >> (ch * 8)) & 0xFF);
        int sv = mul8(sc, factor(st->blend_src, 1, ch, s, d, st->blend_sfix));
        int dv = mul8(dc, factor(st->blend_dst, 0, ch, s, d, st->blend_dfix));
        switch (st->blend_op) {
        case 0:  out[ch] = sv + dv; break;
        case 1:  out[ch] = sv - dv; break;
        case 2:  out[ch] = dv - sv; break;
        case 3:  out[ch] = sc < dc ? sc : dc; break;
        case 4:  out[ch] = sc > dc ? sc : dc; break;
        default: out[ch] = sc > dc ? sc - dc : dc - sc; break;
        }
    }
    /* ponytail: the framebuffer's alpha byte is stencil on hardware; the
     * source alpha is written instead until stencil exists. */
    return rgba(out[0], out[1], out[2], (int)A(s));
}

/* ---- software backend ---------------------------------------------------- */

/* Host pointers resolved once per draw. Every fragment used to resolve the
 * framebuffer, depth and texel addresses through psp_mem_ptr -- three or four
 * region lookups and watch checks per pixel -- and Tenchu's layered 2D screens
 * (about six million fragments a frame) ran at 15 fps. A pointer that cannot be
 * resolved for the whole surface leaves the slow, checked path in place. */
typedef struct {
    uint8_t       *fb;     /* framebuffer, NULL: use the checked path */
    uint8_t       *z;      /* depth buffer, NULL when absent */
    const uint8_t *tex;    /* level 0, NULL: checked fetch */
    uint32_t       rowb;   /* texture bytes per row */
    uint32_t       texlen; /* bytes of tex that are mapped; a texel past it takes the checked fetch */
    int            has_pal; /* pal[] holds the expanded CLUT for a T4/T8 texture */
    uint32_t       pal[256];
} sw_ctx;

static sw_ctx g_ctx;

static int sw_init(int w, int h) { (void)w; (void)h; return 0; }
static void sw_shutdown(void) { }

static void sw_target(uint32_t addr, uint32_t stride, int fmt) {
    g_fb_addr = addr;
    g_fb_stride = stride;
    g_fb_fmt = fmt;
}

static uint32_t fb_read(uint32_t at) {
    return g_fb_fmt == 3 ? psp_read32(at) : psp_color_expand(psp_read16(at), g_fb_fmt);
}

static int depth_pass(int func, int z, int d) {
    switch (func) {
    case 0:  return 0;
    case 1:  return 1;
    case 2:  return z == d;
    case 3:  return z != d;
    case 4:  return z < d;
    case 5:  return z <= d;
    case 6:  return z > d;
    default: return z >= d;
    }
}

static uint32_t tex_fast(const psp_draw_state *st, int x, int y) {
    x = wrap(x, st->tex_w, st->tex_clamp_u);
    y = wrap(y, st->tex_h, st->tex_clamp_v);
    const int bpp = TEX_BPP[st->tex_fmt];
    const uint32_t xb = (uint32_t)x * (uint32_t)bpp / 8;
    const uint32_t off = st->tex_swizzle
        ? (((uint32_t)y >> 3) * (g_ctx.rowb / 16) + (xb >> 4)) * 128 + ((uint32_t)y & 7) * 16 + (xb & 15)
        : (uint32_t)y * g_ctx.rowb + xb;
    if (off + (uint32_t)(bpp < 8 ? 1 : bpp / 8) > g_ctx.texlen) return psp_tex_fetch(st, x, y);
    const uint8_t *p = g_ctx.tex + off;
    switch (st->tex_fmt) {
    case PSP_TPSM_565: case PSP_TPSM_5551: case PSP_TPSM_4444:
        return psp_color_expand((uint32_t)p[0] | ((uint32_t)p[1] << 8), st->tex_fmt);
    case PSP_TPSM_8888:
        return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
    case PSP_TPSM_T4:
        if (g_ctx.has_pal) return g_ctx.pal[(p[0] >> ((x & 1) * 4)) & 0xF];
        return clut_entry(st, (p[0] >> ((x & 1) * 4)) & 0xF);
    case PSP_TPSM_T8:
        if (g_ctx.has_pal) return g_ctx.pal[p[0]];
        return clut_entry(st, p[0]);
    case PSP_TPSM_T16:
        return clut_entry(st, (uint32_t)p[0] | ((uint32_t)p[1] << 8));
    default:
        return clut_entry(st, (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24));
    }
}

static uint32_t fogged(const psp_draw_state *st, uint32_t c, float w) {
    float f = (st->fog_end - w) * st->fog_slope;
    f = f > 0.0f ? (f < 1.0f ? f : 1.0f) : 0.0f;      /* NaN: fully fogged */
    const float g = 1.0f - f;
    const uint32_t k = st->fog_color;
    return rgba((int)((float)R(c) * f + (float)R(k) * g + 0.5f), (int)((float)G(c) * f + (float)G(k) * g + 0.5f),
                (int)((float)B(c) * f + (float)B(k) * g + 0.5f), (int)A(c));
}

/* One fragment through the pipeline. `w` is its distance, for fog. `c` is the interpolated vertex colour,
 * `zf` its depth. The caller has already clipped (x, y) to the screen and the
 * scissor. */
static void fragment(const psp_draw_state *st, int x, int y, uint32_t c, float u, float v, float zf, float w) {
    const uint32_t bytes = g_fb_fmt == 3 ? 4u : 2u;
    const uint32_t idx = (uint32_t)(y * (int)g_fb_stride + x);
    const uint32_t at = g_fb_addr + idx * bytes;
    uint8_t *const fp = g_ctx.fb ? g_ctx.fb + idx * bytes : NULL;
    /* Rounded: coplanar layers (WTF draws LED text on its panel at the same
     * depth) must compare equal, and interpolation lands either side of it. */
    const int z = zf < 0.0f ? 0 : (zf > 65535.0f ? 65535 : (int)(zf + 0.5f));
    uint16_t *const zp = g_ctx.z ? (uint16_t *)(g_ctx.z + (uint32_t)(y * st->zbw + x) * 2u) : NULL;

#define FB_GET() (fp ? (bytes == 4 ? (uint32_t)fp[0] | ((uint32_t)fp[1] << 8) | ((uint32_t)fp[2] << 16) | ((uint32_t)fp[3] << 24) \
                                   : psp_color_expand((uint32_t)fp[0] | ((uint32_t)fp[1] << 8), g_fb_fmt)) \
                     : fb_read(at))
    if (st->clear) {
        if (st->clear_depth && zp) *zp = (uint16_t)z;
        if (!st->clear_color && !st->clear_alpha) return;
        if (!st->clear_color || !st->clear_alpha) {
            uint32_t d = FB_GET();
            c = st->clear_color ? (c & 0x00FFFFFFu) | (d & 0xFF000000u)
                                : (d & 0x00FFFFFFu) | (c & 0xFF000000u);
        }
    } else {
        /* A fragment that fails the depth test is discarded whatever the alpha
         * test says, so reject it before paying for texturing. */
        if (st->ztest && zp && !depth_pass(st->zfunc, z, *zp)) return;
        if (st->tex_enable) {
            uint32_t t;
            if (st->tex_linear && !st->clear) {
                /* Bilinear: the four texels around the sample point, weighted
                 * in 8-bit fixed point. Texel centres sit at +0.5. */
                const float fu = u - 0.5f, fv = v - 0.5f;
                const int x0 = (int)floorf(fu), y0 = (int)floorf(fv);
                const int wx = (int)((fu - (float)x0) * 256.0f), wy = (int)((fv - (float)y0) * 256.0f);
                if (wx == 0 && wy == 0) {
                    t = g_ctx.tex ? tex_fast(st, x0, y0) : psp_tex_fetch(st, x0, y0);
                    goto filtered;
                }
                uint32_t q[4];
                for (int k = 0; k < 4; k++) {
                    const int tx = x0 + (k & 1), ty = y0 + (k >> 1);
                    q[k] = g_ctx.tex ? tex_fast(st, tx, ty) : psp_tex_fetch(st, tx, ty);
                }
                t = 0;
                for (int sh = 0; sh < 32; sh += 8) {
                    const int a = (int)((q[0] >> sh) & 0xFF), b = (int)((q[1] >> sh) & 0xFF);
                    const int cc = (int)((q[2] >> sh) & 0xFF), d = (int)((q[3] >> sh) & 0xFF);
                    const int top = a * (256 - wx) + b * wx, bot = cc * (256 - wx) + d * wx;
                    t |= (uint32_t)(((top * (256 - wy) + bot * wy) >> 16) & 0xFF) << sh;
                }
            filtered:;
            } else {
                int tx = (int)u, ty = (int)v;
                if (u < 0 && (float)tx != u) tx--;  /* floor, for negative wraps */
                if (v < 0 && (float)ty != v) ty--;
                t = g_ctx.tex ? tex_fast(st, tx, ty) : psp_tex_fetch(st, tx, ty);
            }
            c = tex_combine(st, t, c);
        }
        if (st->fog && !st->through) c = fogged(st, c, w);
        if (st->atest && !alpha_pass(st, c)) return;
        if (st->ztest && zp && st->zwrite) *zp = (uint16_t)z;
        if (st->blend) c = blend(st, c, FB_GET());
    }
#undef FB_GET

    if (fp) {
        if (bytes == 4) memcpy(fp, &c, 4);
        else { uint16_t p = (uint16_t)color_pack(c, g_fb_fmt); memcpy(fp, &p, 2); }
    } else if (bytes == 4) psp_write32(at, c);
    else psp_write16(at, (uint16_t)color_pack(c, g_fb_fmt));
}

static int edge(const psp_vertex *p, const psp_vertex *q, int x, int y) {
    return (q->x - p->x) * (y - p->y) - (q->y - p->y) * (x - p->x);
}

/* The clip rectangle for a draw: screen, scissor, and the band of rows a
 * worker owns. */
typedef struct { int x0, y0, x1, y1; uint64_t frags; } sw_clip;

/* Barycentric fill with integer edge functions, so a shared edge belongs to
 * exactly one triangle: adjacent geometry neither double-draws nor leaves
 * seams. Both windings are accepted — back-face culling is not implemented, and
 * rejecting one winding would silently drop half of any real model. Colour is
 * interpolated when the shade model is Gouraud; flat uses the last vertex. */
static void sw_tri(const psp_vertex *a, const psp_vertex *b, const psp_vertex *c,
                   const psp_draw_state *st, sw_clip *k) {
    int minx = a->x < b->x ? (a->x < c->x ? a->x : c->x) : (b->x < c->x ? b->x : c->x);
    int maxx = a->x > b->x ? (a->x > c->x ? a->x : c->x) : (b->x > c->x ? b->x : c->x);
    int miny = a->y < b->y ? (a->y < c->y ? a->y : c->y) : (b->y < c->y ? b->y : c->y);
    int maxy = a->y > b->y ? (a->y > c->y ? a->y : c->y) : (b->y > c->y ? b->y : c->y);

    if (a->behind || b->behind || c->behind) return;   /* ponytail: no near-plane clipping */
    if (minx < k->x0) minx = k->x0;
    if (miny < k->y0) miny = k->y0;
    if (maxx > k->x1) maxx = k->x1;
    if (maxy > k->y1) maxy = k->y1;
    if (minx > maxx || miny > maxy) return;

    const int area = edge(a, b, c->x, c->y);
    if (area == 0) return;
    const float inv = 1.0f / (float)area;
    /* Coverage is decided on the integer grid; attributes are sampled at the
     * pixel centre, half a pixel on, as the GE does. Sampled at the corner, a
     * row lands exactly on a texel edge, float error floors it to the texel
     * before, and WTF's LED panels -- dots on every other texel row -- lost
     * whole rows of dots. */
    const float h0 = 0.5f * (float)((b->x - a->x) - (b->y - a->y));
    const float h1 = 0.5f * (float)((c->x - b->x) - (c->y - b->y));
    const float h2 = 0.5f * (float)((a->x - c->x) - (a->y - c->y));

    /* A vertex built without w (0) is treated as through mode: affine. */
    const int persp = a->w > 0.0f && b->w > 0.0f && c->w > 0.0f &&
                      (a->w != 1.0f || b->w != 1.0f || c->w != 1.0f);
    const float ia = persp ? 1.0f / a->w : 1.0f, ib = persp ? 1.0f / b->w : 1.0f,
                ic = persp ? 1.0f / c->w : 1.0f;

    /* Edge functions step by a constant per pixel along a row. */
    const int s0 = -(b->y - a->y), s1 = -(c->y - b->y), s2 = -(a->y - c->y);
    for (int y = miny; y <= maxy; y++) {
        int w0 = edge(a, b, minx, y);   /* weight of c */
        int w1 = edge(b, c, minx, y);   /* weight of a */
        int w2 = edge(c, a, minx, y);   /* weight of b */
        for (int x = minx; x <= maxx; x++, w0 += s0, w1 += s1, w2 += s2) {
            if (!((w0 >= 0 && w1 >= 0 && w2 >= 0) || (w0 <= 0 && w1 <= 0 && w2 <= 0)))
                continue;
            float la = ((float)w1 + h1) * inv, lb = ((float)w2 + h2) * inv, lc = ((float)w0 + h0) * inv;
            k->frags++;
            uint32_t col = c->rgba;
            if (st->gouraud && !(g_sw_fast && a->rgba == b->rgba && b->rgba == c->rgba)) {
                col = rgba((int)(R(a->rgba) * la + R(b->rgba) * lb + R(c->rgba) * lc + 0.5f),
                           (int)(G(a->rgba) * la + G(b->rgba) * lb + G(c->rgba) * lc + 0.5f),
                           (int)(B(a->rgba) * la + B(b->rgba) * lb + B(c->rgba) * lc + 0.5f),
                           (int)(A(a->rgba) * la + A(b->rgba) * lb + A(c->rgba) * lc + 0.5f));
            }
            float tu = a->u * la + b->u * lb + c->u * lc, tv = a->v * la + b->v * lb + c->v * lc;
            float w = a->w;
            if (persp && (st->tex_enable || st->fog)) {
                /* Texture coordinates are linear in clip space, not on screen:
                 * interpolate u/w, v/w and 1/w, then divide. */
                const float pa = la * ia, pb = lb * ib, pc = lc * ic;
                const float q = 1.0f / (pa + pb + pc);
                w = q;
                tu = (a->u * pa + b->u * pb + c->u * pc) * q;
                tv = (a->v * pa + b->v * pb + c->v * pc) * q;
            }
            fragment(st, x, y, col, tu, tv, a->z * la + b->z * lb + c->z * lc, w);
        }
    }
}

/* A sprite is the PSP's 2D primitive: two vertices giving opposite corners of
 * an axis-aligned rectangle, coloured by the second. The far edge is exclusive
 * so adjacent sprites tile without overlapping. Texture coordinates run
 * linearly from one corner to the other, so swapped corners mirror the image. */
static void sw_sprite(const psp_vertex *a, const psp_vertex *b, const psp_draw_state *st,
                      sw_clip *k) {
    int x0 = a->x < b->x ? a->x : b->x, x1 = a->x > b->x ? a->x : b->x;
    int y0 = a->y < b->y ? a->y : b->y, y1 = a->y > b->y ? a->y : b->y;
    if (x0 == x1 || y0 == y1) return;
    const float du = (b->u - a->u) / (float)(b->x - a->x);
    const float dv = (b->v - a->v) / (float)(b->y - a->y);
    const int cx0 = x0 < k->x0 ? k->x0 : x0, cx1 = x1 - 1 > k->x1 ? k->x1 : x1 - 1;
    const int cy0 = y0 < k->y0 ? k->y0 : y0, cy1 = y1 - 1 > k->y1 ? k->y1 : y1 - 1;
    if (cx1 >= cx0 && cy1 >= cy0) k->frags += (uint64_t)(cx1 - cx0 + 1) * (uint64_t)(cy1 - cy0 + 1);
    /* A sprite drawn texel-for-pixel from whole coordinates samples every
     * texel at its centre, where bilinear weights are zero: skip the filter.
     * Most of the 2D UI is drawn this way. */
    psp_draw_state flat;
    if (st->tex_enable && st->tex_linear && (du == 1.0f || du == -1.0f) && (dv == 1.0f || dv == -1.0f) &&
        a->u == floorf(a->u) && a->v == floorf(a->v)) {
        flat = *st;
        flat.tex_linear = 0;
        st = &flat;
    }
    if (cx1 < cx0 || cy1 < cy0) return;

    /* Fast path for the 2D UI: 32-bit framebuffer, nearest texels, no depth.
     * Same arithmetic as fragment(), with the per-draw decisions hoisted out of
     * the pixel loop and the common modulate/replace and src-alpha blend
     * written out. */
    const int zbuf = st->ztest && g_ctx.z;
    if (g_sw_fast && g_ctx.fb && g_fb_fmt == 3 && !st->clear && (!st->fog || st->through) && st->tex_enable && g_ctx.tex && !st->tex_linear &&
        !zbuf && st->tex_fmt != PSP_TPSM_DXT1 && st->tex_fmt != PSP_TPSM_DXT3 &&
        st->tex_fmt != PSP_TPSM_DXT5) {
        const uint32_t col = b->rgba;
        const int ta = st->tex_alpha;
        /* 0: generic tex_combine, 1: texel as is (alpha from col unless ta) */
        int comb = 0;
        if (!st->tex_double && st->tex_func == 0 && col == 0xFFFFFFFFu) comb = 1;       /* modulate by white */
        else if (!st->tex_double && st->tex_func == 3) comb = 2;                           /* replace */
        const int sa = st->blend && st->blend_op == 0 && st->blend_src == 2 && st->blend_dst == 3;
        const int tw = st->tex_w, th = st->tex_h;
        const int plain = st->tex_fmt == PSP_TPSM_8888 && !st->tex_swizzle;
        for (int y = cy0; y <= cy1; y++) {
            const float v = a->v + ((float)(y - a->y) + 0.5f) * dv;
            int ty = (int)v;
            if (v < 0 && (float)ty != v) ty--;
            ty = wrap(ty, th, st->tex_clamp_v);
            const uint8_t *trow = plain ? g_ctx.tex + (size_t)ty * g_ctx.rowb : NULL;
            uint8_t *dst = g_ctx.fb + ((size_t)y * g_fb_stride + (size_t)cx0) * 4u;
            for (int x = cx0; x <= cx1; x++, dst += 4) {
                const float u = a->u + ((float)(x - a->x) + 0.5f) * du;
                int tx = (int)u;
                if (u < 0 && (float)tx != u) tx--;
                uint32_t t;
                if (plain && (size_t)ty * g_ctx.rowb + (size_t)tw * 4u <= g_ctx.texlen) {
                    tx = wrap(tx, tw, st->tex_clamp_u); memcpy(&t, trow + (size_t)tx * 4u, 4);
                } else t = tex_fast(st, tx, ty);
                uint32_t c;
                if (comb == 1) c = ta ? t : (t | 0xFF000000u);
                else if (comb == 2) c = (t & 0x00FFFFFFu) | ((ta ? t : col) & 0xFF000000u);
                else c = tex_combine(st, t, col);
                if (st->atest && !alpha_pass(st, c)) continue;
                if (st->blend) {
                    uint32_t d; memcpy(&d, dst, 4);
                    if (sa) {
                        const int al = (int)A(c);
                        if (al == 255) { /* result is the source colour, alpha 255 */ }
                        else if (al == 0) c = d & 0x00FFFFFFu;
                        else {
                            const int ia = 255 - al;
                            const int r = mul8((int)R(c), al) + mul8((int)R(d), ia);
                            const int g = mul8((int)G(c), al) + mul8((int)G(d), ia);
                            const int bb = mul8((int)B(c), al) + mul8((int)B(d), ia);
                            c = rgba(r, g, bb, al);
                        }
                    } else c = blend(st, c, d);
                }
                memcpy(dst, &c, 4);
            }
        }
        return;
    }

    for (int y = cy0; y <= cy1; y++)
        for (int x = cx0; x <= cx1; x++)
            fragment(st, x, y, b->rgba, a->u + ((float)(x - a->x) + 0.5f) * du,
                     a->v + ((float)(y - a->y) + 0.5f) * dv, b->z, b->w);
}

static void sw_raster(int prim, const psp_vertex *v, int count, const psp_draw_state *st,
                      sw_clip *k) {
    switch (prim) {
    case PSP_PRIM_SPRITES:
        for (int i = 0; i + 1 < count; i += 2) sw_sprite(&v[i], &v[i + 1], st, k);
        break;
    case PSP_PRIM_TRIANGLES:
        for (int i = 0; i + 2 < count; i += 3) sw_tri(&v[i], &v[i + 1], &v[i + 2], st, k);
        break;
    case PSP_PRIM_TRIANGLE_STRIP:
        for (int i = 0; i + 2 < count; i++) sw_tri(&v[i], &v[i + 1], &v[i + 2], st, k);
        break;
    case PSP_PRIM_TRIANGLE_FAN:
        for (int i = 1; i + 1 < count; i++) sw_tri(&v[0], &v[i], &v[i + 1], st, k);
        break;
    default:
        break;                       /* points, lines: not yet */
    }
}

/* ---- row-band workers ---------------------------------------------------- */

/* A draw is split into horizontal bands, one per worker, and the call returns
 * only when every band is done, so draws still land in order. Bands are
 * disjoint rows, so no pixel has two writers. */
#if defined(PSPRECOMP_REAL_THREADS) && PSPRECOMP_REAL_THREADS
#include "hle/host_thread.h"

#define SW_MAX_WORKERS 8

static struct {
    host_mutex m;
    host_cond go, done;
    int n;                       /* workers, not counting the caller */
    uint64_t gen;
    int pending;
    int prim, count;
    const psp_vertex *v;
    const psp_draw_state *st;
    sw_clip band[SW_MAX_WORKERS + 1];
} g_pool;

#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86)
#include <immintrin.h>
static void cpu_relax(void) { _mm_pause(); }
#elif defined(__aarch64__)
static void cpu_relax(void) { __asm__ __volatile__("yield"); }
#else
static void cpu_relax(void) { }
#endif

static void *sw_worker(void *arg) {
    const int id = (int)(intptr_t)arg;
    uint64_t seen = 0;
    for (;;) {
        /* Draws come in thousands per frame: spin briefly before sleeping, so
         * the next one does not pay a wake-up. */
        for (int i = 0; i < 20000 && *(volatile uint64_t *)&g_pool.gen == seen; i++) cpu_relax();
        host_mutex_lock(&g_pool.m);
        while (g_pool.gen == seen) host_cond_wait(&g_pool.go, &g_pool.m);
        seen = g_pool.gen;
        host_mutex_unlock(&g_pool.m);
        sw_clip mine = g_pool.band[id];      /* a local copy: no shared cache line per fragment */
        sw_raster(g_pool.prim, g_pool.v, g_pool.count, g_pool.st, &mine);
        host_mutex_lock(&g_pool.m);
        g_pixels += mine.frags;
        if (--g_pool.pending == 0) host_cond_signal(&g_pool.done);
        host_mutex_unlock(&g_pool.m);
    }
    return NULL;
}

static int pool_start(void) {
    static int tried;
    if (tried) return g_pool.n;
    tried = 1;
    int n = 4;
    const char *e = getenv("PSPRECOMP_RASTER_THREADS");
    if (e) n = atoi(e);
    if (n > SW_MAX_WORKERS) n = SW_MAX_WORKERS;
    if (n < 0) n = 0;
    host_mutex_init(&g_pool.m);
    host_cond_init(&g_pool.go);
    host_cond_init(&g_pool.done);
    for (int i = 0; i < n; i++) {
        host_thread t;
        if (host_thread_create(&t, 64 * 1024, sw_worker, (void *)(intptr_t)(i + 1))) break;
        g_pool.n++;
    }
    return g_pool.n;
}

/* Rows a draw covers, for deciding whether splitting it is worth a handoff. */
static long draw_area(int prim, const psp_vertex *v, int count, int *ymin, int *ymax) {
    int x0 = 1 << 30, x1 = -(1 << 30), y0 = 1 << 30, y1 = -(1 << 30);
    for (int i = 0; i < count; i++) {
        if (v[i].x < x0) x0 = v[i].x;
        if (v[i].x > x1) x1 = v[i].x;
        if (v[i].y < y0) y0 = v[i].y;
        if (v[i].y > y1) y1 = v[i].y;
    }
    (void)prim;
    *ymin = y0; *ymax = y1;
    if (x0 < 0) x0 = 0;
    if (x1 > 479) x1 = 479;
    if (y0 < 0) y0 = 0;
    if (y1 > 271) y1 = 271;
    return x1 < x0 || y1 < y0 ? 0 : (long)(x1 - x0 + 1) * (y1 - y0 + 1);
}

static int sw_parallel(int prim, const psp_vertex *v, int count, const psp_draw_state *st,
                       const sw_clip *k) {
    int ymin, ymax;
    static long min_area = -1;
    if (min_area < 0) { const char *e = getenv("PSPRECOMP_RASTER_MIN"); min_area = e ? atol(e) : 1024; }
    if (draw_area(prim, v, count, &ymin, &ymax) < min_area || pool_start() == 0) return 0;
    if (ymin < k->y0) ymin = k->y0;
    if (ymax > k->y1) ymax = k->y1;
    const int parts = g_pool.n + 1, rows = ymax - ymin + 1;
    if (rows < parts * 4) return 0;
    for (int i = 0; i < parts; i++) {
        g_pool.band[i] = *k;
        g_pool.band[i].y0 = ymin + rows * i / parts;
        g_pool.band[i].y1 = ymin + rows * (i + 1) / parts - 1;
    }
    host_mutex_lock(&g_pool.m);
    g_pool.prim = prim; g_pool.v = v; g_pool.count = count; g_pool.st = st;
    g_pool.pending = g_pool.n;
    g_pool.gen++;
    host_cond_broadcast(&g_pool.go);
    host_mutex_unlock(&g_pool.m);
    sw_clip mine = g_pool.band[0];
    sw_raster(prim, v, count, st, &mine);
    host_mutex_lock(&g_pool.m);
    g_pixels += mine.frags;
    host_mutex_unlock(&g_pool.m);
    for (int i = 0; i < 20000 && *(volatile int *)&g_pool.pending; i++) cpu_relax();
    host_mutex_lock(&g_pool.m);
    while (g_pool.pending) host_cond_wait(&g_pool.done, &g_pool.m);
    host_mutex_unlock(&g_pool.m);
    return 1;
}
#else
static int sw_parallel(int prim, const psp_vertex *v, int count, const psp_draw_state *st,
                       const sw_clip *k) {
    (void)prim; (void)v; (void)count; (void)st; (void)k;
    return 0;
}
#endif

static void sw_draw(int prim, const psp_vertex *v, int count, const psp_draw_state *st) {
    static int env_done;
    if (!env_done) { env_done = 1; if (getenv("PSPRECOMP_NO_FAST")) g_sw_fast = 0; }   /* reference path, for diffing */
    if (!g_fb_addr || !g_fb_stride) return;
    const uint32_t bytes = g_fb_fmt == 3 ? 4u : 2u;
    g_ctx.fb = psp_mem_ptr(g_fb_addr, g_fb_stride * 272u * bytes);
    g_ctx.z = (st->zaddr && st->zbw > 0) ? psp_mem_ptr(st->zaddr, (uint32_t)st->zbw * 272u * 2u) : NULL;
    g_ctx.tex = NULL;
    g_ctx.has_pal = 0;
    if (st->tex_enable && st->tex_fmt < PSP_TPSM_DXT1 && st->tex_w > 0 && st->tex_h > 0 && st->tex_bw > 0) {
        g_ctx.rowb = (uint32_t)st->tex_bw * (uint32_t)TEX_BPP[st->tex_fmt] / 8;
        uint32_t rows = (uint32_t)st->tex_h;
        if (st->tex_swizzle) rows = (rows + 7u) & ~7u;
        g_ctx.texlen = g_ctx.rowb * rows;
        if (st->tex_host) { g_ctx.tex = (uint8_t *)st->tex_host; g_ctx.texlen = 0xFFFFFFFFu; }
        else if (g_ctx.rowb) {
            g_ctx.tex = psp_mem_ptr(st->tex_addr, g_ctx.texlen);
            /* A texture that runs off the end of VRAM (a 512-row buffer holding a
             * 272-row picture) cannot be mapped whole: map the longest prefix. */
            for (uint32_t i = 15; g_sw_fast && !g_ctx.tex && i >= 1; i--) {
                uint32_t r = (rows * i / 16 + 7u) & ~7u;
                if (r == 0) break;
                g_ctx.texlen = g_ctx.rowb * r;
                g_ctx.tex = psp_mem_ptr(st->tex_addr, g_ctx.texlen);
            }
        }
    }

    /* A palette texture looks its CLUT up per texel; expand it once per draw
     * when the draw is big enough to pay for it. */
    if (g_sw_fast && g_ctx.tex && st->clut && (st->tex_fmt == PSP_TPSM_T4 || st->tex_fmt == PSP_TPSM_T8)) {
        int x0 = 1 << 30, x1 = -(1 << 30), y0 = 1 << 30, y1 = -(1 << 30);
        for (int i = 0; i < count; i++) {
            if (v[i].x < x0) x0 = v[i].x;
            if (v[i].x > x1) x1 = v[i].x;
            if (v[i].y < y0) y0 = v[i].y;
            if (v[i].y > y1) y1 = v[i].y;
        }
        const int n = st->tex_fmt == PSP_TPSM_T4 ? 16 : 256;
        if (x1 >= x0 && (long)(x1 - x0) * (long)(y1 - y0) >= (long)n * 4) {
            for (int i = 0; i < n; i++) g_ctx.pal[i] = clut_entry(st, (uint32_t)i);
            g_ctx.has_pal = 1;
        }
    }

    sw_clip k = { st->sc_x0, st->sc_y0, st->sc_x1, st->sc_y1, 0 };
    if (k.x0 < 0) k.x0 = 0;
    if (k.y0 < 0) k.y0 = 0;
    if (k.x1 > 479) k.x1 = 479;
    if (k.y1 > 271) k.y1 = 271;
    if (k.x0 > k.x1 || k.y0 > k.y1) return;

    if (!sw_parallel(prim, v, count, st, &k)) { sw_raster(prim, v, count, st, &k); g_pixels += k.frags; }
}

static void sw_noop(void) { }

const psp_render_backend psp_render_software = {
    "software", sw_init, sw_shutdown, sw_target, sw_draw, sw_noop, sw_noop
};

/* ---- null backend -------------------------------------------------------- */

/* Draws nothing, and that is the point. During bring-up the question is
 * usually "did the game ask to draw" rather than "does it look right", and the
 * answer is clearer without pixels in the way. */

static int null_init(int w, int h) { (void)w; (void)h; return 0; }
static void null_target(uint32_t a, uint32_t s, int f) { (void)a; (void)s; (void)f; }
static void null_draw(int p, const psp_vertex *v, int n, const psp_draw_state *st) {
    (void)p; (void)v; (void)n; (void)st;
}
static void null_noop(void) { }

const psp_render_backend psp_render_null = {
    "null", null_init, null_noop, null_target, null_draw, null_noop, null_noop
};

/* ---- selection ----------------------------------------------------------- */

static const psp_render_backend *g_backend = &psp_render_software;

const psp_render_backend *psp_render_current(void) { return g_backend; }

void psp_render_vram_write(uint32_t addr, uint32_t stride, int fmt, int w, int h) {
    if (g_backend->vram_write) g_backend->vram_write(addr, stride, fmt, w, h);
}

int psp_render_select(const char *name) {
    static const psp_render_backend *const all[] = {
        &psp_render_software, &psp_render_null, &psp_render_gl
    };
    if (!name) return -1;
    for (size_t i = 0; i < sizeof all / sizeof all[0]; i++) {
        if (strcmp(all[i]->name, name) == 0) { g_backend = all[i]; return 0; }
    }
    return -1;                       /* unknown: keep the current backend */
}
