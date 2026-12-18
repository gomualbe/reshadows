#include <stdlib.h>
#include "game.h"

#include <psprecomp/cpu.h>
#include <psprecomp/ctors.h>
#include <psprecomp/hle.h>
#include <psprecomp/mem.h>
#include <psprecomp/module.h>
#include <psprecomp/render.h>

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
    psp_io_set_root(g_data);   /* disc0:/X maps to <data>/disc/X */
    {   /* saves live with the user's settings, never beside the game data */
        const char *env = getenv("RS_SAVE_DIR");
        char *pref = env ? NULL : SDL_GetPrefPath("gomualbe", "ReShadows");
        char dir[1024];
        SDL_snprintf(dir, sizeof dir, "%s%s", env ? env : (pref ? pref : ""), env ? "" : "savedata");
        SDL_free(pref);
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
 * mixes them. The game's blocking output already paces itself on the host
 * clock; the queue cap only keeps drift from growing into latency. */
#define RS_AUDIO_CH 8
static SDL_AudioStream *g_astream[RS_AUDIO_CH];
static float g_volume = 1.0f;

static FILE *g_adump;    /* RS_AUDIO_DUMP=file: raw s16 stereo, channel byte first, for checking */

static void audio_sink(int ch, const int16_t *stereo, uint32_t frames) {
    if (g_adump) { uint8_t c = (uint8_t)ch; uint32_t n = frames; fwrite(&c, 1, 1, g_adump); fwrite(&n, 4, 1, g_adump); fwrite(stereo, 4, frames, g_adump); }
    if (ch < 0 || ch >= RS_AUDIO_CH || !g_astream[ch]) return;
    const int cap = 44100 * 4 / 5;                     /* 200 ms of stereo s16 */
    if (SDL_GetAudioStreamQueued(g_astream[ch]) > cap) SDL_ClearAudioStream(g_astream[ch]);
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

int rs_game_start(const char *data) {
    if (SDL_GetAtomicInt(&g_running)) return 0;
    audio_open();
    SDL_strlcpy(g_data, data, sizeof g_data);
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
    fprintf(stderr, "vblanks %llu\n", (unsigned long long)psp_display_vblanks());
    psp_ge_profile_dump(stderr);
}

int rs_game_running(void) { return SDL_GetAtomicInt(&g_running); }
int rs_game_frame(uint32_t *px) { return rs_game_running() ? psp_display_read(px) : -1; }
/* RS_AUTOPRESS=1: a test aid for unattended runs. Taps START, then CROSS,
 * for a few frames every two seconds, so a run walks through menus. */
void rs_game_input(uint32_t b, uint8_t ax, uint8_t ay) {
    static int auto_on = -1;
    static unsigned n;
    if (auto_on < 0) auto_on = getenv("RS_AUTOPRESS") != NULL;
    if (auto_on) {
        unsigned k = n++ % 120u;
        if (k < 6) b |= ((n / 120u) & 1u) ? 0x4000u : 0x0008u;
    }
    psp_ctrl_set(b, ax, ay);
}
