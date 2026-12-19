/* ReShadows -- window, launcher ("Kage" style) and in-game overlay.
 *
 *   reshadows [--data <dir>]
 *
 * One process, one window: the launcher starts the recompiled game in place
 * and the same window then shows it. */
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <psprecomp/hle.h>

#include <math.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#if !defined(_WIN32)
#include <unistd.h>
#endif

#include "game.h"
#include "prepare.h"
#include "input.h"
#include "text.h"

#define PSP_W 480
#define PSP_H 272

typedef enum { SCR_MAIN, SCR_CONTROLS, SCR_CAPTURE, SCR_GAME, SCR_PAUSE, SCR_SETTINGS } screen;

static const SDL_Color C_TEXT = {242, 240, 234, 255};
static const SDL_Color C_DIM = {139, 142, 153, 255};
static const SDL_Color C_FAINT = {90, 93, 104, 255};
static const SDL_Color C_RED = {200, 33, 29, 255};

static struct {
    SDL_Window *win;
    SDL_Renderer *r;
    SDL_Texture *frame;
    rs_font *f_title, *f_menu, *f_small;
    float font_h;            /* window height the fonts were baked for */
    char data[1024], fonts[1024], cfg[1024], settings[1024];
    int set_page, set_sel;   /* settings screen: 0 Grafica, 1 Audio e lingua */
    screen scr, back_to;
    int sel, ctl_sel, ctl_slot;
    int has_game;
    char status[256];
    Uint64 t0;
    char shot[1024];         /* debug: --shot <file.bmp> saves a frame and quits */
    int shot_frames;
    int shot_every;          /* debug: --shot-every N also saves <file>_NNNN.bmp every N frames */
    int shot_count;
    SDL_AtomicInt preparing;  /* 1 while the ISO is being prepared on a worker */
    char prep_iso[1024], prep_err[256];
} A;

static const char *main_items[] = {"Gioca", "Grafica", "Comandi", "Audio e lingua", "Esci"};
#define MAIN_N 5
static const char *pause_items[] = {"Riprendi", "Comandi", "Grafica", "Audio e lingua", "Esci dal gioco"};
#define PAUSE_N 5

/* ---------- drawing helpers ---------- */

static void fill(float x, float y, float w, float h, SDL_Color c) {
    SDL_SetRenderDrawColor(A.r, c.r, c.g, c.b, c.a);
    SDL_FRect rc = {x, y, w, h};
    SDL_RenderFillRect(A.r, &rc);
}

static void stroke(float x, float y, float w, float h, SDL_Color c) {
    SDL_SetRenderDrawColor(A.r, c.r, c.g, c.b, c.a);
    SDL_FRect rc = {x, y, w, h};
    SDL_RenderRect(A.r, &rc);
}

static void ensure_fonts(int h) {
    if (A.f_menu && A.font_h == (float)h) return;
    rs_font_free(A.f_title); rs_font_free(A.f_menu); rs_font_free(A.f_small);
    char reg[1100], bold[1100];
    snprintf(reg, sizeof reg, "%s/Inter-Regular.ttf", A.fonts);
    snprintf(bold, sizeof bold, "%s/Inter-SemiBold.ttf", A.fonts);
    float u = h / 1080.0f;
    A.f_title = rs_font_load(A.r, bold, 110 * u);
    A.f_menu = rs_font_load(A.r, reg, 40 * u);
    A.f_small = rs_font_load(A.r, reg, 26 * u);
    A.font_h = (float)h;
}

/* Background: near-black with slow diagonal ink strokes and a red edge. */
static void draw_background(int w, int h) {
    fill(0, 0, (float)w, (float)h, (SDL_Color){10, 11, 15, 255});
    float t = (SDL_GetTicks() - A.t0) / 1000.0f;
    float step = h / 9.0f;
    for (int i = -12; i < 24; i++) {
        float x = i * step + fmodf(t * 12.0f, step);
        SDL_SetRenderDrawColor(A.r, 18, 20, 27, 255);
        for (int k = 0; k < 3; k++) SDL_RenderLine(A.r, x + k, (float)h, x + k + h * 0.47f, 0);
    }
    fill(0, 0, 6.0f * h / 1080, (float)h, C_RED);
}

static void glyph_hint(float x, float y, rs_action act, const char *what) {
    rs_pad_family fam = rs_input_family();
    rs_binding *b = rs_input_binds(act);
    char s[128];
    if (fam == RS_PAD_KEYBOARD) /* menus answer to Enter/Backspace, not the game keys */
        snprintf(s, sizeof s, "[%s] %s", act == RS_ACT_CROSS ? "Invio" : "Backspace", what);
    else
        snprintf(s, sizeof s, "[%s] %s", rs_binding_label(b[0], fam), what);
    rs_text(A.f_small, x, y, s, C_DIM);
}

static void draw_hints(int w, int h, const char *accept, const char *back) {
    float u = h / 1080.0f, y = h - 80 * u, x = 110 * u;
    glyph_hint(x, y, RS_ACT_CROSS, accept);
    if (back) glyph_hint(x + 360 * u, y, RS_ACT_CIRCLE, back);
    char fam[96];
    snprintf(fam, sizeof fam, "Controller: %s", rs_family_name(rs_input_family()));
    rs_text(A.f_small, w - rs_text_width(A.f_small, fam) - 90 * u, y, fam, C_FAINT);
}

static void draw_menu(float x, float y, float w, const char **items, int n, int sel, float u) {
    float row = 74 * u;
    for (int i = 0; i < n; i++) {
        float ry = y + i * row;
        int active = (i == sel);
        if (active) fill(x, ry, w, row - 10 * u, C_RED);
        SDL_Color c = active ? C_TEXT : (i == n - 1 ? C_FAINT : (SDL_Color){185, 188, 198, 255});
        if (i == 0 && !A.has_game && A.scr == SCR_MAIN) c = C_FAINT;
        rs_text(A.f_menu, x + 26 * u, ry + (row - 10 * u - rs_font_height(A.f_menu)) / 2, items[i], c);
    }
}

/* ---------- settings ---------- */

static const char *const V_YESNO[] = {"No", "Sì"};
static const char *const V_SMOOTH[] = {"Nitido", "Morbido"};
static const char *const V_TEXF[] = {"Come l'originale", "Sempre morbido", "Sempre nitido"};
static const char *const V_REND[] = {"Software", "GPU (OpenGL)"};
static const char *const V_RES[] = {"1x (480x272)", "2x (960x544)", "3x (1440x816)", "4x (1920x1088)"};
static const char *const V_ASP[] = {"Originale (480:272)", "16:9", "21:9"};
static const char *const V_LANG[] = {"English", "Français", "Deutsch", "Español", "Italiano"};
static const int LANG_ID[] = {1, 2, 4, 3, 5};   /* PSP_SYSTEMPARAM language ids */
static const char *const V_VOL[] = {"0%", "10%", "20%", "30%", "40%", "50%", "60%", "70%", "80%", "90%", "100%"};

static struct { int fullscreen, smooth, texf, lang, volume, gpu, res, aspect; } S = {1, 1, 0, 4, 10, 1, 0, 0};   /* the GPU renderer is the default */

typedef struct { const char *key, *name, *help; const char *const *vals; int n; int *v; int page; } setting;
static const setting SETTINGS[] = {
    {"fullscreen", "Schermo intero", "Su Steam Deck resta a schermo intero.", V_YESNO, 2, &S.fullscreen, 0},
    {"smooth", "Filtro immagine", "Come viene ingrandita l'immagine della PSP.", V_SMOOTH, 2, &S.smooth, 0},
    {"texfilter", "Filtro texture", "Morbido sempre, nitido sempre, o come il gioco.", V_TEXF, 3, &S.texf, 0},
    {"renderer", "Rendering", "Software o scheda grafica. Vale dal prossimo avvio del gioco.", V_REND, 2, &S.gpu, 0},
    {"resolution", "Risoluzione interna", "Solo con la scheda grafica. Vale dal prossimo avvio del gioco.", V_RES, 4, &S.res, 0},
    {"format", "Formato", "Schermo largo (solo con la scheda grafica): l'immagine 3D si allarga, i menu restano centrati. Vale dal prossimo avvio del gioco.", V_ASP, 3, &S.aspect, 0},
    {"language", "Lingua del gioco", "Testi e voci del gioco. Vale dal prossimo avvio.", V_LANG, 5, &S.lang, 1},
    {"volume", "Volume", "Volume generale del gioco.", V_VOL, 11, &S.volume, 1},
};
#define SETTINGS_N ((int)(sizeof SETTINGS / sizeof SETTINGS[0]))

/* The game's face-button prompts follow the controller in use: the label of
 * the first binding of each PSP button, on that controller's family. PS pads
 * keep the original symbols. RS_PROMPTS=xbox|nintendo|psp forces a family
 * (test aid). */
static void update_prompts(void) {
    static const rs_action ACT[5] = { RS_ACT_CROSS, RS_ACT_CIRCLE, RS_ACT_SQUARE, RS_ACT_TRIANGLE, RS_ACT_START };
    rs_pad_family f = rs_input_family();
    const char *force = getenv("RS_PROMPTS");
    if (force) f = !SDL_strcmp(force, "xbox") ? RS_PAD_XBOX : !SDL_strcmp(force, "nintendo") ? RS_PAD_NINTENDO
                 : !SDL_strcmp(force, "psp") ? RS_PAD_PLAYSTATION : f;
    const char *labels[5] = { 0 };
    static char up[5][8];
    if (f != RS_PAD_PLAYSTATION)
        for (int i = 0; i < 5; i++) {
            const rs_binding *b = rs_input_binds(ACT[i]);
            for (int k = 0; k < RS_BINDS_PER_ACTION; k++) {
                const int key = b[k].kind == RS_BIND_KEY;
                if (b[k].kind == RS_BIND_NONE || key != (f == RS_PAD_KEYBOARD)) continue;
                const char *l = rs_binding_label(b[k], f);
                const size_t n = l ? SDL_strlen(l) : 99;
                if (n <= (i == 4 ? 7u : 3u)) {        /* the START pill is wider */
                    for (size_t c = 0; c <= n; c++) up[i][c] = i == 4 ? (char)SDL_toupper((unsigned char)l[c]) : l[c];
                    labels[i] = up[i];
                }
                break;
            }
        }
    char font[1100];
    snprintf(font, sizeof font, "%s/Inter-SemiBold.ttf", A.fonts);
    rs_game_set_prompts(labels, font);
}

static void settings_apply(void) {
    SDL_SetWindowFullscreen(A.win, S.fullscreen != 0);
    if (A.frame) SDL_SetTextureScaleMode(A.frame, S.smooth ? SDL_SCALEMODE_LINEAR : SDL_SCALEMODE_NEAREST);
    psp_ge_set_texture_filter(S.texf);
    psp_utility_set_language(LANG_ID[S.lang]);
    rs_game_set_volume((float)S.volume / 10.0f);
    rs_game_set_renderer(S.gpu, S.res + 1, S.aspect);
}

static void settings_save(void) {
    FILE *f = fopen(A.settings, "w");
    if (!f) return;
    for (int i = 0; i < SETTINGS_N; i++) fprintf(f, "%s=%d\n", SETTINGS[i].key, *SETTINGS[i].v);
    fclose(f);
}

/* Steam Deck (SteamDeck=1 or SteamOS): a fresh settings file starts at 3x (1440x816, shown at
 * 1280x725 on its 1280x800 panel). Only the defaults; anything in the file wins. */
static int on_steam_deck(void) {
    const char *e = getenv("SteamDeck");
    if (e && *e && strcmp(e, "0")) return 1;
    FILE *f = fopen("/etc/os-release", "r");
    if (!f) return 0;
    char l[128];
    int deck = 0;
    while (fgets(l, sizeof l, f)) if (!strncmp(l, "ID=", 3)) deck = !strncmp(l + 3, "steamos", 7) || !strncmp(l + 3, "\"steamos\"", 9);
    fclose(f);
    return deck;
}

static void settings_load(void) {
    if (on_steam_deck()) S.res = 2;   /* 16:10 is narrower than 480:272: the original format already fills the width */
    FILE *f = fopen(A.settings, "r");
    if (!f) return;
    char line[128];
    while (fgets(line, sizeof line, f)) {
        char *eq = strchr(line, '=');
        if (!eq) continue;
        *eq = 0;
        const int v = atoi(eq + 1);
        for (int i = 0; i < SETTINGS_N; i++)
            if (!strcmp(line, SETTINGS[i].key) && v >= 0 && v < SETTINGS[i].n) *SETTINGS[i].v = v;
    }
    fclose(f);
}

/* Index into SETTINGS of the k-th row on the current page, or -1. */
static int settings_row(int k) {
    for (int i = 0, seen = 0; i < SETTINGS_N; i++)
        if (SETTINGS[i].page == A.set_page && seen++ == k) return i;
    return -1;
}
static int settings_rows(void) {
    int n = 0;
    for (int i = 0; i < SETTINGS_N; i++) n += SETTINGS[i].page == A.set_page;
    return n;
}

static void draw_settings(int w, int h) {
    float u = h / 1080.0f;
    rs_text(A.f_small, 110 * u, 90 * u, A.set_page ? "AUDIO E LINGUA" : "GRAFICA", C_FAINT);
    float y0 = 190 * u, row = 74 * u;
    for (int k = 0, i; (i = settings_row(k)) >= 0; k++) {
        const setting *st = &SETTINGS[i];
        float y = y0 + k * row;
        int active = k == A.set_sel;
        if (active) fill(100 * u, y, w - 200 * u, row - 10 * u, C_RED);
        rs_text(A.f_menu, 126 * u, y + (row - 10 * u - rs_font_height(A.f_menu)) / 2, st->name, active ? C_TEXT : C_DIM);
        char val[96];
        SDL_snprintf(val, sizeof val, "<   %s   >", st->vals[*st->v]);
        rs_text(A.f_menu, w * 0.55f, y + (row - 10 * u - rs_font_height(A.f_menu)) / 2, val, active ? C_TEXT : C_DIM);
    }
    const int cur = settings_row(A.set_sel);
    if (cur >= 0) rs_text(A.f_small, 110 * u, y0 + settings_rows() * row + 30 * u, SETTINGS[cur].help, C_DIM);
    draw_hints(w, h, "Cambia", "Indietro");
}

static void open_settings(int page, screen back) {
    A.set_page = page;
    A.set_sel = 0;
    A.back_to = back;
    A.scr = SCR_SETTINGS;
}

/* ---------- preparing from the player's ISO ---------- */

static int SDLCALL prepare_thread(void *unused) {
    (void)unused;
    char err[256] = "";
    if (rs_prepare(A.prep_iso, A.data, err, sizeof err) == 0) err[0] = 0;
    SDL_strlcpy(A.prep_err, err, sizeof A.prep_err);
    SDL_SetAtomicInt(&A.preparing, 0);
    return 0;
}

static void SDLCALL iso_chosen(void *unused, const char *const *files, int filter) {
    (void)unused; (void)filter;
    if (!files || !files[0] || SDL_GetAtomicInt(&A.preparing)) return;
    SDL_strlcpy(A.prep_iso, files[0], sizeof A.prep_iso);
    A.prep_err[0] = 0;
    SDL_SetAtomicInt(&A.preparing, 1);
    SDL_Thread *t = SDL_CreateThread(prepare_thread, "prepare", NULL);
    if (t) SDL_DetachThread(t);
    else SDL_SetAtomicInt(&A.preparing, 0);
}

static void choose_iso(void) {
    static const SDL_DialogFileFilter f[] = { { "Immagine UMD (ISO)", "iso" } };
    SDL_ShowOpenFileDialog(iso_chosen, NULL, A.win, f, 1, NULL, false);
}

static void draw_main(int w, int h) {
    float u = h / 1080.0f;
    rs_text(A.f_small, 110 * u, 120 * u, "STATIC RECOMPILATION  ·  v0.1", C_FAINT);
    rs_text(A.f_title, 104 * u, 160 * u, "ReShadows", C_TEXT);
    rs_text(A.f_small, 110 * u, 300 * u, "Tenchu: Shadow Assassins  ·  ULES01237", C_DIM);
    draw_menu(100 * u, 420 * u, 640 * u, main_items, MAIN_N, A.sel, u);

    /* info panel */
    float px = w * 0.52f, py = 420 * u, pw = w - px - 100 * u, ph = 430 * u;
    fill(px, py, pw, ph, (SDL_Color){18, 20, 27, 255});
    stroke(px, py, pw, ph, (SDL_Color){34, 37, 50, 255});
    float tx = px + 36 * u, ty = py + 32 * u, lh = 46 * u;
    if (A.sel == 0) {
        if (SDL_GetAtomicInt(&A.preparing)) {
            int pct = rs_prepare_progress();
            if (pct < 0) pct = 0;
            char line[64];
            SDL_snprintf(line, sizeof line, "Preparazione in corso... %d%%", pct);
            rs_text(A.f_menu, tx, ty, line, C_TEXT);
            const float bw = pw - 72 * u;
            fill(tx, ty + 1.8f * lh, bw, 10 * u, (SDL_Color){34, 37, 50, 255});
            fill(tx, ty + 1.8f * lh, bw * (float)pct / 100.0f, 10 * u, C_RED);
            rs_text(A.f_small, tx, ty + 2.6f * lh, "Copio i file dalla tua ISO. Non serve altro.", C_DIM);
        } else {
            rs_text(A.f_menu, tx, ty, A.has_game ? "Pronto a giocare" : "Gioco non trovato", C_TEXT);
            rs_text(A.f_small, tx, ty + 1.6f * lh, A.has_game ? "La tua copia è stata verificata."
                                                          : "Premi Gioca e scegli la tua ISO (ULES01237).", C_DIM);
            rs_text(A.f_small, tx, ty + 2.6f * lh, A.prep_err[0] ? A.prep_err : "Il gioco parte in questa finestra.",
                    A.prep_err[0] ? C_RED : C_DIM);
        }
    } else if (A.sel == 1) {
        rs_text(A.f_menu, tx, ty, "Grafica", C_TEXT);
        rs_text(A.f_small, tx, ty + 1.6f * lh, "Schermo intero, filtro immagine e texture.", C_DIM);
        rs_text(A.f_small, tx, ty + 2.6f * lh, "Risoluzione interna e widescreen in arrivo.", C_DIM);
    } else if (A.sel == 2) {
        rs_text(A.f_menu, tx, ty, "Comandi", C_TEXT);
        rs_text(A.f_small, tx, ty + 1.6f * lh, "Rimappa ogni tasto, anche i tasti dorsali", C_DIM);
        rs_text(A.f_small, tx, ty + 2.6f * lh, "della Steam Deck (L4, L5, R4, R5).", C_DIM);
    } else if (A.sel == 3) {
        rs_text(A.f_menu, tx, ty, "Audio e lingua", C_TEXT);
        rs_text(A.f_small, tx, ty + 1.6f * lh, "Inglese, francese, tedesco, spagnolo, italiano.", C_DIM);
        rs_text(A.f_small, tx, ty + 2.6f * lh, "E il volume del gioco.", C_DIM);
    } else {
        rs_text(A.f_menu, tx, ty, "Esci", C_TEXT);
    }
    if (A.status[0]) rs_text(A.f_small, tx, py + ph - 60 * u, A.status, C_RED);
    draw_hints(w, h, "Seleziona", NULL);
}

static void draw_controls(int w, int h) {
    float u = h / 1080.0f;
    rs_text(A.f_small, 110 * u, 90 * u, "COMANDI", C_FAINT);
    char fam[96];
    snprintf(fam, sizeof fam, "Nomi dei tasti: %s", rs_family_name(rs_input_family()));
    rs_text(A.f_small, 110 * u, 130 * u, fam, C_DIM);
    float y0 = 190 * u, row = 44 * u;
    float cx[3] = {w * 0.42f, w * 0.60f, w * 0.78f};
    rs_text(A.f_small, cx[0], y0 - 46 * u, "Controller", C_FAINT);
    rs_text(A.f_small, cx[1], y0 - 46 * u, "Controller 2", C_FAINT);
    rs_text(A.f_small, cx[2], y0 - 46 * u, "Tastiera", C_FAINT);
    rs_pad_family fam_now = rs_input_family();
    rs_pad_family padfam = fam_now == RS_PAD_KEYBOARD ? RS_PAD_XBOX : fam_now;
    for (int a = 0; a < RS_ACT_COUNT; a++) {
        float y = y0 + a * row;
        int active = (a == A.ctl_sel);
        if (active) fill(100 * u, y - 4 * u, w - 200 * u, row - 4 * u, (SDL_Color){26, 28, 38, 255});
        rs_text(A.f_small, 120 * u, y, rs_action_name((rs_action)a), active ? C_TEXT : C_DIM);
        rs_binding *b = rs_input_binds((rs_action)a);
        for (int k = 0; k < RS_BINDS_PER_ACTION; k++) {
            int cur = active && k == A.ctl_slot;
            const char *lbl = (A.scr == SCR_CAPTURE && cur) ? "Premi un tasto..." : rs_binding_label(b[k], k == 2 ? RS_PAD_KEYBOARD : padfam);
            if (cur) fill(cx[k] - 12 * u, y - 4 * u, w * 0.17f, row - 4 * u, C_RED);
            rs_text(A.f_small, cx[k], y, lbl, cur ? C_TEXT : C_DIM);
        }
    }
    draw_hints(w, h, "Cambia", "Indietro");
    rs_text(A.f_small, w * 0.42f, h - 80 * u,
            rs_input_family() == RS_PAD_KEYBOARD ? "Home: predefiniti   ·   Canc: cancella"
                                                 : "Start: predefiniti   ·   Select: cancella", C_FAINT);
}

static void draw_game(int w, int h) {
    static uint32_t px[2560 * PSP_H * 4];       /* up to 4x internal scale, up to 21:9 (~2540 px wide) */
    const int gs = rs_game_scale() > 4 ? 4 : rs_game_scale();
    const int gw = rs_game_width() > 2560 ? 2560 : rs_game_width();   /* frame width: 480*S, wider with a widescreen format */
    static int frame_gs, frame_gw;
    if (A.frame && (frame_gs != gs || frame_gw != gw)) { SDL_DestroyTexture(A.frame); A.frame = NULL; }
    if (!A.frame) {
        frame_gs = gs; frame_gw = gw;
        A.frame = SDL_CreateTexture(A.r, SDL_PIXELFORMAT_ABGR8888, SDL_TEXTUREACCESS_STREAMING, gw, PSP_H * gs);
        SDL_SetTextureScaleMode(A.frame, S.smooth ? SDL_SCALEMODE_LINEAR : SDL_SCALEMODE_NEAREST);
        /* The PSP's display ignores the framebuffer's alpha (it is stencil). */
        SDL_SetTextureBlendMode(A.frame, SDL_BLENDMODE_NONE);
    }
    fill(0, 0, (float)w, (float)h, (SDL_Color){0, 0, 0, 255});
    if (rs_game_frame(px) == 0) {
        SDL_UpdateTexture(A.frame, NULL, px, gw * 4);
        const float fw = (float)gw / (float)gs;                      /* frame width in PSP-pixel units */
        float s = fminf((float)w / fw, (float)h / PSP_H);
        SDL_FRect dst = {(w - fw * s) / 2, (h - PSP_H * s) / 2, fw * s, PSP_H * s};
        SDL_RenderTexture(A.r, A.frame, NULL, &dst);
    } else {
        float u = h / 1080.0f;
        rs_text(A.f_menu, 110 * u, h - 160 * u, "Avvio in corso...", C_DIM);
    }
}

static void draw_pause(int w, int h) {
    float u = h / 1080.0f;
    SDL_SetRenderDrawBlendMode(A.r, SDL_BLENDMODE_BLEND);
    fill(0, 0, (float)w, (float)h, (SDL_Color){6, 7, 10, 210});
    fill(0, 0, 6 * u, (float)h, C_RED);
    rs_text(A.f_small, 110 * u, 300 * u, "PAUSA", C_FAINT);
    draw_menu(100 * u, 380 * u, 640 * u, pause_items, PAUSE_N, A.sel, u);
    draw_hints(w, h, "Seleziona", "Riprendi");
}

/* ---------- navigation ---------- */

typedef enum { NAV_NONE, NAV_UP, NAV_DOWN, NAV_LEFT, NAV_RIGHT, NAV_OK, NAV_BACK, NAV_START, NAV_SELECT, NAV_PAUSE } nav;

static nav nav_of(const SDL_Event *e) {
    if (e->type == SDL_EVENT_GAMEPAD_BUTTON_DOWN) {
        switch (e->gbutton.button) {
        case SDL_GAMEPAD_BUTTON_DPAD_UP: return NAV_UP;
        case SDL_GAMEPAD_BUTTON_DPAD_DOWN: return NAV_DOWN;
        case SDL_GAMEPAD_BUTTON_DPAD_LEFT: return NAV_LEFT;
        case SDL_GAMEPAD_BUTTON_DPAD_RIGHT: return NAV_RIGHT;
        case SDL_GAMEPAD_BUTTON_SOUTH: return NAV_OK;
        case SDL_GAMEPAD_BUTTON_EAST: return NAV_BACK;
        case SDL_GAMEPAD_BUTTON_START: return NAV_START;
        case SDL_GAMEPAD_BUTTON_BACK: return NAV_SELECT;
        case SDL_GAMEPAD_BUTTON_GUIDE: return NAV_PAUSE;
        default: return NAV_NONE;
        }
    }
    if (e->type == SDL_EVENT_GAMEPAD_AXIS_MOTION && e->gaxis.axis == SDL_GAMEPAD_AXIS_LEFTY) {
        static int held;
        int v = e->gaxis.value;
        if (held && v > -12000 && v < 12000) held = 0;
        else if (!held && v < -24000) { held = 1; return NAV_UP; }
        else if (!held && v > 24000) { held = 1; return NAV_DOWN; }
    }
    if (e->type == SDL_EVENT_KEY_DOWN) {
        switch (e->key.scancode) {
        case SDL_SCANCODE_UP: return NAV_UP;
        case SDL_SCANCODE_DOWN: return NAV_DOWN;
        case SDL_SCANCODE_LEFT: return NAV_LEFT;
        case SDL_SCANCODE_RIGHT: return NAV_RIGHT;
        case SDL_SCANCODE_RETURN: case SDL_SCANCODE_SPACE: return NAV_OK;
        case SDL_SCANCODE_BACKSPACE: return NAV_BACK;
        case SDL_SCANCODE_ESCAPE: return NAV_PAUSE;
        case SDL_SCANCODE_DELETE: return NAV_SELECT;
        case SDL_SCANCODE_HOME: return NAV_START;
        default: return NAV_NONE;
        }
    }
    return NAV_NONE;
}

static int handle(const SDL_Event *e) {
    if (A.scr == SCR_CAPTURE) {
        rs_binding b;
        if (e->type == SDL_EVENT_KEY_DOWN && e->key.scancode == SDL_SCANCODE_ESCAPE) { A.scr = SCR_CONTROLS; return 1; }
        if (rs_input_capture(e, &b)) {
            rs_input_binds((rs_action)A.ctl_sel)[A.ctl_slot] = b;
            rs_input_save(A.cfg);
            A.scr = SCR_CONTROLS;
        }
        return 1;
    }
    nav n = nav_of(e);
    if (n == NAV_NONE) return 1;
    switch (A.scr) {
    case SCR_MAIN:
        if (n == NAV_UP) A.sel = (A.sel + MAIN_N - 1) % MAIN_N;
        if (n == NAV_DOWN) A.sel = (A.sel + 1) % MAIN_N;
        if (n == NAV_OK) {
            if (A.sel == 0) {
                if (SDL_GetAtomicInt(&A.preparing)) { /* busy */ }
                else if (!A.has_game) choose_iso();
                else if (rs_game_start(A.data) == 0) A.scr = SCR_GAME;
            } else if (A.sel == 1) open_settings(0, SCR_MAIN);
            else if (A.sel == 2) { A.back_to = SCR_MAIN; A.scr = SCR_CONTROLS; A.ctl_sel = A.ctl_slot = 0; }
            else if (A.sel == 3) open_settings(1, SCR_MAIN);
            else if (A.sel == 4) return 0;
        }
        if (n == NAV_PAUSE && e->type == SDL_EVENT_KEY_DOWN) return 0;
        break;
    case SCR_SETTINGS: {
        const int rows = settings_rows(), i = settings_row(A.set_sel);
        if (n == NAV_UP) A.set_sel = (A.set_sel + rows - 1) % rows;
        if (n == NAV_DOWN) A.set_sel = (A.set_sel + 1) % rows;
        if (i >= 0 && (n == NAV_LEFT || n == NAV_RIGHT || n == NAV_OK)) {
            const setting *st = &SETTINGS[i];
            *st->v = (*st->v + (n == NAV_LEFT ? st->n - 1 : 1)) % st->n;
            settings_apply();
            settings_save();
        }
        if (n == NAV_BACK || n == NAV_PAUSE) { A.scr = A.back_to; A.sel = 0; }
        break;
    }
    case SCR_CONTROLS:
        if (n == NAV_UP) A.ctl_sel = (A.ctl_sel + RS_ACT_COUNT - 1) % RS_ACT_COUNT;
        if (n == NAV_DOWN) A.ctl_sel = (A.ctl_sel + 1) % RS_ACT_COUNT;
        if (n == NAV_LEFT) A.ctl_slot = (A.ctl_slot + RS_BINDS_PER_ACTION - 1) % RS_BINDS_PER_ACTION;
        if (n == NAV_RIGHT) A.ctl_slot = (A.ctl_slot + 1) % RS_BINDS_PER_ACTION;
        if (n == NAV_OK) A.scr = SCR_CAPTURE;
        if (n == NAV_SELECT) { rs_input_binds((rs_action)A.ctl_sel)[A.ctl_slot] = (rs_binding){0}; rs_input_save(A.cfg); }
        if (n == NAV_START) { rs_input_defaults(); rs_input_save(A.cfg); }
        if (n == NAV_BACK || n == NAV_PAUSE) { A.scr = A.back_to; A.sel = 0; }
        break;
    case SCR_GAME:
        if (n == NAV_PAUSE) { A.scr = SCR_PAUSE; A.sel = 0; }
        break;
    case SCR_PAUSE:
        if (n == NAV_UP) A.sel = (A.sel + PAUSE_N - 1) % PAUSE_N;
        if (n == NAV_DOWN) A.sel = (A.sel + 1) % PAUSE_N;
        if (n == NAV_BACK || n == NAV_PAUSE) A.scr = SCR_GAME;
        if (n == NAV_OK) {
            if (A.sel == 0) A.scr = SCR_GAME;
            else if (A.sel == 1) { A.back_to = SCR_PAUSE; A.scr = SCR_CONTROLS; A.ctl_sel = A.ctl_slot = 0; }
            else if (A.sel == 2) open_settings(0, SCR_PAUSE);
            else if (A.sel == 3) open_settings(1, SCR_PAUSE);
            else return 0;
        }
        break;
    default: break;
    }
    return 1;
}

/* ---------- main ---------- */

static void default_paths(int argc, char **argv) {
    const char *base = SDL_GetBasePath();
    snprintf(A.data, sizeof A.data, "%swork", base ? base : "");
#if !defined(_WIN32)
    {   /* an AppImage (or any read-only install) cannot hold the prepared game: use the per-user dir */
        if (getenv("APPIMAGE") || (base && access(base, W_OK) != 0)) {
            char *pd = SDL_GetPrefPath("gomualbe", "ReShadows");
            if (pd) { snprintf(A.data, sizeof A.data, "%swork", pd); SDL_free(pd); }
        }
    }
#endif
    snprintf(A.fonts, sizeof A.fonts, "%sassets/fonts", base ? base : "");
    for (int i = 1; i + 1 < argc; i++) {
        if (!strcmp(argv[i], "--data")) SDL_strlcpy(A.data, argv[i + 1], sizeof A.data);
        if (!strcmp(argv[i], "--fonts")) SDL_strlcpy(A.fonts, argv[i + 1], sizeof A.fonts);
        if (!strcmp(argv[i], "--shot")) { SDL_strlcpy(A.shot, argv[i + 1], sizeof A.shot); A.shot_frames = 90; }
        if (!strcmp(argv[i], "--shot-frames")) A.shot_frames = SDL_atoi(argv[i + 1]);
        if (!strcmp(argv[i], "--shot-every")) A.shot_every = SDL_atoi(argv[i + 1]);
        if (!strcmp(argv[i], "--screen")) {
            if (!strcmp(argv[i + 1], "controls")) A.scr = SCR_CONTROLS;
            if (!strcmp(argv[i + 1], "game")) A.scr = SCR_GAME;
            if (!strcmp(argv[i + 1], "graphics")) { A.scr = SCR_SETTINGS; A.set_page = 0; }
            if (!strcmp(argv[i + 1], "audio")) { A.scr = SCR_SETTINGS; A.set_page = 1; }
        }
    }
    char *pref = SDL_GetPrefPath("gomualbe", "ReShadows");
    snprintf(A.cfg, sizeof A.cfg, "%scontrols.cfg", pref ? pref : "");
    snprintf(A.settings, sizeof A.settings, "%ssettings.cfg", pref ? pref : "");
    SDL_free(pref);
}

/* reshadows --prepare <iso> [--data dir]: the same preparation, headless, for
 * recomplauncher and scripts. Exit code 0 on success. */
static int prepare_cli(int argc, char **argv) {
    for (int i = 1; i + 1 < argc; i++) {
        if (strcmp(argv[i], "--prepare")) continue;
        default_paths(argc, argv);
        char err[256];
        if (rs_prepare(argv[i + 1], A.data, err, sizeof err) != 0) { fprintf(stderr, "prepare: %s\n", err); return 1; }
        fprintf(stderr, "prepare: ok, game ready in %s\n", A.data);
        return 0;
    }
    return -1;
}

int main(int argc, char **argv) {
    { const int rc = prepare_cli(argc, argv); if (rc >= 0) return rc; }
    SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI_STEAMDECK, "1"); /* back buttons when Steam Input is off */
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD)) { fprintf(stderr, "SDL: %s\n", SDL_GetError()); return 1; }
    default_paths(argc, argv);
    rs_input_init();
    rs_input_load(A.cfg);

    A.win = SDL_CreateWindow("ReShadows", 1280, 800, SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY | SDL_WINDOW_FULLSCREEN);
    A.r = SDL_CreateRenderer(A.win, NULL);
    if (!A.win || !A.r) { fprintf(stderr, "SDL: %s\n", SDL_GetError()); return 1; }
    SDL_SetRenderVSync(A.r, 1);
    SDL_SetRenderDrawBlendMode(A.r, SDL_BLENDMODE_BLEND);
    SDL_HideCursor();
    settings_load();
    settings_apply();
    A.has_game = rs_game_available(A.data);
    A.t0 = SDL_GetTicks();
    if (A.shot[0]) SDL_SetWindowFullscreen(A.win, false);
    if (A.scr == SCR_GAME && (!A.has_game || rs_game_start(A.data) != 0)) A.scr = SCR_MAIN;

    for (int run = 1, was_preparing = 0; run;) {
        {   /* a preparation that just finished may have made the game playable */
            const int now = SDL_GetAtomicInt(&A.preparing);
            if (was_preparing && !now) A.has_game = rs_game_available(A.data);
            was_preparing = now;
        }
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            if (e.type == SDL_EVENT_QUIT) run = 0;
            rs_input_event(&e);
            if (e.type == SDL_EVENT_KEY_DOWN && e.key.scancode == SDL_SCANCODE_F11)
            { S.fullscreen = !(SDL_GetWindowFlags(A.win) & SDL_WINDOW_FULLSCREEN);
                SDL_SetWindowFullscreen(A.win, S.fullscreen != 0); settings_save(); }
            else if (run) run = handle(&e);
        }
        if (A.scr == SCR_GAME) {
            uint32_t b; uint8_t ax, ay;
            rs_input_poll(&b, &ax, &ay);
            rs_game_input(b, ax, ay);
            update_prompts();
        } else if (rs_game_running()) {
            rs_game_input(0, 128, 128); /* menus own the controller */
        }
        int w, h;
        SDL_GetRenderOutputSize(A.r, &w, &h);
        ensure_fonts(h);
        if (rs_game_running()) draw_game(w, h);
        else draw_background(w, h);
        if (A.scr == SCR_MAIN) draw_main(w, h);
        else if (A.scr == SCR_SETTINGS) {
            if (rs_game_running()) fill(0, 0, (float)w, (float)h, (SDL_Color){6, 7, 10, 230});
            draw_settings(w, h);
        }
        else if (A.scr == SCR_CONTROLS || A.scr == SCR_CAPTURE) {
            if (rs_game_running()) fill(0, 0, (float)w, (float)h, (SDL_Color){6, 7, 10, 230});
            draw_controls(w, h);
        } else if (A.scr == SCR_PAUSE) draw_pause(w, h);
        if (A.shot[0] && A.shot_every > 0 && ++A.shot_count % A.shot_every == 0) {
            char path[1100];
            SDL_snprintf(path, sizeof path, "%s_%04d.bmp", A.shot, A.shot_count / A.shot_every);
            SDL_Surface *sf = SDL_RenderReadPixels(A.r, NULL);
            if (sf) { SDL_SaveBMP(sf, path); SDL_DestroySurface(sf); }
        }
        if (A.shot[0] && --A.shot_frames == 0) {
            SDL_Surface *sf = SDL_RenderReadPixels(A.r, NULL);
            if (sf) { SDL_SaveBMP(sf, A.shot); SDL_DestroySurface(sf); }
            if (rs_game_running()) rs_game_debug_dump();
            run = 0;
        }
        SDL_RenderPresent(A.r);
    }
    fflush(stdout);
    _Exit(0); /* the game's threads are not unwound */
}
