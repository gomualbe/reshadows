/* psprecomp — sceDisplay.
 *
 * The PSP's display is a framebuffer address plus a pixel format, scanned out
 * at ~59.94 Hz. There is no blitting and no compositing: a game writes pixels
 * (usually via the GE) and tells sceDisplay where they are.
 *
 * That makes this small but pivotal — it is the first point in bring-up where
 * a recompiled game produces something you can *look at*. psp_display_capture()
 * exists for exactly that: dump whatever the game currently considers the
 * front buffer, and compare it against the same frame from an emulator.
 */

#include "psprecomp/hle.h"
#include "psprecomp/render.h"
#include "psprecomp/render_gl.h"

#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <time.h>

#define PSP_SCREEN_W 480
#define PSP_SCREEN_H 272

/* Pixel formats, as passed to sceDisplaySetFrameBuf. */
#define PSP_DISPLAY_PIXEL_FORMAT_565  0
#define PSP_DISPLAY_PIXEL_FORMAT_5551 1
#define PSP_DISPLAY_PIXEL_FORMAT_4444 2
#define PSP_DISPLAY_PIXEL_FORMAT_8888 3

static uint32_t g_fb_addr;
static uint32_t g_fb_width;      /* in pixels, the stride -- usually 512 */
static uint32_t g_fb_format;
static uint32_t g_mode, g_mode_w, g_mode_h;
static uint64_t g_vblank_count;

void psp_display_reset(void) {
    g_fb_addr = 0;
    g_fb_width = 512;
    g_fb_format = PSP_DISPLAY_PIXEL_FORMAT_8888;
    g_mode = 0;
    g_mode_w = PSP_SCREEN_W;
    g_mode_h = PSP_SCREEN_H;
    g_vblank_count = 0;
}

/* Opt-in 60 fps (RS_FPS=60). The recompiled game reads these through the
 * `imm_var` hints (config/hints.toml): its frame step (1/30 s = 0x3D08xxxx,
 * lui half only) and the "minimum vblanks per frame" its graphics object is
 * built with (2). Defaults are the original values, so 30 fps is unchanged. */
uint32_t psp_dt_hi = 0x3D080000u;
uint32_t psp_min_vblank = 2;
uint32_t psp_anim_hi = 0x3F800000u;   /* 1.0f: animation time step per frame */
/* Widescreen (RS_ASPECT, GL renderer; psp_gl_set_aspect): the 480/272 aspect (0x3FE1E1E2) the game builds with
 * lui/ori at three sites (camera object, graphics context, perspective call). Defaults = original. */
uint32_t psp_aspect_hi = 0x3FE10000u, psp_aspect_lo = 0xE1E2u;

/* Test aid: RS_SHOT_GUEST=N saves the shown frame every N guest frames (calls to
 * sceDisplaySetFrameBuf) as <RS_SHOT_PREFIX>_NNNN.ppm, so two renderers can be
 * compared frame for frame whatever the host's frame rate. */
static unsigned g_shot_every, g_setfb_n;
static char g_shot_prefix[512];
unsigned psp_display_guest_frames(void) { return g_setfb_n; }
unsigned psp_display_shot_every(void) { return g_shot_every; }

void psp_display_init(void) {
    const char *e = getenv("RS_FPS");
    const char *sg = getenv("RS_SHOT_GUEST");
    g_shot_every = sg ? (unsigned)atoi(sg) : 0;
    const char *sp = getenv("RS_SHOT_PREFIX");
    snprintf(g_shot_prefix, sizeof g_shot_prefix, "%s", sp ? sp : "shotg");
    if (e && atoi(e) >= 60) { psp_dt_hi = 0x3C880000u; psp_min_vblank = 1; psp_anim_hi = 0x3F000000u; }
    psp_display_reset();
}

uint64_t psp_display_vblanks(void) { return g_vblank_count; }
uint32_t psp_display_framebuffer(void) { return g_fb_addr; }
void psp_display_info(uint32_t *a, uint32_t *s, uint32_t *f) { *a = g_fb_addr; *s = g_fb_width; *f = g_fb_format; }

/* Write the current framebuffer as a binary PPM. Returns 0 on success, -1 if
 * no framebuffer has been set yet (which is itself worth knowing during
 * bring-up: the game never got as far as showing anything). */
int psp_display_capture(const char *path) {
    static uint32_t px[PSP_SCREEN_W * PSP_SCREEN_H];
    if (psp_display_read(px) != 0) return -1;

    FILE *f = fopen(path, "wb");
    if (!f) return -1;
    fprintf(f, "P6\n%d %d\n255\n", PSP_SCREEN_W, PSP_SCREEN_H);
    for (int i = 0; i < PSP_SCREEN_W * PSP_SCREEN_H; i++) {
        const uint32_t c = px[i];
        uint8_t rgb[3] = { (uint8_t)c, (uint8_t)(c >> 8), (uint8_t)(c >> 16) };
        fwrite(rgb, 1, 3, f);            /* PPM is RGB; alpha is dropped */
    }
    fclose(f);
    return 0;
}

/* The front buffer, converted, for a window or a capture. Read while the game
 * runs: a frame being drawn into the *back* buffer is never seen, which is the
 * point of the game double-buffering. */
int psp_display_read(uint32_t *out) {
    const uint32_t addr = g_fb_addr, stride = g_fb_width, fmt = g_fb_format;
    if (!addr) return -1;
    const int bpp = (fmt == PSP_DISPLAY_PIXEL_FORMAT_8888) ? 4 : 2;
    for (int y = 0; y < PSP_SCREEN_H; y++) {
        for (int x = 0; x < PSP_SCREEN_W; x++) {
            uint32_t at = addr + (uint32_t)(y * (int)stride + x) * (uint32_t)bpp;
            uint32_t px = (bpp == 4) ? psp_read32(at) : psp_read16(at);
            out[y * PSP_SCREEN_W + x] = psp_color_expand(px, (int)fmt) | 0xFF000000u;  /* alpha is stencil, never shown */
        }
    }
    return 0;
}

/* ---- the calls ----------------------------------------------------------- */

static void trace_fps(int which);
static void hle_SetMode(void) {
    g_mode   = psp_arg(0);
    g_mode_w = psp_arg(1);
    g_mode_h = psp_arg(2);
    psp_ret(SCE_KERNEL_ERROR_OK);
}

static void hle_SetFrameBuf(void) {
    /* (topaddr, bufferwidth, pixelformat, sync) */
    trace_fps(1);
    g_fb_addr   = psp_arg(0);
    g_fb_width  = psp_arg(1);
    g_fb_format = psp_arg(2);
    if (!g_fb_width) g_fb_width = 512;
    g_setfb_n++;
    if (g_shot_every && g_setfb_n % g_shot_every == 0) {
        char path[640];
        snprintf(path, sizeof path, "%s_%04u.ppm", g_shot_prefix, g_setfb_n / g_shot_every);
        if (!strcmp(psp_render_current()->name, "gl")) psp_gl_shot(path);
        else psp_display_capture(path);
    }
    psp_render_current()->present();   /* GPU backends: this is the frame boundary */
    psp_ret(SCE_KERNEL_ERROR_OK);
}

/* There is no scanout, so a vblank wait does not wait for one: it bumps the
 * counter and gives the CPU away. A game's main loop is usually
 * `render(); WaitVblank();`, which means this counter is the frame number --
 * the most useful single number to have during bring-up, because it tells you
 * whether the game is looping or stuck -- and the yield is what lets the
 * threads that feed that loop run. */
static void hle_GetVcount(void) { psp_ret((uint32_t)g_vblank_count); }
static void hle_GetFramePerSec(void) { psp_cpu.f[0] = 59.9400599f; }

static uint64_t g_nvb, g_nfb;
static void trace_fps(int which) {
    static int on = -1; static uint64_t t0;
    if (on < 0) on = getenv("RS_TRACE_FPS") != NULL;
    if (!on) return;
    if (which) g_nfb++; else g_nvb++;
    uint64_t now = (uint64_t)clock() * 1000 / CLOCKS_PER_SEC;
    if (now - t0 >= 2000) { fprintf(stderr, "fps: vblankwaits=%llu setfb=%llu per %llums\n", (unsigned long long)g_nvb, (unsigned long long)g_nfb, (unsigned long long)(now - t0)); g_nvb = g_nfb = 0; t0 = now; }
}
static void hle_WaitVblank(void) {
    trace_fps(0);
    g_vblank_count++;
    /* A frame boundary is the guest asking for time to pass, so it is the third
     * point where an interrupt is delivered (src/hle/intrman.c) -- and, on one
     * CPU, the most natural place to hand the CPU over. */
    psp_threadman_frame_wait();
    psp_ret(SCE_KERNEL_ERROR_OK);
}

void psp_display_register(void) {
    psp_hle_register(0x0E20F177, "sceDisplay", "sceDisplaySetMode",           hle_SetMode);
    psp_hle_register(0x289D82FE, "sceDisplay", "sceDisplaySetFrameBuf",       hle_SetFrameBuf);
    psp_hle_register(0x36CDFADE, "sceDisplay", "sceDisplayWaitVblank",        hle_WaitVblank);
    psp_hle_register(0x46F186C3, "sceDisplay", "sceDisplayWaitVblankStartCB", hle_WaitVblank);
    psp_hle_register(0x984C27E7, "sceDisplay", "sceDisplayWaitVblankStart",   hle_WaitVblank);
    psp_hle_register(0x9C6EAAD7, "sceDisplay", "sceDisplayGetVcount",         hle_GetVcount);
    psp_hle_register(0xDBA6C4C4, "sceDisplay", "sceDisplayGetFramePerSec",    hle_GetFramePerSec);
}
