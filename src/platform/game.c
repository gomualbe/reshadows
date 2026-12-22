#include <stdlib.h>
#include "game.h"
#include "atrac_ffmpeg.h"
#include "mpeg_ffmpeg.h"
#include "text.h"

#include <psprecomp/cpu.h>
#include <psprecomp/ctors.h>
#include <psprecomp/hle.h>
#include <psprecomp/mem.h>
#include <psprecomp/module.h>
#include <psprecomp/render.h>
#include <psprecomp/render_gl.h>

#include <SDL3/SDL.h>
#include <stdio.h>
#include <string.h>

void psp_recomp_register(void); /* generated ts_register.c */

/* BOOT.BIN (ULES01237) relocated ahead of time by `allegrexrecomp relocate`
 * to the standard user base: a flat image (text, data, bss). */
#define RS_BASE        0x08804000u
#define RS_ENTRY_OFF   0x001E8B14u /* module_start */
#define RS_MODINFO_OFF 0x0038EE8Cu /* SceModuleInfo */
#define RS_TEXT_END    0x0038E428u
#define RS_IMAGE_SIZE  0x00469230u

static char g_data[1024];
static SDL_AtomicInt g_running;

static void image_path(char *out, size_t n, const char *data) {
    snprintf(out, n, "%s/boot_reloc.elf", data);
}

void rs_user_dir(char *out, size_t n) {
    const char *rl = SDL_getenv("RECOMPLAUNCHER_DATA");
    if (rl && *rl) {
        SDL_snprintf(out, n, "%s/user/", rl);
        SDL_CreateDirectory(out);
        return;
    }
    char *pref = SDL_GetPrefPath("gomualbe", "ReShadows");
    SDL_strlcpy(out, pref ? pref : "", n);
    SDL_free(pref);
}

int rs_game_available(const char *data) {
#ifdef RS_NO_GAME
    (void)data;
    return 0;   /* built without the recompiled code */
#endif
    char p[1100];
    image_path(p, sizeof p, data);
    SDL_PathInfo info;
    return SDL_GetPathInfo(p, &info) && info.size == RS_IMAGE_SIZE;
}

static int load_image(const char *path, psp_module *m) {
    size_t n = 0;
    void *buf = SDL_LoadFile(path, &n);
    if (!buf || n != RS_IMAGE_SIZE) { SDL_free(buf); return -1; }
    psp_mem_map_module(RS_BASE, RS_IMAGE_SIZE);
    int rc = psp_mem_write_block(RS_BASE, buf, RS_IMAGE_SIZE);
    SDL_free(buf);
    if (rc != 0) return -1;
    memset(m, 0, sizeof *m);
    m->base = RS_BASE;
    m->image_end = RS_BASE + RS_IMAGE_SIZE;
    m->entry = RS_BASE + RS_ENTRY_OFF;
    m->gp = psp_read32(RS_BASE + RS_MODINFO_OFF + 32);
    uint32_t t;
    int count;
    if (psp_ctors_find(RS_BASE + 0x41C000u, RS_BASE + 0x41C680u, RS_BASE, RS_BASE + RS_TEXT_END, &t, &count) == 0) {
        m->ctors = t;
        m->nctors = count;
    }
    return 0;
}

static int SDLCALL boot_thread(void *unused) {
    (void)unused;
    char img[1100];
    image_path(img, sizeof img, g_data);
    psp_module m;
    if (psp_mem_init() != 0 || load_image(img, &m) != 0) {
        fprintf(stderr, "ReShadows: cannot load %s\n", img);
        SDL_SetAtomicInt(&g_running, 0);
        return 1;
    }
    psp_cpu_reset();
    psp_hle_init();
    psp_sysmem_set_heap(RS_BASE + RS_IMAGE_SIZE, 0);  /* above text+data+bss */
    psp_threadman_set_pacing(getenv("RS_NOPACE") == NULL);
    psp_ge_set_async(1);       /* the GE draws beside the game, as on hardware */
    { const char *w = getenv("RS_WATCH_WRITE"); if (w) psp_mem_watch_write((uint32_t)strtoul(w, NULL, 16)); }
    { const char *w = getenv("RS_WATCH_READ"); if (w) psp_mem_watch_read((uint32_t)strtoul(w, NULL, 16)); }
    psp_io_set_root(g_data);   /* disc0:/X maps to <data>/disc/X */
    {   /* saves live with the user's settings, never beside the game data */
        const char *env = getenv("RS_SAVE_DIR");
        char dir[1024];
        if (env) SDL_strlcpy(dir, env, sizeof dir);
        else { rs_user_dir(dir, sizeof dir); SDL_strlcat(dir, "savedata", sizeof dir); }
        psp_savedata_set_root(dir);
    }
    psp_recomp_register();
    fprintf(stderr, "ReShadows: entry 0x%08X, %d constructors\n", m.entry, m.nctors);
    psp_module_start_args(&m, "disc0:/PSP_GAME/SYSDIR/EBOOT.BIN");
    for (;;) psp_threadman_yield(); /* the game's own threads do the rest */
    return 0;
}

/* ---- audio ---------------------------------------------------------------
 * One SDL stream per PSP audio channel, all bound to the default device, which
 * mixes them. The game's blocking output paces itself on the host clock, never
 * more than two buffers ahead, which one late frame uses up. So a stream that
 * starts or has run dry gets AUDIO_LEAD ms of silence first; the queue cap only
 * keeps drift from growing into latency. */
#define RS_AUDIO_CH 8
#define AUDIO_LEAD 60
#define AUDIO_MAX 250
#define AUDIO_BYTES(ms) (44100 * (ms) / 1000 * 4)          /* stereo s16 */
static Uint64 g_aput[RS_AUDIO_CH];     /* when each channel last got samples */
static SDL_AtomicInt g_agaps;          /* times a playing channel ran dry */
static SDL_AudioStream *g_astream[RS_AUDIO_CH];
static float g_volume = 1.0f;

static FILE *g_adump;    /* RS_AUDIO_DUMP=file: raw s16 stereo, channel byte first, for checking */

static void audio_sink(int ch, const int16_t *stereo, uint32_t frames) {
    if (g_adump) { uint8_t c = (uint8_t)ch; uint32_t n = frames; fwrite(&c, 1, 1, g_adump); fwrite(&n, 4, 1, g_adump); fwrite(stereo, 4, frames, g_adump); }
    if (ch < 0 || ch >= RS_AUDIO_CH || !g_astream[ch]) return;
    const int queued = SDL_GetAudioStreamQueued(g_astream[ch]);
    const Uint64 now = SDL_GetTicks();
    if (queued > AUDIO_BYTES(AUDIO_MAX)) SDL_ClearAudioStream(g_astream[ch]);
    if (queued <= 0) {
        static const int16_t silence[AUDIO_BYTES(AUDIO_LEAD) / 2];
        if (g_aput[ch] && now - g_aput[ch] < 500) {
            const int n = SDL_AddAtomicInt(&g_agaps, 1) + 1;
            if (n == 1 || n == 10 || n == 100 || n == 1000)
                fprintf(stderr, "audio: channel %d ran dry (%d so far, %u ms after its last samples)\n", ch, n, (unsigned)(now - g_aput[ch]));
        }
        SDL_PutAudioStreamData(g_astream[ch], silence, sizeof silence);
    }
    g_aput[ch] = now;
    SDL_PutAudioStreamData(g_astream[ch], stereo, (int)(frames * 4));
}

void rs_game_set_volume(float v) {
    g_volume = v < 0 ? 0 : v > 1 ? 1 : v;
    for (int i = 0; i < RS_AUDIO_CH; i++) if (g_astream[i]) SDL_SetAudioStreamGain(g_astream[i], g_volume);
}

static void audio_open(void) {
    const char *dump = getenv("RS_AUDIO_DUMP");
    if (dump && (g_adump = fopen(dump, "wb")) != NULL) psp_audio_set_sink(audio_sink);
    if (getenv("RS_MUTE")) return;
    if (!SDL_WasInit(SDL_INIT_AUDIO) && !SDL_InitSubSystem(SDL_INIT_AUDIO)) {
        fprintf(stderr, "audio: %s\n", SDL_GetError());
        return;
    }
    const SDL_AudioSpec spec = { SDL_AUDIO_S16, 2, 44100 };
    SDL_AudioDeviceID dev = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec);
    if (!dev) { fprintf(stderr, "audio: %s\n", SDL_GetError()); return; }
    for (int i = 0; i < RS_AUDIO_CH; i++) {
        g_astream[i] = SDL_CreateAudioStream(&spec, NULL);
        if (g_astream[i]) {
            SDL_SetAudioStreamGain(g_astream[i], g_volume);
            SDL_BindAudioStream(dev, g_astream[i]);
        }
    }
    psp_audio_set_sink(audio_sink);
}

/* ---- in-game button prompts -------------------------------------------------
 * The game draws its button prompts from small T4 textures, in a row in its
 * memory: a 32x32 one for menus and text, and two larger ones (up, pressed) for
 * the action prompts, which alternate. Each large one is used with its own
 * palette or with a shared highlight palette, and the content hash covers both.
 * The button's outline is kept and the symbol inside is replaced with the label
 * of the control bound on the controller in use. */

enum { SYM_CROSS, SYM_CIRCLE, SYM_SQUARE, SYM_TRIANGLE, SYM_START, SYM_L, SYM_R, SYM_N };
static const struct { uint32_t hash; uint8_t sym; } PROMPT_TEX[] = {
    /* small, highlighted;  up, highlighted;  pressed, highlighted */
    { 0x0BD55EC8u, SYM_CIRCLE },   { 0x4A663363u, SYM_CIRCLE },   { 0xA611188Bu, SYM_CIRCLE },
    { 0x1A847968u, SYM_CIRCLE },   { 0xAA196113u, SYM_CIRCLE },   { 0xD04DDBD1u, SYM_CIRCLE },
    { 0x69E04EA5u, SYM_CROSS },    { 0x990DA0C8u, SYM_CROSS },    { 0x96F945D4u, SYM_CROSS },
    { 0x9946B0C2u, SYM_CROSS },    { 0x505A8CB1u, SYM_CROSS },    { 0xA3F21B3Bu, SYM_CROSS },
    { 0xC6D50661u, SYM_TRIANGLE }, { 0xC294BD88u, SYM_TRIANGLE }, { 0xA1A044A1u, SYM_TRIANGLE },
    { 0x59D0AD07u, SYM_TRIANGLE }, { 0x7ADEDE90u, SYM_TRIANGLE }, { 0x5B7C9927u, SYM_TRIANGLE },
    { 0x763482CBu, SYM_SQUARE },   { 0x8C3077F3u, SYM_SQUARE },   { 0x9BB28D7Eu, SYM_SQUARE },
    { 0x6973E081u, SYM_SQUARE },   { 0x7E8C8BAEu, SYM_SQUARE },   { 0xAC9007BDu, SYM_SQUARE },
    { 0x19FD5502u, SYM_L },        { 0x4CDF3D46u, SYM_L },        { 0x44C7E4AEu, SYM_L },
    { 0xC1C90894u, SYM_L },
    { 0xA0556DFBu, SYM_R },        { 0x8AC169B0u, SYM_R },        { 0x5F4750CBu, SYM_R },
    { 0xF9BFF239u, SYM_R },
    { 0x883530C9u, SYM_START },    /* 64x32 pill */
};

static SDL_Mutex *g_pmx;
static char g_plabel[SYM_N][8];
static char g_pfont[1024];
#define PCACHE 40       /* at least every PROMPT_TEX entry */
static struct { uint32_t hash; uint32_t px[64 * 32]; } g_pcache[PCACHE];
static int g_pcache_n;

static int prompt_sym(uint32_t hash) {
    for (size_t i = 0; i < sizeof PROMPT_TEX / sizeof PROMPT_TEX[0]; i++)
        if (PROMPT_TEX[i].hash && PROMPT_TEX[i].hash == hash) return PROMPT_TEX[i].sym;
    return -1;
}

/* The symbol inside a 32x32 button: the bright shapes that are small and near
 * the middle, which the outline (and the button's lower edge) are not. Writes
 * its bounding box, returns 0 when there is none. */
static int prompt_symbol(const uint32_t *px, int box[4]) {
    unsigned char seen[32 * 32] = {0};
    int stack[32 * 32], found = 0;
    for (int s = 0; s < 32 * 32; s++) {
        if (seen[s] || (px[s] & 0xFF) < 96) continue;
        int n = 0, x0 = 31, y0 = 31, x1 = 0, y1 = 0;
        stack[n++] = s; seen[s] = 1;
        while (n) {
            const int i = stack[--n], x = i & 31, y = i >> 5;
            if (x < x0) x0 = x;
            if (x > x1) x1 = x;
            if (y < y0) y0 = y;
            if (y > y1) y1 = y;
            for (int dy = -1; dy <= 1; dy++) for (int dx = -1; dx <= 1; dx++) {
                const int nx = x + dx, ny = y + dy, k = ny * 32 + nx;
                if (nx < 0 || ny < 0 || nx > 31 || ny > 31 || seen[k] || (px[k] & 0xFF) < 96) continue;
                seen[k] = 1; stack[n++] = k;
            }
        }
        const int cx = (x0 + x1) / 2, cy = (y0 + y1) / 2;
        if (x1 - x0 > 13 || y1 - y0 > 13 || cx < 9 || cx > 22 || cy < 9 || cy > 22) continue;
        if (!found) { box[0] = x0; box[1] = y0; box[2] = x1; box[3] = y1; found = 1; continue; }
        if (x0 < box[0]) box[0] = x0;
        if (y0 < box[1]) box[1] = y0;
        if (x1 > box[2]) box[2] = x1;
        if (y1 > box[3]) box[3] = y1;
    }
    return found;
}

/* ---- button names in the texts ----------------------------------------------
 * The guide's sentences name a button with one character: "Press the × button". The texts are UTF-16, read once in one
 * block that stays where it is, so each of those characters is remembered and rewritten when the labels change. A label
 * longer than one character ("R4") does not fit: the PSP symbol stays. */
#define TEXT_SYMS 1024
static const uint16_t TEXT_CH[4] = { 0x00D7, 0x25CB, 0x25A1, 0x25B3 };   /* in SYM_ order: × ○ □ △ */
static struct { uint32_t addr; uint16_t now; uint8_t sym; } g_tsym[TEXT_SYMS];
static int g_tsym_n;

static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }
static uint16_t text_label(int sym) {      /* with g_pmx held */
    const char *l = g_plabel[sym];
    return l[0] > 0x20 && !l[1] ? (uint16_t)l[0] : TEXT_CH[sym];
}
static int text_sym(uint16_t c) { for (int i = 0; i < 4; i++) if (c == TEXT_CH[i]) return i; return -1; }
static int is_text(uint16_t c) { return (c >= 0x20 && c < 0x250) || c == '\n' || c == 0x2019 || text_sym(c) >= 0; }

/* Up to 4 characters on one side, as far as the end of the string: how many, or -1 if they are not text. */
static int text_side(const uint8_t *d, uint32_t n, uint32_t i, int step) {
    int k = 0;
    for (int64_t j = (int64_t)i + step; k < 4 && j >= 0 && j + 1 < (int64_t)n; j += step, k++) {
        const uint16_t c = rd16(d + j);
        if (!c) break;
        if (!is_text(c)) return -1;
    }
    return k;
}

static void text_read(uint32_t addr, uint8_t *d, uint32_t n) {
    if (addr & 1) return;
    SDL_LockMutex(g_pmx);
    int kept = 0;                                         /* what this block overwrites is gone */
    for (int i = 0; i < g_tsym_n; i++) if (g_tsym[i].addr < addr || g_tsym[i].addr >= addr + n) g_tsym[kept++] = g_tsym[i];
    g_tsym_n = kept;
    for (uint32_t i = 0; i + 1 < n && g_tsym_n < TEXT_SYMS; i += 2) {
        const int s = text_sym(rd16(d + i));
        if (s < 0) continue;
        const int l = text_side(d, n, i, -2), r = text_side(d, n, i, 2);
        if (l < 0 || r < 0 || l + r < 4) continue;
        const uint16_t c = text_label(s);
        g_tsym[g_tsym_n].addr = addr + i; g_tsym[g_tsym_n].sym = (uint8_t)s; g_tsym[g_tsym_n].now = c;
        g_tsym_n++;
    }
    for (int i = kept; i < g_tsym_n; i++) {               /* after the search, which looks at the original characters */
        const uint32_t o = g_tsym[i].addr - addr;
        d[o] = (uint8_t)g_tsym[i].now; d[o + 1] = (uint8_t)(g_tsym[i].now >> 8);
    }
    SDL_UnlockMutex(g_pmx);
}

static void text_relabel(void) {           /* with g_pmx held */
    for (int i = 0; i < g_tsym_n; i++) {
        uint8_t *p = psp_mem_ptr(g_tsym[i].addr, 2);
        const uint16_t c = text_label(g_tsym[i].sym);
        if (!p || rd16(p) != g_tsym[i].now) continue;     /* the memory holds something else now */
        p[0] = (uint8_t)c; p[1] = (uint8_t)(c >> 8);
        g_tsym[i].now = c;
    }
}

/* Runs on the GE thread, once per texture until the labels change. */
static const uint32_t *prompt_override(uint32_t hash, int w, int h, const uint32_t *orig) {
    const int sym = prompt_sym(hash);
    if (sym < 0 || w * h > 64 * 32) return NULL;
    char label[8], font[1024];
    SDL_LockMutex(g_pmx);
    SDL_strlcpy(label, g_plabel[sym], sizeof label);
    SDL_strlcpy(font, g_pfont, sizeof font);
    SDL_UnlockMutex(g_pmx);
    if (!label[0]) return NULL;
    if (g_pcache_n >= PCACHE) return NULL;
    uint32_t *out = g_pcache[g_pcache_n].px;
    unsigned char cov[64 * 32], in[64 * 32] = {0}, txt[64 * 32] = {0};   /* in: the symbol's area */
    for (int i = 0; i < w * h; i++) cov[i] = (uint8_t)(orig[i] & 0xFF);
#define BRIGHT(xx, yy) ((orig[(yy) * w + (xx)] & 0xFF) >= 96)
    float cap;
    int dx = 0, dy = 0;                                    /* label centre, from the texture's */
    if (sym == SYM_START) {
        /* Pill: on each row, clear between the left and right outline strokes. */
        int rows = 0, inner_w = 0;
        for (int y = 0; y < h; y++) {
            int l = 0, r = w - 1;
            while (l < w && !BRIGHT(l, y)) l++;
            while (l < w && BRIGHT(l, y)) l++;
            while (r >= 0 && !BRIGHT(r, y)) r--;
            while (r >= 0 && BRIGHT(r, y)) r--;
            if (r - l < 8) continue;                      /* outline's top/bottom or empty */
            for (int x = l; x <= r; x++) { cov[y * w + x] = 0; in[y * w + x] = 1; }
            rows++;
            if (r - l + 1 > inner_w) inner_w = r - l + 1;
        }
        if (rows < 4) return NULL;
        cap = (float)rows * 0.55f;
        const float fit = (float)inner_w * 0.85f / (0.72f * (float)SDL_strlen(label));
        if (cap > fit) cap = fit;
    } else {
        if (w != 32 || h != 32) return NULL;
        int b[4];
        if (!prompt_symbol(orig, b)) return NULL;
        /* Clear the symbol with its soft edge, but not the outline next to it. */
        for (int y = b[1] - 1; y <= b[3] + 1; y++)
            for (int x = b[0] - 1; x <= b[2] + 1; x++) {
                const int inside = x >= b[0] && x <= b[2] && y >= b[1] && y <= b[3];
                if (inside || !BRIGHT(x, y)) { cov[y * w + x] = 0; in[y * w + x] = 1; }
            }
        const int cy = (b[1] + b[3]) / 2;
        int x = b[2] + 1;
        while (x < w - 1 && !BRIGHT(x, cy)) x++;
        const float r_in = (float)x - (float)(b[0] + b[2] + 1) / 2 - 0.5f;     /* room to the outline */
        if (r_in < 5.0f) return NULL;
        cap = r_in * (SDL_strlen(label) > 1 ? 0.75f : 1.05f);
        dx = (b[0] + b[2] + 1) / 2 - w / 2;
        dy = (b[1] + b[3] + 1) / 2 - h / 2;
    }
#undef BRIGHT
    if (rs_text_gray(font, cap, label, txt, w, h) != 0) return NULL;
    /* The texture's alpha shapes the button: a soft shadow outside the outline,
     * a translucent disc inside, the symbol opaque. Keep it, with the disc's
     * alpha where the symbol was and the label opaque. */
    uint32_t disc = 255;
    for (int i = 0; i < w * h; i++) if (in[i] && orig[i] >> 24 < disc) disc = orig[i] >> 24;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            const int i = y * w + x, tx = x - dx, ty = y - dy;
            const uint32_t t = tx >= 0 && tx < w && ty >= 0 && ty < h ? txt[ty * w + tx] : 0;
            const uint32_t v = t > cov[i] ? t : cov[i];
            uint32_t a = in[i] ? disc : orig[i] >> 24;
            if (a < t) a = t;
            out[i] = a << 24 | v << 16 | v << 8 | v;
        }
    g_pcache[g_pcache_n++].hash = hash;
    return out;
}

void rs_game_set_prompts(const char *const labels[7], const char *font_path) {
    if (!g_pmx) g_pmx = SDL_CreateMutex();
    int changed = 0;
    SDL_LockMutex(g_pmx);
    for (int i = 0; i < SYM_N; i++) {
        const char *l = labels[i] ? labels[i] : "";
        if (SDL_strlen(l) >= sizeof g_plabel[i]) l = "";
        if (SDL_strcmp(g_plabel[i], l) != 0) { SDL_strlcpy(g_plabel[i], l, sizeof g_plabel[i]); changed = 1; }
    }
    if (font_path && SDL_strcmp(g_pfont, font_path) != 0) { SDL_strlcpy(g_pfont, font_path, sizeof g_pfont); changed = 1; }
    if (changed) text_relabel();
    SDL_UnlockMutex(g_pmx);
    if (changed) {
        g_pcache_n = 0;   /* the GE thread re-asks after the hook is set again */
        psp_ge_set_tex_override(prompt_override);
    }
}

static void gl_setup(void);
int rs_game_start(const char *data) {
    if (SDL_GetAtomicInt(&g_running)) return 0;
    if (!g_pmx) g_pmx = SDL_CreateMutex();
    psp_io_set_read_hook(text_read);
    audio_open();
    rs_atrac_ffmpeg_init(data);
    rs_mpeg_ffmpeg_init(data);
    SDL_strlcpy(g_data, data, sizeof g_data);
    gl_setup();
    SDL_SetAtomicInt(&g_running, 1);
    SDL_PropertiesID props = SDL_CreateProperties();
    SDL_SetPointerProperty(props, SDL_PROP_THREAD_CREATE_ENTRY_FUNCTION_POINTER, (void *)boot_thread);
    SDL_SetStringProperty(props, SDL_PROP_THREAD_CREATE_NAME_STRING, "psp-boot");
    SDL_SetNumberProperty(props, SDL_PROP_THREAD_CREATE_STACKSIZE_NUMBER, 16 << 20);
    SDL_Thread *t = SDL_CreateThreadWithProperties(props);
    SDL_DestroyProperties(props);
    if (!t) { SDL_SetAtomicInt(&g_running, 0); return -1; }
    SDL_DetachThread(t);
    return 0;
}

void rs_game_debug_dump(void) {
    fprintf(stderr, "--- HLE call counts ---\n");
    psp_hle_dump_counts(stderr, 40);
    psp_hle_dump_recent(stderr);
    fprintf(stderr, "audio gaps %d\n", SDL_GetAtomicInt(&g_agaps));
    fprintf(stderr, "vblanks %llu\n", (unsigned long long)psp_display_vblanks());
    psp_ge_profile_dump(stderr);
}

int rs_game_running(void) { return SDL_GetAtomicInt(&g_running); }
/* RS_RENDERER=gl: the GE draws on the GPU. The context lives in a hidden window on this (the main)
 * thread; the GE thread only records, psp_gl_frame() below executes it. RS_GL_SCALE=n renders at n x. */
static SDL_Window *g_glwin; static SDL_GLContext g_glctx;
static int g_gl, g_pref_gpu, g_pref_scale = 1, g_pref_aspect;
/* The settings screen's choice; RS_RENDERER / RS_GL_SCALE (test aids) win when set. Read at game start. */
void rs_game_set_renderer(int gpu, int scale, int aspect) { g_pref_gpu = gpu; g_pref_scale = scale < 1 ? 1 : scale; g_pref_aspect = aspect; }
static void *gl_proc(const char *n) { return (void *)SDL_GL_GetProcAddress(n); }
static void gl_setup(void) {
    const char *r = getenv("RS_RENDERER");
    if (r ? SDL_strcmp(r, "gl") != 0 : !g_pref_gpu) return;
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
#ifdef __APPLE__
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_FLAGS, SDL_GL_CONTEXT_FORWARD_COMPATIBLE_FLAG);
#endif
    SDL_Window *w = SDL_CreateWindow("ReShadows GL", 64, 64, SDL_WINDOW_OPENGL | SDL_WINDOW_HIDDEN);
    SDL_GLContext c = w ? SDL_GL_CreateContext(w) : NULL;
    if (!c || !SDL_GL_MakeCurrent(w, c)) { fprintf(stderr, "gl: no context (%s), staying on software\n", SDL_GetError()); return; }
    g_glwin = w; g_glctx = c;
    const char *sc = getenv("RS_GL_SCALE");
    if (psp_gl_attach(gl_proc, sc ? SDL_atoi(sc) : g_pref_scale) != 0) { fprintf(stderr, "gl: missing functions, staying on software\n"); return; }
    { static const char *const ASP[] = {"", "16:9", "21:9"};   /* the settings screen's "Formato"; RS_ASPECT wins */
      const char *ra = getenv("RS_ASPECT");
      psp_gl_set_aspect(ra ? ra : ASP[g_pref_aspect >= 0 && g_pref_aspect < 3 ? g_pref_aspect : 0]); }
    psp_render_select("gl");
    g_gl = 1;
}

int rs_game_scale(void) { return g_gl ? psp_gl_scale() : 1; }
int rs_game_width(void) { return g_gl ? psp_gl_width() : 480; }
int rs_game_frame(uint32_t *px) {
    if (!rs_game_running()) return -1;
    /* The window's own SDL renderer (OpenGL on Linux) shares this thread and makes its context current; take ours back. */
    if (g_gl && SDL_GL_GetCurrentContext() != g_glctx) SDL_GL_MakeCurrent(g_glwin, g_glctx);
    return g_gl ? psp_gl_frame(px) : psp_display_read(px);
}
/* RS_AUTOPRESS=1: a test aid for unattended runs. Taps START, then CROSS,
 * for a few frames every two seconds, so a run walks through menus. */
/* RS_INPUT_SCRIPT=<file>: a test aid. Lines "<frame> <BUTTON> [frames]" press
 * a PSP button (CROSS CIRCLE SQUARE TRIANGLE START SELECT UP DOWN LEFT RIGHT
 * L R) at that host frame, for 6 frames unless given; '#' starts a comment. */
#define SCRIPT_MAX 512
static struct { unsigned at, len; uint32_t mask; int ax, ay; } g_script[SCRIPT_MAX];
static int g_script_n = -1;

static uint32_t button_mask(const char *n) {
    static const struct { const char *n; uint32_t m; } T[] = {
        {"SELECT", 0x0001}, {"START", 0x0008}, {"UP", 0x0010}, {"RIGHT", 0x0020}, {"DOWN", 0x0040},
        {"LEFT", 0x0080}, {"L", 0x0100}, {"R", 0x0200}, {"TRIANGLE", 0x1000}, {"CIRCLE", 0x2000},
        {"CROSS", 0x4000}, {"SQUARE", 0x8000},
    };
    for (size_t i = 0; i < sizeof T / sizeof T[0]; i++) if (!SDL_strcasecmp(n, T[i].n)) return T[i].m;
    return 0;
}

static void script_read(const char *path) {
    g_script_n = 0;
    FILE *f = path ? fopen(path, "r") : NULL;
    if (!f) return;
    char line[128];
    while (g_script_n < SCRIPT_MAX && fgets(line, sizeof line, f)) {
        char *h = strchr(line, '#');
        if (h) *h = 0;
        unsigned at, len = 6;
        char name[16];
        int sx = 128, sy = 128;
        int k = sscanf(line, "%u %15s %u", &at, name, &len);
        if (k >= 2 && !SDL_strcasecmp(name, "STICK")) {   /* "<frame> STICK x y [frames]", 0..255, 128 = centre */
            unsigned l2 = 6;
            if (sscanf(line, "%u %*s %d %d %u", &at, &sx, &sy, &l2) < 3) continue;
            g_script[g_script_n].at = at; g_script[g_script_n].len = l2; g_script[g_script_n].mask = 0;
            g_script[g_script_n].ax = sx; g_script[g_script_n].ay = sy; g_script_n++;
            continue;
        }
        if (k < 2 || !button_mask(name)) continue;
        g_script[g_script_n].ax = g_script[g_script_n].ay = -1;
        g_script[g_script_n].at = at;
        g_script[g_script_n].len = len;
        g_script[g_script_n].mask = button_mask(name);
        g_script_n++;
    }
    fclose(f);
}

void rs_game_pause(int on) {
    static int was;
    if (on != was) psp_threadman_pause(was = on);
}

/* RS_LIVE=<dir>: the game waits, frozen, for <dir>/cmd.txt: "RUN <frames> [shot every]", optionally
 * "TRACE <vblanks>" (logs the drawing), and input lines as in RS_INPUT_SCRIPT, whose frame numbers
 * count from this step (frames are the game's vblanks, so the host's speed does not matter). It runs that long, writes
 * <dir>/s_<frame>.bmp shots (always one at the end), then <dir>/done.txt, and freezes again. */
static unsigned g_in_frame;
static const char *live(void) {   /* RS_LIVE's folder, or NULL */
    static const char *dir;
    if (!dir) { dir = getenv("RS_LIVE"); if (!dir) dir = ""; }
    return *dir ? dir : NULL;
}
int rs_game_live(char *shot, size_t n) {
    const char *dir = live();
    static unsigned left, every, ran, base;
    static int ending;
    if (!dir || !rs_game_running()) return 0;
    char p[600];
    if (left) {
        const unsigned t = (unsigned)psp_display_vblanks() - base, was = ran;
        if (t == was) return 0;
        ran = t < left ? t : left;
        const int due = ran == left || (every && ran / every != was / every);
        if (ran == left) left = 0;
        if (left == 0) { rs_game_pause(1); ending = 3; }   /* let the last frame reach the screen first */
        else if (due) { SDL_snprintf(shot, n, "%s/s_%05u.bmp", dir, ran / every * every); return 1; }
        return 0;
    }
    if (ending) {
        if (--ending == 1) { SDL_snprintf(shot, n, "%s/s_%05u.bmp", dir, ran); return 1; }
        if (ending == 0) {
            SDL_snprintf(p, sizeof p, "%s/done.txt", dir);
            FILE *f = fopen(p, "w");
            if (f) { fprintf(f, "%u\n", g_in_frame); fclose(f); }
        }
        return 0;
    }
    rs_game_pause(1);
    SDL_snprintf(p, sizeof p, "%s/cmd.txt", dir);
    FILE *f = fopen(p, "r");
    if (!f) return 0;
    char line[128];
    unsigned run = 0;
    every = 0;
    while (fgets(line, sizeof line, f)) {
        int k;
        sscanf(line, "RUN %u %u", &run, &every);
        if (sscanf(line, "TRACE %d", &k) == 1) psp_ge_trace_next(k);   /* log that many vblanks of drawing */
    }
    fclose(f);
    script_read(p);
    remove(p);
    left = run; ran = 0; base = (unsigned)psp_display_vblanks();
    for (int i = 0; i < g_script_n; i++) g_script[i].at += base;
    if (left) rs_game_pause(0);
    return 0;
}

void rs_game_input(uint32_t b, uint8_t ax, uint8_t ay) {
    static int auto_on = -1;
    static unsigned n;
    if (auto_on < 0) auto_on = getenv("RS_AUTOPRESS") != NULL;
    if (g_script_n < 0) script_read(getenv("RS_INPUT_SCRIPT"));
    /* RS_SHOT_GUEST: script time is guest frames (x2: scripts are written in 60 Hz host frames),
     * so two renderers see the same input on the same game frame. */
    const unsigned now = psp_display_shot_every() ? psp_display_guest_frames() * 2u : g_in_frame;
    for (int i = 0; i < g_script_n; i++)
        if (now >= g_script[i].at && now < g_script[i].at + g_script[i].len) {
            b |= g_script[i].mask;
            if (g_script[i].ax >= 0) { ax = (uint8_t)g_script[i].ax; ay = (uint8_t)g_script[i].ay; }
        }
    if (live()) g_in_frame = (unsigned)psp_display_vblanks(); else g_in_frame++;
    {   /* RS_DUMP_GUEST=a,b,c: write RAM to RS_DUMP_PREFIX<n>.bin at those guest frames (debug) */
        static const char *dl; static unsigned last;
        if (!dl) dl = getenv("RS_DUMP_GUEST") ? getenv("RS_DUMP_GUEST") : "";
        unsigned g = psp_display_guest_frames();
        if (*dl && g != last) {
            last = g;
            const char *q = dl;
            while (*q) {
                unsigned v = (unsigned)strtoul(q, (char **)&q, 10);
                if (v == g) {
                    char fn[512]; const char *pf = getenv("RS_DUMP_PREFIX");
                    snprintf(fn, sizeof fn, "%s%u.bin", pf ? pf : "ram", g);
                    FILE *df = fopen(fn, "wb");
                    if (df) { fwrite(psp_mem_ptr(0x08000000u, 0x2000000u), 1, 0x2000000u, df); fclose(df); }
                }
                if (*q == ',') q++; else if (*q) break;
            }
        }
    }
    if (auto_on) {
        unsigned k = n++ % 120u;
        if (k < 6) b |= ((n / 120u) & 1u) ? 0x4000u : 0x0008u;
    }
    psp_ctrl_set(b, ax, ay);
}
