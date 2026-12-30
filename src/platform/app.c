/* ReShadows -- window, launcher ("Kage" style) and in-game overlay.
 *
 *   reshadows [--data <dir>]
 *
 * One process, one window: the launcher starts the recompiled game in place
 * and the same window then shows it.
 *
 * Menu input: every device (gamepad, keyboard, mouse/trackpad, touch) feeds one
 * navigation stream (uinput.c) or the hit list built while drawing: widgets are
 * registered with the very rectangle they are drawn with, so clicking and
 * drawing can never disagree. Debug: RS_UI_SCRIPT=<file> injects scripted
 * events (uiscript.c), RS_UI_LOG=1 prints every navigation step. */
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <psprecomp/hle.h>

#include <math.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#if defined(_WIN32)
#include <io.h>
#else
#include <unistd.h>
#include <signal.h>
#include <fcntl.h>
#if defined(__GLIBC__) || defined(__APPLE__)
#include <execinfo.h>
#define RS_HAVE_BACKTRACE 1
#endif
#endif

#include "game.h"
#include "i18n.h"
#include "prepare.h"
#include "build.h"
#include "input.h"
#include "text.h"
#include "uinput.h"
#include "uiscript.h"

#define PSP_W 480
#define PSP_H 272

typedef enum { SCR_MAIN, SCR_CONTROLS, SCR_CAPTURE, SCR_GAME, SCR_PAUSE, SCR_SETTINGS } screen;
typedef enum { CONF_NONE, CONF_APP, CONF_GAME } confirm_kind;
typedef enum { H_NONE, H_MENU, H_SET, H_TAB, H_HINT, H_PICK, H_OUT, H_CONF, H_CTL, H_PANEL, H_SUPPORT } hit_kind;

static const SDL_Color C_TEXT = {242, 240, 234, 255};
static const SDL_Color C_DIM = {139, 142, 153, 255};
static const SDL_Color C_FAINT = {90, 93, 104, 255};
static const SDL_Color C_RED = {200, 33, 29, 255};
static const SDL_Color C_CARD = {20, 22, 30, 255};
static const SDL_Color C_LINE = {40, 43, 58, 255};
static const SDL_Color C_AMBER = {226, 172, 64, 255};
static const SDL_Color C_MENU = {185, 188, 198, 255};

typedef struct { float cur, tgt, view, n; } scroller;     /* all in rows */
typedef struct { SDL_FRect r; int kind, a, b; } hit;

static struct {
    SDL_Window *win;
    SDL_Renderer *r;
    SDL_Texture *frame;
    rs_font *f_title, *f_menu, *f_small;
    float font_u;            /* layout scale the fonts were baked for */
    char data[1024], fonts[1024], cfg[1024], settings[1024];
    int set_page;            /* settings screen: 0 Grafica, 1 Audio e lingua */
    int set_sel;
    screen scr, back_to;
    int tab;                 /* last tab shown: 0 Grafica, 1 Audio, 2 Comandi */
    int sel, ctl_sel, ctl_slot;
    int has_files;           /* the ISO was copied; the game's code may still be missing */
    int play_after;          /* asked to start the game, which had to be built first */
    int has_game;
    Uint64 t0;
    char shot[1024];         /* debug: --shot <file.bmp> saves a frame and quits */
    int shot_frames;
    int shot_every;          /* debug: --shot-every N also saves <file>_NNNN.bmp every N frames */
    int shot_count;
    int win_w, win_h;        /* debug: --size WxH */
    SDL_AtomicInt preparing;  /* 1 while the ISO is being prepared on a worker */
    char prep_iso[1024], prep_err[256];

    /* frame / layout */
    float u, w, h;           /* layout scale (1 = 1080p), output size */
    float dt;                /* seconds */
    Uint64 now;              /* ms clock (virtual in script mode) */
    Uint64 scr_since;        /* A.now when A.scr last changed */
    int frame_no, scripted, nosave, fam_force;
    char shot_req[64];
    /* pointer */
    float ptr_scale, px, py;
    int ptr_valid, real_mouse, cursor_on;
    int down, down_touch, drag;
    float down_x, down_y, down_scroll;
    hit down_hit;
    /* hit list (rebuilt every frame while drawing) */
    hit hits[256];
    int nhit, hits_off, clip_on;
    SDL_FRect clip;
    /* focus highlight animation */
    SDL_FRect hl;
    int hl_ctx, hl_frame;
    /* lists */
    scroller set_s, ctl_s, pk_s;
    float row_px;            /* row height in pixels of the list under drag */
    /* modals */
    int pk_open, pk_row, pk_sel;
    int conf, conf_sel;
    /* remap capture */
    Uint64 cap_t0, cap_hold;
    int cap_end_frame;
} A = { .fam_force = -1, .hl_ctx = -1 };

static const char *main_items[] = {"Gioca", "Grafica", "Comandi", "Audio e lingua", "Sostieni il progetto", "Esci"};
#define MAIN_N 6
static const char *pause_items[] = {"Riprendi", "Comandi", "Grafica", "Audio e lingua", "Sostieni il progetto", "Esci dal gioco"};
#define PAUSE_N 6
#define SUPPORT 4                /* its row in both menus */
static const char *const TAB_NAMES[3] = {"Grafica", "Audio e lingua", "Comandi"};

/* ---------- settings ---------- */

static const char *const V_YESNO[] = {"No", "Sì"};
static const char *const V_SMOOTH[] = {"Nitido", "Morbido"};
static const char *const V_TEXF[] = {"Come l'originale", "Sempre morbido", "Sempre nitido"};
static const char *const V_REND[] = {"Software", "GPU (OpenGL)"};
static const char *const V_RES[] = {"1x (480x272)", "2x (960x544)", "3x (1440x816)", "4x (1920x1088)"};
static const char *const V_ASP[] = {"Originale (480:272)", "16:9", "21:9"};
static const char *const V_LANG[] = {"English", "Français", "Deutsch", "Español", "Italiano"};
static const int LANG_ID[] = {1, 2, 4, 3, 5};   /* PSP_SYSTEMPARAM language ids; same order as rs_lang */
static const char *const V_VOL[] = {"0%", "10%", "20%", "30%", "40%", "50%", "60%", "70%", "80%", "90%", "100%"};

static struct { int fullscreen, smooth, texf, lang, volume, gpu, res, aspect; } S = {1, 1, 0, 4, 10, 1, 0, 0};   /* the GPU renderer is the default */

/* wrap: categorical values wrap around with left/right; ordered ones clamp.
 * restart: only takes effect at the next game start. bar: draw a level bar. */
typedef struct { const char *key, *name, *help; const char *const *vals; int n; int *v; int page, wrap, restart, bar; } setting;
static const setting SETTINGS[] = {
    {"fullscreen", "Schermo intero", "Su Steam Deck resta a schermo intero.", V_YESNO, 2, &S.fullscreen, 0, 0, 0, 0},
    {"smooth", "Filtro immagine", "Come viene ingrandita l'immagine della PSP.", V_SMOOTH, 2, &S.smooth, 0, 0, 0, 0},
    {"texfilter", "Filtro texture", "Morbido sempre, nitido sempre, o come il gioco.", V_TEXF, 3, &S.texf, 0, 1, 0, 0},
    {"renderer", "Rendering", "Software o scheda grafica (OpenGL).", V_REND, 2, &S.gpu, 0, 0, 1, 0},
    {"resolution", "Risoluzione interna", "Solo con la scheda grafica: più alta è, più nitido è il 3D.", V_RES, 4, &S.res, 0, 0, 1, 0},
    {"format", "Formato", "Schermo largo (solo con la scheda grafica): l'immagine 3D si allarga, i menu restano centrati.", V_ASP, 3, &S.aspect, 0, 0, 1, 0},
    {"language", "Lingua", "Dei menu di ReShadows, subito, e del gioco.", V_LANG, 5, &S.lang, 1, 1, 1, 0},
    {"volume", "Volume", "Volume generale del gioco.", V_VOL, 11, &S.volume, 1, 0, 0, 1},
};
#define SETTINGS_N ((int)(sizeof SETTINGS / sizeof SETTINGS[0]))

/* The game's face-button prompts follow the controller in use: the label of
 * the first binding of each PSP button, on that controller's family. PS pads
 * keep the original symbols. RS_PROMPTS=xbox|nintendo|psp forces a family
 * (test aid). */
static void update_prompts(void) {
    static const rs_action ACT[7] = { RS_ACT_CROSS, RS_ACT_CIRCLE, RS_ACT_SQUARE, RS_ACT_TRIANGLE, RS_ACT_START, RS_ACT_L, RS_ACT_R };
    rs_pad_family f = rs_input_family();
    const char *force = getenv("RS_PROMPTS");
    if (force) f = !SDL_strcmp(force, "xbox") ? RS_PAD_XBOX : !SDL_strcmp(force, "nintendo") ? RS_PAD_NINTENDO
                 : !SDL_strcmp(force, "psp") ? RS_PAD_PLAYSTATION : f;
    const char *labels[7] = { 0 };
    static char up[7][8];
    if (!force || f != RS_PAD_PLAYSTATION)            /* a PlayStation pad has the PSP's symbols, but L1 and R1 */
        for (int i = f == RS_PAD_PLAYSTATION ? 5 : 0; i < 7; i++) {
            const rs_binding *b = rs_input_binds(ACT[i]);
            for (int k = 0; k < RS_BINDS_PER_ACTION; k++) {
                const int key = b[k].kind == RS_BIND_KEY;
                if (b[k].kind == RS_BIND_NONE || key != (f == RS_PAD_KEYBOARD)) continue;
                const char *l = rs_tr(rs_binding_label(b[k], f));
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
    if (!A.shot[0]) SDL_SetWindowFullscreen(A.win, S.fullscreen != 0);   /* screenshots stay windowed */
    if (A.frame) SDL_SetTextureScaleMode(A.frame, S.smooth ? SDL_SCALEMODE_LINEAR : SDL_SCALEMODE_NEAREST);
    psp_ge_set_texture_filter(S.texf);
    psp_utility_set_language(LANG_ID[S.lang]);
    rs_i18n_set(S.lang);
    rs_game_set_volume((float)S.volume / 10.0f);
    rs_game_set_renderer(S.gpu, S.res + 1, S.aspect);
}

static void input_save(void) { if (!A.nosave) rs_input_save(A.cfg); }

static void settings_save(void) {
    if (A.nosave) return;   /* scripted UI tests must not touch the user's files */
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
    S.lang = rs_i18n_system();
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

/* ---------- drawing helpers ---------- */

static float U(float v) { return v * A.u; }
static SDL_FRect R(float x, float y, float w, float h) { SDL_FRect r = {x, y, w, h}; return r; }
static int in_rect(SDL_FRect r, float x, float y) { return x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h; }
static float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }
static SDL_Color alpha(SDL_Color c, int a) { c.a = (Uint8)a; return c; }

static SDL_FRect isect(SDL_FRect a, SDL_FRect b) {
    float x0 = fmaxf(a.x, b.x), y0 = fmaxf(a.y, b.y);
    float x1 = fminf(a.x + a.w, b.x + b.w), y1 = fminf(a.y + a.h, b.y + b.h);
    return R(x0, y0, fmaxf(0, x1 - x0), fmaxf(0, y1 - y0));
}

static void fillr(SDL_FRect r, SDL_Color c) {
    SDL_SetRenderDrawColor(A.r, c.r, c.g, c.b, c.a);
    SDL_RenderFillRect(A.r, &r);
}
static void fill(float x, float y, float w, float h, SDL_Color c) { fillr(R(x, y, w, h), c); }
static void stroker(SDL_FRect r, SDL_Color c) {
    SDL_SetRenderDrawColor(A.r, c.r, c.g, c.b, c.a);
    SDL_RenderRect(A.r, &r);
}
static void stroke(float x, float y, float w, float h, SDL_Color c) { stroker(R(x, y, w, h), c); }

static void text_mid(rs_font *f, float x, SDL_FRect r, const char *s, SDL_Color c) {
    rs_text(f, x, r.y + (r.h - rs_font_height(f)) / 2, s, c);
}
static void text_ctr(rs_font *f, SDL_FRect r, const char *s, SDL_Color c) {
    text_mid(f, r.x + (r.w - rs_text_width(f, s)) / 2, r, s, c);
}

/* Word-wrapped text; returns the y after the last line. */
static float text_wrap(rs_font *f, float x, float y, float maxw, const char *s, SDL_Color c, float lh) {
    char line[320] = "", test[320], word[96];
    for (const char *p = s; *p;) {
        const char *e = p;
        while (*e && *e != ' ') e++;
        size_t wl = (size_t)(e - p);
        if (wl > sizeof word - 1) wl = sizeof word - 1;
        memcpy(word, p, wl); word[wl] = 0;
        SDL_snprintf(test, sizeof test, "%s%s%s", line, line[0] ? " " : "", word);
        if (line[0] && rs_text_width(f, test) > maxw) { rs_text(f, x, y, line, c); y += lh; SDL_strlcpy(line, word, sizeof line); }
        else SDL_strlcpy(line, test, sizeof line);
        p = e;
        while (*p == ' ') p++;
    }
    if (line[0]) { rs_text(f, x, y, line, c); y += lh; }
    return y;
}

static void chevron(float cx, float cy, float sz, int dir, SDL_Color c) {
    SDL_SetRenderDrawColor(A.r, c.r, c.g, c.b, c.a);
    const int th = (int)fmaxf(2.0f, U(3));
    for (int t = 0; t < th; t++) {
        const float o = (float)t - th / 2.0f;
        SDL_RenderLine(A.r, cx - dir * sz / 2 + o, cy - sz, cx + dir * sz / 2 + o, cy);
        SDL_RenderLine(A.r, cx + dir * sz / 2 + o, cy, cx - dir * sz / 2 + o, cy + sz);
    }
}

static void ensure_fonts(void) {
    if (A.f_menu && A.font_u == A.u) return;
    rs_font_free(A.f_title); rs_font_free(A.f_menu); rs_font_free(A.f_small);
    char reg[1100], bold[1100];
    snprintf(reg, sizeof reg, "%s/Inter-Regular.ttf", A.fonts);
    snprintf(bold, sizeof bold, "%s/Inter-SemiBold.ttf", A.fonts);
    A.f_title = rs_font_load(A.r, bold, 110 * A.u);
    A.f_menu = rs_font_load(A.r, reg, 40 * A.u);
    A.f_small = rs_font_load(A.r, reg, 26 * A.u);
    A.font_u = A.u;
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

/* ---------- hit list: widgets register the rectangle they are drawn with ---------- */

static void hit_add(SDL_FRect r, int kind, int a, int b) {
    if (A.hits_off || A.nhit >= (int)(sizeof A.hits / sizeof A.hits[0])) return;
    if (A.clip_on) r = isect(r, A.clip);
    if (r.w <= 0 || r.h <= 0) return;
    A.hits[A.nhit++] = (hit){r, kind, a, b};
}
static int hit_at(float x, float y) {
    for (int i = A.nhit - 1; i >= 0; i--) if (in_rect(A.hits[i].r, x, y)) return i;
    return -1;
}
/* Pointer is over r (mouse only; never while a modal covers the widget). */
static int hov(SDL_FRect r) {
    return A.ptr_valid && !A.hits_off && ui_in_device() == UI_DEV_MOUSE && A.real_mouse && in_rect(r, A.px, A.py);
}
static void clip_begin(SDL_FRect r) {
    A.clip = r; A.clip_on = 1;
    SDL_Rect ir = {(int)r.x, (int)r.y, (int)r.w, (int)r.h};
    SDL_SetRenderClipRect(A.r, &ir);
}
static void clip_end(void) { A.clip_on = 0; SDL_SetRenderClipRect(A.r, NULL); }

/* ---------- scrolling lists (units: rows) ---------- */

static void scroll_clamp(scroller *s) {
    const float mx = fmaxf(0, s->n - s->view);
    s->tgt = clampf(s->tgt, 0, mx);
    s->cur = clampf(s->cur, 0, mx);
}
static void scroll_vis(scroller *s, int sel) {
    if (s->view <= 0) return;
    if (sel < s->tgt) s->tgt = (float)sel;
    if (sel + 1 > s->tgt + s->view) s->tgt = sel + 1 - s->view;
    scroll_clamp(s);
}
static void scroll_tick(scroller *s) { s->cur += (s->tgt - s->cur) * (1 - expf(-A.dt * 18)); }

static void draw_scrollbar(SDL_FRect view, const scroller *s) {
    if (s->n <= s->view + 0.01f) return;
    const float bh = view.h * s->view / s->n, by = view.y + (view.h - bh) * (s->cur / (s->n - s->view));
    fill(view.x + view.w + U(8), view.y, U(4), view.h, alpha(C_LINE, 120));
    fill(view.x + view.w + U(8), by, U(4), bh, C_DIM);
}

/* Focus highlight that glides to the selected row. */
static void draw_focus(int ctx, SDL_FRect t) {
    if (A.hl_ctx != ctx || A.hl_frame != A.frame_no - 1) A.hl = t;
    else {
        const float k = 1 - expf(-A.dt * 24);
        A.hl.x += (t.x - A.hl.x) * k; A.hl.y += (t.y - A.hl.y) * k;
        A.hl.w += (t.w - A.hl.w) * k; A.hl.h += (t.h - A.hl.h) * k;
    }
    A.hl_ctx = ctx; A.hl_frame = A.frame_no;
    fillr(A.hl, C_RED);
    fillr(R(A.hl.x, A.hl.y, U(6), A.hl.h), (SDL_Color){255, 120, 96, 255});
}

/* ---------- prompts / hints ---------- */

static rs_pad_family cur_family(void) {
    if (A.fam_force >= 0) return (rs_pad_family)A.fam_force;
    rs_pad_family f = rs_input_family();
    return f == RS_PAD_KEYBOARD ? RS_PAD_XBOX : f;
}

/* Prompt text for a navigation action on the device used last; NULL for mouse/touch. */
static const char *chip1(ui_nav n) {
    const ui_dev d = ui_in_device();
    if (d == UI_DEV_MOUSE) return NULL;
    if (d == UI_DEV_KEY) {
        switch (n) {
        case NAV_OK: return "Invio";
        case NAV_BACK: case NAV_MENU: return "Esc";
        case NAV_START: return "Home";
        case NAV_SELECT: return "Canc";
        case NAV_TAB_PREV: return "Q";
        case NAV_TAB_NEXT: return "E";
        default: return NULL;
        }
    }
    int b;
    switch (n) {
    case NAV_OK: b = SDL_GAMEPAD_BUTTON_SOUTH; break;
    case NAV_BACK: b = SDL_GAMEPAD_BUTTON_EAST; break;
    case NAV_START: b = SDL_GAMEPAD_BUTTON_START; break;
    case NAV_SELECT: b = SDL_GAMEPAD_BUTTON_BACK; break;
    case NAV_MENU: b = SDL_GAMEPAD_BUTTON_GUIDE; break;
    case NAV_TAB_PREV: b = SDL_GAMEPAD_BUTTON_LEFT_SHOULDER; break;
    case NAV_TAB_NEXT: b = SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER; break;
    default: return NULL;
    }
    return rs_binding_label((rs_binding){RS_BIND_BUTTON, (int16_t)b}, cur_family());
}

/* A small key cap; returns its width. */
static float chip(float x, float y, float hh, const char *s) {
    const float w = rs_text_width(A.f_small, s) + U(24), ch = U(40), cy = y + (hh - ch) / 2;
    fill(x, cy, w, ch, (SDL_Color){36, 39, 52, 255});
    stroke(x, cy, w, ch, (SDL_Color){78, 82, 102, 255});
    text_mid(A.f_small, x + U(12), R(x, cy, w, ch), s, C_TEXT);
    return w;
}

typedef struct { int nav; const char *label; int pair; } hint;

static void draw_hints(const hint *hs, int n) {
    if (A.hits_off) return;   /* a modal draws its own bar */
    const float hy = A.h - U(104), hh = U(60);
    float x = U(100);
    for (int i = 0; i < n; i++) {
        char both[48];
        const char *c1 = chip1(hs[i].pair ? NAV_TAB_PREV : (ui_nav)hs[i].nav);
        const char *c2 = hs[i].pair ? chip1(NAV_TAB_NEXT) : NULL;
        if (c1 && c2) { SDL_snprintf(both, sizeof both, "%s / %s", c1, c2); c1 = both; }
        const float cw = c1 ? rs_text_width(A.f_small, c1) + U(24) + U(14) : 0;
        const float w = U(16) + cw + rs_text_width(A.f_small, hs[i].label) + U(16);
        const SDL_FRect r = R(x, hy, w, hh);
        hit_add(r, H_HINT, hs[i].nav, 0);
        if (hov(r)) fillr(r, (SDL_Color){40, 43, 58, 255});
        else if (ui_in_device() == UI_DEV_MOUSE) { fillr(r, (SDL_Color){18, 20, 27, 255}); stroker(r, (SDL_Color){52, 56, 74, 255}); }
        float tx = x + U(16);
        if (c1) tx += chip(tx, hy, hh, c1) + U(14);
        text_mid(A.f_small, tx, r, hs[i].label, hov(r) ? C_TEXT : C_MENU);
        x += w + U(16);
    }
    char dv[96];
    const ui_dev d = ui_in_device();
    if (d == UI_DEV_MOUSE) SDL_snprintf(dv, sizeof dv, "Mouse / touch");
    else if (d == UI_DEV_KEY) SDL_snprintf(dv, sizeof dv, "Tastiera");
    else SDL_snprintf(dv, sizeof dv, "Controller: %s", rs_tr(rs_family_name(cur_family())));
    const float dw = rs_text_width(A.f_small, dv), dx = A.w - dw - U(100);
    if (dx > x + U(20)) text_mid(A.f_small, dx, R(0, hy, 1, hh), dv, C_FAINT);
}

/* The top tab bar (Grafica / Audio e lingua / Comandi). */
static void draw_tabs(int cur) {
    const float y = U(60), hh = U(60);
    float x = U(100);
    const char *cl = chip1(NAV_TAB_PREV), *cr = chip1(NAV_TAB_NEXT);
    if (cl) x += chip(x, y, hh, cl) + U(18);
    for (int i = 0; i < 3; i++) {
        const float w = rs_text_width(A.f_menu, TAB_NAMES[i]) + U(56);
        const SDL_FRect r = R(x, y, w, hh);
        hit_add(r, H_TAB, i, 0);
        if (hov(r) && i != cur) fillr(r, (SDL_Color){26, 28, 38, 255});
        text_ctr(A.f_menu, r, TAB_NAMES[i], i == cur ? C_TEXT : hov(r) ? C_MENU : C_DIM);
        if (i == cur) fill(x + U(8), y + hh - U(5), w - U(16), U(5), C_RED);
        x += w + U(6);
    }
    if (cr) chip(x + U(12), y, hh, cr);
    fill(U(100), y + hh + U(6), A.w - U(200), 1, C_LINE);
}

/* ---------- support ---------- */

#define SUPPORT_URL "https://ko-fi.com/gomualbe"
static const SDL_Color C_HEART = {255, 94, 91, 255};

/* SUPPORT_URL as a QR code (version 2, 25x25): one row each, the leftmost module in bit 24. */
static const uint32_t SUPPORT_QR[25] = {
    0x1fc887f, 0x105bf41, 0x174e75d, 0x175ac5d, 0x174515d, 0x1054f41, 0x1fd557f, 0x0001500, 0x1f7dcaa,
    0x07a8922, 0x0bcbfbb, 0x162e491, 0x147be57, 0x1b1592a, 0x12f46bb, 0x148c5f1, 0x1d65df4, 0x0016718,
    0x1fd5557, 0x104b718, 0x175dff4, 0x175a0df, 0x175530d, 0x105c7f9, 0x1fdbc3f};

static void support_open(void) {
    if (getenv("RS_UI_LOG")) fprintf(stderr, "[ui] support\n");
    if (A.scripted) return;           /* a UI test opens no browser */
    if (!SDL_OpenURL(SUPPORT_URL)) fprintf(stderr, "support: %s\n", SDL_GetError());
}

/* The font has no heart: drawn once, smoothed over 4x4 samples per pixel. */
static void draw_heart(float x, float y, float s, SDL_Color c) {
    enum { N = 48 };
    static SDL_Texture *t;
    if (!t) {
        static uint32_t px[N * N];
        for (int i = 0; i < N * N * 16; i++) {
            const int sx = i % (N * 4), sy = i / (N * 4);
            const float a = (sx + 0.5f) / (N * 2) * 1.18f - 1.18f, b = 1.25f - (sy + 0.5f) / (N * 2) * 1.14f, k = a * a + b * b - 1;
            if (k * k * k - a * a * b * b * b <= 0) px[sy / 4 * N + sx / 4] += 1;
        }
        for (int i = 0; i < N * N; i++) px[i] = (px[i] * 255 / 16) << 24 | 0xFFFFFF;
        t = SDL_CreateTexture(A.r, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, N, N);
        if (!t) return;
        SDL_UpdateTexture(t, NULL, px, N * 4);
        SDL_SetTextureBlendMode(t, SDL_BLENDMODE_BLEND);
    }
    SDL_SetTextureColorMod(t, c.r, c.g, c.b);
    const SDL_FRect d = R(x, y, s, s);
    SDL_RenderTexture(A.r, t, NULL, &d);
}

/* The Ko-fi card, SUPPORT_H high; a click opens the page. The code is for a phone: in the Deck's game mode a browser is awkward. */
#define SUPPORT_H U(195)
static void draw_support(float x, float y, float w) {
    static const char *const LINE[3] = {"È gratuito e fatto nel tempo libero.", "Offrimi un caffè: inquadra il codice", "o apri ko-fi.com/gomualbe"};
    const float h = SUPPORT_H, tx = x + U(34);
    const SDL_FRect r = R(x, y, w, h);
    fillr(r, hov(r) ? (SDL_Color){38, 31, 41, 255} : (SDL_Color){27, 24, 32, 255});
    stroker(r, (SDL_Color){60, 40, 48, 255});
    fill(x, y, U(5), h, C_HEART);
    hit_add(r, H_SUPPORT, 0, 0);

    float tw = 0;
    for (int i = 0; i < 3; i++) tw = SDL_max(tw, rs_text_width(A.f_small, LINE[i]));
    /* whole pixels per module, 3 modules of white around; smaller where the text needs the room */
    int m = (int)(U(172) / 31);
    while (m > 3 && tx + tw + U(16) > x + w - U(14) - 31 * m) m--;
    if (m < 1) m = 1;
    const float q = 31.0f * m, qx = SDL_floorf(x + w - U(14) - q), qy = SDL_floorf(y + (h - q) / 2);
    fill(qx, qy, q, q, (SDL_Color){255, 255, 255, 255});
    for (int i = 0; i < 25 * 25; i++)
        if (SUPPORT_QR[i / 25] >> (24 - i % 25) & 1) fill(qx + (3 + i % 25) * m, qy + (3 + i / 25) * m, m, m, (SDL_Color){0, 0, 0, 255});

    draw_heart(tx, y + U(26), U(28), C_HEART);
    rs_text(A.f_small, tx + U(42), y + U(24), "Ti piace ReShadows?", C_TEXT);
    for (int i = 0; i < 3; i++) rs_text(A.f_small, tx, y + U(72 + 34 * i), LINE[i], i == 2 ? (SDL_Color){255, 150, 145, 255} : C_DIM);
}

/* Vertical menu (main, pause). */
static void draw_menu(float x, float y, float w, const char **items, int n, int sel) {
    const float row = U(74);
    draw_focus(100 + A.scr, R(x, y + sel * row, w, row - U(10)));
    for (int i = 0; i < n; i++) {
        const SDL_FRect r = R(x, y + i * row, w, row - U(10));
        hit_add(r, H_MENU, i, 0);
        const int active = i == sel;
        SDL_Color c = active ? C_TEXT : (i == n - 1 ? C_FAINT : C_MENU);
        if (i == 0 && !A.has_game && A.scr == SCR_MAIN && !active) c = C_FAINT;
        if (i == SUPPORT) draw_heart(x + U(26), r.y + (r.h - U(26)) / 2, U(26), active ? C_TEXT : C_HEART);
        text_mid(A.f_menu, x + U(i == SUPPORT ? 64 : 26), r, items[i], c);
    }
}

/* ---------- modals ---------- */

static void draw_dim(int a) { fill(0, 0, A.w, A.h, (SDL_Color){4, 5, 8, (Uint8)a}); }

static void draw_confirm(void) {
    const char *title = A.conf == CONF_APP ? "Esci da ReShadows?" : "Esci dal gioco?";
    draw_dim(190);
    hit_add(R(0, 0, A.w, A.h), H_OUT, NAV_BACK, 0);
    const float pw = U(780), ph = U(320), px = (A.w - pw) / 2, py = (A.h - ph) / 2 - U(30);
    fill(px, py, pw, ph, (SDL_Color){18, 20, 27, 255});
    stroke(px, py, pw, ph, (SDL_Color){52, 56, 74, 255});
    fill(px, py, pw, U(6), C_RED);
    hit_add(R(px, py, pw, ph), H_PANEL, 0, 0);
    rs_text(A.f_menu, px + (pw - rs_text_width(A.f_menu, title)) / 2, py + U(58), title, C_TEXT);
    static const char *lab[2] = {"Sì", "No"};
    const float bw = U(260), bh = U(84), by = py + ph - bh - U(44), gap = U(40);
    const float bx0 = px + (pw - 2 * bw - gap) / 2;
    draw_focus(300, R(bx0 + A.conf_sel * (bw + gap), by, bw, bh));
    for (int i = 0; i < 2; i++) {
        const SDL_FRect r = R(bx0 + i * (bw + gap), by, bw, bh);
        hit_add(r, H_CONF, i, 0);
        if (i != A.conf_sel) { fillr(r, C_CARD); stroker(r, C_LINE); }
        text_ctr(A.f_menu, r, lab[i], i == A.conf_sel ? C_TEXT : C_DIM);
    }
    const hint hs[] = {{NAV_OK, "Conferma", 0}, {NAV_BACK, "Annulla", 0}};
    draw_hints(hs, 2);
}

static void draw_picker(void) {
    const setting *st = &SETTINGS[A.pk_row];
    draw_dim(190);
    hit_add(R(0, 0, A.w, A.h), H_OUT, NAV_BACK, 0);
    const int vis = st->n < 7 ? st->n : 7;
    const float row = U(64), head = U(88), pw = U(640), ph = head + vis * row + U(24);
    const float px = (A.w - pw) / 2, py = (A.h - ph) / 2 - U(30);
    fill(px, py, pw, ph, (SDL_Color){18, 20, 27, 255});
    stroke(px, py, pw, ph, (SDL_Color){52, 56, 74, 255});
    fill(px, py, pw, U(6), C_RED);
    hit_add(R(px, py, pw, ph), H_PANEL, 0, 0);
    rs_text(A.f_small, px + U(32), py + U(34), st->name, C_DIM);
    const SDL_FRect view = R(px + U(16), py + head, pw - U(32), vis * row);
    A.pk_s.view = (float)vis; A.pk_s.n = (float)st->n; scroll_clamp(&A.pk_s); scroll_tick(&A.pk_s);
    A.row_px = row;
    clip_begin(view);
    draw_focus(400 + A.pk_row, R(view.x, view.y + (A.pk_sel - A.pk_s.cur) * row, view.w, row - U(6)));
    for (int i = 0; i < st->n; i++) {
        const SDL_FRect r = R(view.x, view.y + (i - A.pk_s.cur) * row, view.w, row - U(6));
        if (r.y + r.h < view.y || r.y > view.y + view.h) continue;
        hit_add(r, H_PICK, i, 0);
        const int sel = i == A.pk_sel;
        text_mid(A.f_menu, r.x + U(24), r, st->vals[i], sel ? C_TEXT : C_MENU);
        if (i == *st->v) fill(r.x + r.w - U(48), r.y + (r.h - U(16)) / 2, U(16), U(16), sel ? C_TEXT : C_RED);
    }
    clip_end();
    draw_scrollbar(view, &A.pk_s);
    const hint hs[] = {{NAV_OK, "Scegli", 0}, {NAV_BACK, "Annulla", 0}};
    draw_hints(hs, 2);
}

/* ---------- preparing from the player's ISO ---------- */

static int SDLCALL prepare_thread(void *unused) {
    (void)unused;
    char err[256] = "";
    if (rs_prepare(A.prep_iso[0] ? A.prep_iso : NULL, A.data, err, sizeof err) == 0) err[0] = 0;
    SDL_strlcpy(A.prep_err, err, sizeof A.prep_err);
    SDL_SetAtomicInt(&A.preparing, 0);
    return 0;
}

/* iso NULL: the files are here, only the code is missing. */
static void prepare_start(const char *iso) {
    if (SDL_GetAtomicInt(&A.preparing)) return;
    SDL_strlcpy(A.prep_iso, iso ? iso : "", sizeof A.prep_iso);
    A.prep_err[0] = 0;
    SDL_SetAtomicInt(&A.preparing, 1);
    SDL_Thread *t = SDL_CreateThread(prepare_thread, "prepare", NULL);
    if (t) SDL_DetachThread(t);
    else SDL_SetAtomicInt(&A.preparing, 0);
}

static void SDLCALL iso_chosen(void *unused, const char *const *files, int filter) {
    (void)unused; (void)filter;
    if (files && files[0]) prepare_start(files[0]);
}

static void choose_iso(void) {
    static SDL_DialogFileFilter f[] = { { NULL, "iso;cso;ciso;zso;chd" } };
    f[0].name = rs_tr("Immagine UMD (ISO, CSO, CHD)");
    SDL_ShowOpenFileDialog(iso_chosen, NULL, A.win, f, 1, NULL, false);
}

static void check_game(void) {
    A.has_files = rs_game_files_available(A.data);
    A.has_game = rs_game_available(A.data);
}

/* ---------- screens ---------- */

static void draw_main(int w, int h) {
    float u = A.u;
    (void)h;
    rs_text(A.f_small, 110 * u, 120 * u, "STATIC RECOMPILATION  ·  v" RS_VERSION, C_FAINT);
    rs_text(A.f_title, 104 * u, 160 * u, "ReShadows", C_TEXT);
    rs_text(A.f_small, 110 * u, 300 * u, "Tenchu: Shadow Assassins  ·  ULES01237", C_DIM);
    draw_menu(100 * u, 420 * u, 640 * u, main_items, MAIN_N, A.sel);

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
            SDL_snprintf(line, sizeof line, rs_tr(rs_prepare_building() ? "Costruzione in corso... %d%%" : "Preparazione in corso... %d%%"), pct);
            rs_text(A.f_menu, tx, ty, line, C_TEXT);
            const float bw = pw - 72 * u;
            fill(tx, ty + 1.8f * lh, bw, 10 * u, (SDL_Color){34, 37, 50, 255});
            fill(tx, ty + 1.8f * lh, bw * (float)pct / 100.0f, 10 * u, C_RED);
            rs_text(A.f_small, tx, ty + 2.6f * lh, rs_prepare_building() ? "Costruisco il gioco per questo PC."
                                                                : "Copio i file dalla tua copia. Non serve altro.", C_DIM);
            if (rs_prepare_building()) rs_text(A.f_small, tx, ty + 3.6f * lh, "Serve solo la prima volta e dopo alcuni aggiornamenti.", C_DIM);
        } else {
            rs_text(A.f_menu, tx, ty, A.has_game ? "Pronto a giocare" : A.has_files ? "Manca un passaggio" : "Gioco non trovato", C_TEXT);
            if (A.prep_err[0]) text_wrap(A.f_small, tx, ty + 1.6f * lh, pw - 60 * u, rs_tr(A.prep_err), C_RED, 0.85f * lh);
            else {
                rs_text(A.f_small, tx, ty + 1.6f * lh, A.has_game ? "La tua copia è stata verificata."
                                                              : A.has_files ? "Premi Gioca per costruire il gioco su questo PC."
                                                              : "Premi Gioca e scegli la tua copia (ISO, CSO o CHD).", C_DIM);
                rs_text(A.f_small, tx, ty + 2.6f * lh, "Il gioco parte in questa finestra.", C_DIM);
            }
        }
    } else if (A.sel == 1) {
        rs_text(A.f_menu, tx, ty, "Grafica", C_TEXT);
        rs_text(A.f_small, tx, ty + 1.6f * lh, "Schermo intero, filtri, rendering,", C_DIM);
        rs_text(A.f_small, tx, ty + 2.6f * lh, "risoluzione interna e formato.", C_DIM);
    } else if (A.sel == 2) {
        rs_text(A.f_menu, tx, ty, "Comandi", C_TEXT);
        rs_text(A.f_small, tx, ty + 1.6f * lh, "Rimappa ogni tasto, anche i tasti dorsali", C_DIM);
        rs_text(A.f_small, tx, ty + 2.6f * lh, "della Steam Deck (L4, L5, R4, R5).", C_DIM);
    } else if (A.sel == 3) {
        rs_text(A.f_menu, tx, ty, "Audio e lingua", C_TEXT);
        rs_text(A.f_small, tx, ty + 1.6f * lh, "Inglese, francese, tedesco, spagnolo, italiano.", C_DIM);
        rs_text(A.f_small, tx, ty + 2.6f * lh, "E il volume del gioco.", C_DIM);
    } else if (A.sel == SUPPORT) {
        rs_text(A.f_menu, tx, ty, "Sostieni il progetto", C_TEXT);
        rs_text(A.f_small, tx, ty + 1.6f * lh, "Apre la pagina Ko-fi nel browser.", C_DIM);
        rs_text(A.f_small, tx, ty + 2.6f * lh, "Oppure inquadra il codice col telefono.", C_DIM);
    } else {
        rs_text(A.f_menu, tx, ty, "Esci", C_TEXT);
        rs_text(A.f_small, tx, ty + 1.6f * lh, "Chiude ReShadows (ti chiediamo conferma).", C_DIM);
    }
    draw_support(px, py + ph - SUPPORT_H, pw);
    const hint hs[] = {{NAV_OK, "Seleziona", 0}, {NAV_BACK, "Esci", 0}};
    draw_hints(hs, 2);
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
    (void)h;
    draw_tabs(A.set_page);
    const int n = settings_rows();
    const float rowh = U(80);
    const SDL_FRect view = R(U(100), U(158), w - U(200), U(590));
    A.set_s.view = view.h / rowh; A.set_s.n = (float)n; scroll_clamp(&A.set_s); scroll_tick(&A.set_s);
    A.row_px = rowh;
    const float vw = U(560);                                  /* width of the value selector */
    const int sel = A.set_sel < n ? A.set_sel : 0;
    clip_begin(view);
    for (int k = 0; k < n; k++) {                              /* cards */
        const SDL_FRect r = R(view.x, view.y + (k - A.set_s.cur) * rowh, view.w, rowh - U(10));
        if (k != sel) fillr(r, C_CARD);
    }
    draw_focus(200 + A.set_page, R(view.x, view.y + (sel - A.set_s.cur) * rowh, view.w, rowh - U(10)));
    for (int k = 0; k < n; k++) {
        const setting *st = &SETTINGS[settings_row(k)];
        const SDL_FRect r = R(view.x, view.y + (k - A.set_s.cur) * rowh, view.w, rowh - U(10));
        if (r.y + r.h < view.y || r.y > view.y + view.h) continue;
        const int active = k == sel;
        hit_add(r, H_SET, k, 0);
        const SDL_Color tc = active ? C_TEXT : C_MENU;
        text_mid(A.f_menu, r.x + U(28), r, st->name, tc);
        if (st->restart) {
            const float nx = r.x + U(28) + rs_text_width(A.f_menu, st->name) + U(20);
            text_mid(A.f_small, nx, r, "dal prossimo avvio", active ? alpha(C_TEXT, 190) : C_FAINT);
        }
        /* value selector: < value > */
        const float xr = r.x + r.w - U(24), xl = xr - vw, ah = U(72);
        const SDL_FRect al = R(xl, r.y, ah, r.h), ar = R(xr - ah, r.y, ah, r.h), vv = R(xl + ah, r.y, vw - 2 * ah, r.h);
        hit_add(al, H_SET, k, 1);
        hit_add(ar, H_SET, k, 2);
        hit_add(vv, H_SET, k, 0);
        const int v = *st->v;
        const int can_l = st->wrap || v > 0, can_r = st->wrap || v < st->n - 1;
        const SDL_Color dis = active ? alpha(C_TEXT, 70) : alpha(C_DIM, 60);
        if (hov(al) && can_l) fillr(al, active ? (SDL_Color){230, 70, 60, 255} : (SDL_Color){34, 37, 50, 255});
        if (hov(ar) && can_r) fillr(ar, active ? (SDL_Color){230, 70, 60, 255} : (SDL_Color){34, 37, 50, 255});
        chevron(al.x + al.w / 2, r.y + r.h / 2, U(11), -1, can_l ? tc : dis);
        chevron(ar.x + ar.w / 2, r.y + r.h / 2, U(11), 1, can_r ? tc : dis);
        const SDL_FRect vt = st->bar ? R(vv.x, r.y - U(8), vv.w, r.h) : vv;
        text_ctr(A.f_menu, vt, st->vals[v], tc);
        if (st->bar) {
            const float bx = vv.x + U(30), bw2 = vv.w - U(60), by = r.y + r.h - U(18);
            fill(bx, by, bw2, U(6), active ? alpha(C_TEXT, 60) : C_LINE);
            fill(bx, by, bw2 * v / (float)(st->n - 1), U(6), active ? C_TEXT : C_RED);
        }
    }
    clip_end();
    draw_scrollbar(view, &A.set_s);

    /* description panel */
    const int cur = settings_row(sel);
    const SDL_FRect pn = R(view.x, U(776), view.w, U(176));
    fillr(pn, (SDL_Color){18, 20, 27, 255});
    stroker(pn, (SDL_Color){34, 37, 50, 255});
    if (cur >= 0) {
        float y = pn.y + U(20);
        rs_text(A.f_menu, pn.x + U(28), y, SETTINGS[cur].name, C_TEXT);
        y += U(56);
        y = text_wrap(A.f_small, pn.x + U(28), y, pn.w - U(56), SETTINGS[cur].help, C_DIM, U(34));
        if (SETTINGS[cur].restart) rs_text(A.f_small, pn.x + U(28), y, "Vale dal prossimo avvio del gioco.", C_AMBER);
    }
    const hint hs[] = {{NAV_OK, cur >= 0 && SETTINGS[cur].n > 2 ? "Scegli" : "Cambia", 0}, {NAV_BACK, "Indietro", 0}, {NAV_TAB_NEXT, "Scheda", 1}};
    draw_hints(hs, 3);
}

static void draw_controls(int w, int h) {
    (void)h;
    draw_tabs(2);
    const float rowh = U(44), colh = U(40);
    const float x0 = U(100), cw = w - U(200);
    const float lab_w = cw * 0.28f, cell_w = (cw - lab_w) / 3.0f;
    const SDL_FRect view = R(x0, U(190) + colh, cw, U(740));
    char fam[96];
    snprintf(fam, sizeof fam, rs_tr("Nomi dei tasti: %s"), rs_tr(rs_family_name(cur_family())));
    if (A.scr == SCR_CAPTURE) rs_text(A.f_small, x0, U(138), "Premi il tasto da assegnare. Per assegnare B (Cerchio) tienilo premuto.", C_AMBER);
    else rs_text(A.f_small, x0, U(138), fam, C_DIM);
    static const char *const heads[3] = {"Controller", "Controller 2", "Tastiera"};
    for (int k = 0; k < 3; k++) rs_text(A.f_small, x0 + lab_w + k * cell_w + U(14), U(190), heads[k], C_FAINT);
    A.ctl_s.view = view.h / rowh; A.ctl_s.n = RS_ACT_COUNT; scroll_clamp(&A.ctl_s); scroll_tick(&A.ctl_s);
    A.row_px = rowh;
    const rs_pad_family padfam = cur_family();
    const SDL_FRect selr = R(x0, view.y + (A.ctl_sel - A.ctl_s.cur) * rowh, cw, rowh - U(4));
    clip_begin(view);
    fillr(selr, (SDL_Color){26, 28, 38, 255});
    const SDL_FRect cellsel = R(x0 + lab_w + A.ctl_slot * cell_w + U(4), selr.y, cell_w - U(8), selr.h);
    draw_focus(500, cellsel);
    for (int a = 0; a < RS_ACT_COUNT; a++) {
        const SDL_FRect r = R(x0, view.y + (a - A.ctl_s.cur) * rowh, cw, rowh - U(4));
        if (r.y + r.h < view.y || r.y > view.y + view.h) continue;
        const int active = a == A.ctl_sel;
        text_mid(A.f_small, r.x + U(20), r, rs_action_name((rs_action)a), active ? C_TEXT : C_DIM);
        rs_binding *b = rs_input_binds((rs_action)a);
        for (int k = 0; k < RS_BINDS_PER_ACTION; k++) {
            const SDL_FRect c = R(x0 + lab_w + k * cell_w + U(4), r.y, cell_w - U(8), r.h);
            hit_add(c, H_CTL, a, k);
            const int cur = active && k == A.ctl_slot;
            const int cap = A.scr == SCR_CAPTURE && cur;
            const char *lbl = cap ? "Premi un tasto..." : rs_binding_label(b[k], k == 2 ? RS_PAD_KEYBOARD : padfam);
            if (!cur && hov(c)) fillr(c, (SDL_Color){34, 37, 50, 255});
            if (cap && A.cap_hold) {
                const float p = clampf((float)(A.now - A.cap_hold) / 700.0f, 0, 1);
                fill(c.x, c.y + c.h - U(5), c.w * p, U(5), C_TEXT);
            }
            text_mid(A.f_small, c.x + U(14), c, lbl, cur ? C_TEXT : active ? C_MENU : C_DIM);
        }
    }
    clip_end();
    draw_scrollbar(view, &A.ctl_s);
    if (A.scr == SCR_CAPTURE) {
        hit_add(R(0, 0, w, h), H_OUT, NAV_BACK, 0);   /* any click outside the hint cancels */
        const hint hs[] = {{NAV_BACK, "Annulla", 0}};
        draw_hints(hs, 1);
    } else {
        const hint hs[] = {{NAV_OK, "Cambia", 0}, {NAV_SELECT, "Cancella", 0}, {NAV_START, "Predefiniti", 0},
                           {NAV_BACK, "Indietro", 0}, {NAV_TAB_NEXT, "Scheda", 1}};
        draw_hints(hs, 5);
    }
}

static void draw_pause(int w, int h) {
    (void)w;
    float u = A.u;
    SDL_SetRenderDrawBlendMode(A.r, SDL_BLENDMODE_BLEND);
    fill(0, 0, A.w, (float)h, (SDL_Color){6, 7, 10, 210});
    fill(0, 0, 6 * u, (float)h, C_RED);
    rs_text(A.f_small, 110 * u, 300 * u, "PAUSA", C_FAINT);
    draw_menu(100 * u, 380 * u, 640 * u, pause_items, PAUSE_N, A.sel);
    if (A.sel == SUPPORT) draw_support(A.w * 0.52f, 380 * u, A.w * 0.48f - 100 * u);
    const hint hs[] = {{NAV_OK, "Seleziona", 0}, {NAV_BACK, "Riprendi", 0}};
    draw_hints(hs, 2);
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

/* ---------- navigation ---------- */

static const char *NAV_NAMES[] = {"none", "up", "down", "left", "right", "ok", "back", "menu", "start", "select", "tab-prev", "tab-next"};

static int step(int cur, int d, int n, int rep) {       /* wraps on a fresh press, clamps while held */
    int v = cur + d;
    if (v < 0) v = rep ? 0 : n - 1;
    if (v >= n) v = rep ? n - 1 : 0;
    return v;
}

static void set_value(int i, int v) {
    const setting *st = &SETTINGS[i];
    if (v < 0 || v >= st->n || v == *st->v) return;
    *st->v = v;
    settings_apply();
    settings_save();
}
static void adjust(int i, int d) {
    const setting *st = &SETTINGS[i];
    int v = *st->v + d;
    if (st->wrap) v = (v + st->n) % st->n;
    set_value(i, v < 0 ? 0 : v >= st->n ? st->n - 1 : v);
}

static void picker_open(int i) {
    A.pk_open = 1; A.pk_row = i; A.pk_sel = *SETTINGS[i].v;
    A.pk_s.n = (float)SETTINGS[i].n;
    A.pk_s.view = A.pk_s.n < 7 ? A.pk_s.n : 7;
    A.pk_s.cur = A.pk_s.tgt = 0;
    scroll_vis(&A.pk_s, A.pk_sel);
    A.pk_s.cur = A.pk_s.tgt;
}

static void switch_tab(int t) {
    A.tab = t;
    A.hits_off = 0;
    if (t == 2) { A.scr = SCR_CONTROLS; }
    else { A.scr = SCR_SETTINGS; A.set_page = t; A.set_sel = 0; A.set_s.cur = A.set_s.tgt = 0; }
}

static void open_tab(int t, screen back) {
    A.back_to = back;
    if (t == 2) A.ctl_sel = A.ctl_slot = 0;
    switch_tab(t);
}

static void leave_tabs(void) {
    static const int main_sel[3] = {1, 3, 2}, pause_sel[3] = {2, 3, 1};
    A.scr = A.back_to;
    A.sel = (A.back_to == SCR_MAIN ? main_sel : pause_sel)[A.tab];
}

static void cancel_capture(void) { A.scr = SCR_CONTROLS; A.cap_hold = 0; A.cap_end_frame = A.frame_no; }

/* One navigation step. `ptr` = it comes from a click/tap (not the nav stream).
 * Returns 0 to quit the program. */
static int do_nav(ui_nav n, int rep, int ptr) {
    if (A.frame_no >= 0 && getenv("RS_UI_LOG"))
        fprintf(stderr, "[ui] f%d %s%s%s scr=%d sel=%d set=%d ctl=%d/%d\n", A.frame_no, NAV_NAMES[n], rep ? " (rep)" : "",
                ptr ? " (ptr)" : "", A.scr, A.sel, A.set_sel, A.ctl_sel, A.ctl_slot);
    if (A.conf) {
        if (n == NAV_LEFT) A.conf_sel = 0;
        else if (n == NAV_RIGHT) A.conf_sel = 1;
        else if (n == NAV_OK) { if (A.conf_sel == 0) { if (getenv("RS_UI_LOG")) fprintf(stderr, "[ui] quit confirmed\n"); return 0; } A.conf = 0; }
        else if (n == NAV_BACK || n == NAV_MENU) A.conf = 0;
        return 1;
    }
    if (A.pk_open) {
        const int cnt = SETTINGS[A.pk_row].n;
        if (n == NAV_UP) { A.pk_sel = A.pk_sel > 0 ? A.pk_sel - 1 : 0; scroll_vis(&A.pk_s, A.pk_sel); }
        else if (n == NAV_DOWN) { A.pk_sel = A.pk_sel < cnt - 1 ? A.pk_sel + 1 : cnt - 1; scroll_vis(&A.pk_s, A.pk_sel); }
        else if (n == NAV_OK) { set_value(A.pk_row, A.pk_sel); A.pk_open = 0; }
        else if (n == NAV_BACK || n == NAV_MENU) A.pk_open = 0;
        return 1;
    }
    if (A.scr == SCR_CAPTURE) {           /* the remap listener owns the devices; only a click can cancel */
        if (ptr || n == NAV_MENU) cancel_capture();
        return 1;
    }
    switch (A.scr) {
    case SCR_MAIN:
        if (n == NAV_UP) A.sel = step(A.sel, -1, MAIN_N, rep);
        if (n == NAV_DOWN) A.sel = step(A.sel, 1, MAIN_N, rep);
        /* B on the main menu does nothing (it is how people leave submenus, so a second press must not ask to quit);
         * Esc asks, but not right after arriving here from a submenu. */
        if (n == NAV_MENU && A.now - A.scr_since > 400) { A.conf = CONF_APP; A.conf_sel = 1; }
        if (n == NAV_OK) {
            if (A.sel == 0) {
                if (SDL_GetAtomicInt(&A.preparing)) { /* busy */ }
                else if (!A.has_game) { if (A.has_files) prepare_start(NULL); else choose_iso(); }
                else if (rs_game_start(A.data) == 0) A.scr = SCR_GAME;
                else check_game();       /* the code did not load: it has to be built again */
            } else if (A.sel == 1) open_tab(0, SCR_MAIN);
            else if (A.sel == 2) open_tab(2, SCR_MAIN);
            else if (A.sel == 3) open_tab(1, SCR_MAIN);
            else if (A.sel == SUPPORT) support_open();
            else { A.conf = CONF_APP; A.conf_sel = 1; }
        }
        break;
    case SCR_SETTINGS: {
        const int rows = settings_rows(), i = settings_row(A.set_sel);
        if (n == NAV_UP) { A.set_sel = step(A.set_sel, -1, rows, rep); scroll_vis(&A.set_s, A.set_sel); }
        if (n == NAV_DOWN) { A.set_sel = step(A.set_sel, 1, rows, rep); scroll_vis(&A.set_s, A.set_sel); }
        if (i >= 0 && n == NAV_LEFT) adjust(i, -1);
        if (i >= 0 && n == NAV_RIGHT) adjust(i, 1);
        if (i >= 0 && n == NAV_OK) {
            if (SETTINGS[i].n == 2) adjust(i, *SETTINGS[i].v ? -1 : 1);
            else picker_open(i);
        }
        if (n == NAV_TAB_NEXT) switch_tab((A.tab + 1) % 3);
        if (n == NAV_TAB_PREV) switch_tab((A.tab + 2) % 3);
        if (n == NAV_BACK || n == NAV_MENU) leave_tabs();
        break;
    }
    case SCR_CONTROLS:
        if (n == NAV_UP) { A.ctl_sel = step(A.ctl_sel, -1, RS_ACT_COUNT, rep); scroll_vis(&A.ctl_s, A.ctl_sel); }
        if (n == NAV_DOWN) { A.ctl_sel = step(A.ctl_sel, 1, RS_ACT_COUNT, rep); scroll_vis(&A.ctl_s, A.ctl_sel); }
        if (n == NAV_LEFT && A.ctl_slot > 0) A.ctl_slot--;
        if (n == NAV_RIGHT && A.ctl_slot < RS_BINDS_PER_ACTION - 1) A.ctl_slot++;
        if (n == NAV_OK) { A.scr = SCR_CAPTURE; A.cap_t0 = A.now; A.cap_hold = 0; }
        if (n == NAV_SELECT) { rs_input_binds((rs_action)A.ctl_sel)[A.ctl_slot] = (rs_binding){0}; input_save(); }
        if (n == NAV_START) { rs_input_defaults(); input_save(); }
        if (n == NAV_TAB_NEXT) switch_tab((A.tab + 1) % 3);
        if (n == NAV_TAB_PREV) switch_tab((A.tab + 2) % 3);
        if (n == NAV_BACK || n == NAV_MENU) leave_tabs();
        break;
    case SCR_GAME:
        if (n == NAV_MENU) { A.scr = SCR_PAUSE; A.sel = 0; }
        break;
    case SCR_PAUSE:
        if (n == NAV_UP) A.sel = step(A.sel, -1, PAUSE_N, rep);
        if (n == NAV_DOWN) A.sel = step(A.sel, 1, PAUSE_N, rep);
        if (n == NAV_BACK || n == NAV_MENU) A.scr = SCR_GAME;
        if (n == NAV_OK) {
            if (A.sel == 0) A.scr = SCR_GAME;
            else if (A.sel == 1) open_tab(2, SCR_PAUSE);
            else if (A.sel == 2) open_tab(0, SCR_PAUSE);
            else if (A.sel == 3) open_tab(1, SCR_PAUSE);
            else if (A.sel == SUPPORT) support_open();
            else { A.conf = CONF_GAME; A.conf_sel = 1; }
        }
        break;
    default: break;
    }
    return 1;
}

/* ---------- pointer: mouse, trackpad, touch ---------- */

static scroller *drag_list(void) {
    if (A.pk_open) return &A.pk_s;
    if (A.scr == SCR_SETTINGS) return &A.set_s;
    if (A.scr == SCR_CONTROLS) return &A.ctl_s;
    return NULL;
}

/* Hovering a row selects it (mouse only, and only when the pointer really moved). */
static void hit_select(const hit *h) {
    switch (h->kind) {
    case H_MENU: A.sel = h->a; break;
    case H_SET: A.set_sel = h->a; break;
    case H_PICK: A.pk_sel = h->a; break;
    case H_CONF: A.conf_sel = h->a; break;
    case H_CTL: A.ctl_sel = h->a; A.ctl_slot = h->b; break;
    default: break;
    }
}

static int hit_activate(const hit *h) {
    int run = 1;
    switch (h->kind) {
    case H_MENU: case H_PICK: case H_CONF: case H_CTL:
        hit_select(h);
        run = do_nav(NAV_OK, 0, 1);
        break;
    case H_SET:
        hit_select(h);
        run = do_nav(h->b == 1 ? NAV_LEFT : h->b == 2 ? NAV_RIGHT : NAV_OK, 0, 1);
        break;
    case H_TAB: if (!A.conf && !A.pk_open && A.scr != SCR_CAPTURE) switch_tab(h->a); break;
    case H_SUPPORT: support_open(); break;
    case H_HINT: case H_OUT: run = do_nav((ui_nav)h->a, 0, 1); break;
    default: break;
    }
    A.nhit = 0;   /* the list is stale until the next draw */
    return run;
}

static void note_mouse(const SDL_Event *e, int touch) {
    ui_in_set_device(UI_DEV_MOUSE);
    A.real_mouse = !touch;
    (void)e;
}

/* Returns 0 to quit. */
static int on_pointer(const SDL_Event *e) {
    int run = 1;
    switch (e->type) {
    case SDL_EVENT_MOUSE_MOTION: {
        const int touch = e->motion.which == SDL_TOUCH_MOUSEID;
        const float x = e->motion.x * A.ptr_scale, y = e->motion.y * A.ptr_scale;
        if (touch) {
            if (!A.down) break;
            const float dy = y - A.down_y;
            if (!A.drag && fabsf(dy) > U(14) && drag_list()) A.drag = 1;
            if (A.drag && drag_list() && A.row_px > 0) {
                scroller *s = drag_list();
                s->tgt = s->cur = A.down_scroll - dy / A.row_px;
                scroll_clamp(s);
            }
            break;
        }
        if (x == A.px && y == A.py && A.ptr_valid) break;      /* not an actual move */
        A.px = x; A.py = y; A.ptr_valid = 1;
        note_mouse(e, 0);
        if (A.scr != SCR_CAPTURE) {
            const int i = hit_at(x, y);
            if (i >= 0) hit_select(&A.hits[i]);
        }
        break;
    }
    case SDL_EVENT_MOUSE_BUTTON_DOWN: {
        const int touch = e->button.which == SDL_TOUCH_MOUSEID;
        const float x = e->button.x * A.ptr_scale, y = e->button.y * A.ptr_scale;
        note_mouse(e, touch);
        A.px = x; A.py = y; A.ptr_valid = 1;
        if (e->button.button == SDL_BUTTON_RIGHT) { run = do_nav(NAV_BACK, 0, 1); break; }
        if (e->button.button != SDL_BUTTON_LEFT) break;
        A.down = 1; A.down_touch = touch; A.drag = 0; A.down_x = x; A.down_y = y;
        scroller *s = drag_list();
        A.down_scroll = s ? s->cur : 0;
        const int i = hit_at(x, y);
        A.down_hit = i >= 0 ? A.hits[i] : (hit){0};
        if (!touch && i >= 0) hit_select(&A.hits[i]);
        break;
    }
    case SDL_EVENT_MOUSE_BUTTON_UP: {
        if (e->button.button != SDL_BUTTON_LEFT || !A.down) break;
        A.down = 0;
        const float x = e->button.x * A.ptr_scale, y = e->button.y * A.ptr_scale;
        if (A.drag) { A.drag = 0; break; }                    /* a scroll gesture activates nothing */
        const int i = hit_at(x, y);
        if (i >= 0 && A.hits[i].kind == A.down_hit.kind && A.hits[i].a == A.down_hit.a && A.hits[i].b == A.down_hit.b) {
            const hit h = A.hits[i];
            run = hit_activate(&h);
        }
        break;
    }
    case SDL_EVENT_MOUSE_WHEEL: {
        note_mouse(e, e->wheel.which == SDL_TOUCH_MOUSEID);
        if (A.scr == SCR_CAPTURE || A.scr == SCR_GAME) break;
        const int ticks = (int)fmaxf(1.0f, fabsf(e->wheel.y) + 0.5f);
        const float dir = e->wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -e->wheel.y : e->wheel.y;
        for (int k = 0; k < ticks && run; k++) run = do_nav(dir > 0 ? NAV_UP : NAV_DOWN, 1, 0);
        break;
    }
    default: break;
    }
    return run;
}

static void bind_capture(rs_binding b) {
    rs_input_binds((rs_action)A.ctl_sel)[A.ctl_slot] = b;
    input_save();
    cancel_capture();
}

/* Holding B long enough binds it (a quick tap cancels). */
static void capture_tick(void) {
    rs_binding k;
    const int key = rs_input_capture_key(&k);     /* always taken, so the key that opened the screen is not bound */
    if (key && A.scr == SCR_CAPTURE && A.now - A.cap_t0 >= 250) {
        if (k.code == SDL_SCANCODE_ESCAPE) cancel_capture(); else bind_capture(k);
        return;
    }
    if (A.scr == SCR_CAPTURE && A.cap_hold && A.now - A.cap_hold >= 700)
        bind_capture((rs_binding){RS_BIND_BUTTON, SDL_GAMEPAD_BUTTON_EAST});
}

/* Remap capture: raw events decide the new binding. */
static void capture_event(const SDL_Event *e) {
    if (A.now - A.cap_t0 < 250) return;           /* ignore the press that opened it and its mirrors */
    if (!ui_in_pad_ok(e)) return;
    if (e->type == SDL_EVENT_GAMEPAD_BUTTON_DOWN && e->gbutton.button == SDL_GAMEPAD_BUTTON_EAST) {
        if (!A.cap_hold) A.cap_hold = A.now;       /* B cancels on a tap, binds on a hold */
        return;
    }
    if (e->type == SDL_EVENT_GAMEPAD_BUTTON_UP && e->gbutton.button == SDL_GAMEPAD_BUTTON_EAST) {
        if (A.cap_hold && A.now - A.cap_hold < 700) cancel_capture();
        A.cap_hold = 0;
        return;
    }
    rs_binding b;
    if (rs_input_capture(e, &b)) bind_capture(b);
}

/* ---------- main ---------- */

static void script_cmd(const char *c) {
    if (!strncmp(c, "family ", 7)) {
        const char *f = c + 7;
        A.fam_force = !strcmp(f, "xbox") ? RS_PAD_XBOX : !strcmp(f, "ps") ? RS_PAD_PLAYSTATION
                    : !strcmp(f, "nintendo") ? RS_PAD_NINTENDO : !strcmp(f, "deck") ? RS_PAD_STEAMDECK : -1;
    } else if (!strncmp(c, "shot ", 5)) SDL_strlcpy(A.shot_req, c + 5, sizeof A.shot_req);
    else if (!strcmp(c, "quit")) A.shot_frames = 1;
}

static void save_shot(const char *path) {
    SDL_Surface *sf = SDL_RenderReadPixels(A.r, NULL);
    if (sf) { SDL_SaveBMP(sf, path); SDL_DestroySurface(sf); }
}


static void default_paths(int argc, char **argv) {
    const char *base = SDL_GetBasePath();
    snprintf(A.data, sizeof A.data, "%swork", base ? base : "");
#if !defined(_WIN32)
    {   /* an AppImage, a Mac app (or any read-only install) cannot hold the prepared game: use the per-user dir */
        if (getenv("APPIMAGE") || (base && strstr(base, ".app/Contents/")) || (base && access(base, W_OK) != 0)) {
            char *pd = SDL_GetPrefPath("gomualbe", "ReShadows");
            if (pd) { snprintf(A.data, sizeof A.data, "%swork", pd); SDL_free(pd); }
        }
    }
#endif
    {   /* RecompLauncher's one data folder wins; --data below names the same one */
        const char *rl = SDL_getenv("RECOMPLAUNCHER_DATA");
        if (rl && *rl) SDL_strlcpy(A.data, rl, sizeof A.data);
    }
    snprintf(A.fonts, sizeof A.fonts, "%sassets/fonts", base ? base : "");
    for (int i = 1; i + 1 < argc; i++) {
        if (!strcmp(argv[i], "--data")) SDL_strlcpy(A.data, argv[i + 1], sizeof A.data);
        if (!strcmp(argv[i], "--fonts")) SDL_strlcpy(A.fonts, argv[i + 1], sizeof A.fonts);
        if (!strcmp(argv[i], "--shot")) { SDL_strlcpy(A.shot, argv[i + 1], sizeof A.shot); A.shot_frames = 90; }
        if (!strcmp(argv[i], "--shot-frames")) A.shot_frames = SDL_atoi(argv[i + 1]);
        if (!strcmp(argv[i], "--shot-every")) A.shot_every = SDL_atoi(argv[i + 1]);
        if (!strcmp(argv[i], "--size")) SDL_sscanf(argv[i + 1], "%dx%d", &A.win_w, &A.win_h);
        if (!strcmp(argv[i], "--screen")) {
            if (!strcmp(argv[i + 1], "controls")) A.scr = SCR_CONTROLS;
            if (!strcmp(argv[i + 1], "game")) A.scr = SCR_GAME;
            if (!strcmp(argv[i + 1], "pause")) A.scr = SCR_PAUSE;   /* debug: the pause menu without a game */
            if (!strcmp(argv[i + 1], "graphics")) { A.scr = SCR_SETTINGS; A.set_page = 0; }
            if (!strcmp(argv[i + 1], "audio")) { A.scr = SCR_SETTINGS; A.set_page = 1; }
        }
    }
    char user[1024];
    rs_user_dir(user, sizeof user);
    snprintf(A.cfg, sizeof A.cfg, "%scontrols.cfg", user);
    snprintf(A.settings, sizeof A.settings, "%ssettings.cfg", user);
}

/* reshadows --prepare [--game=<iso>] [--data dir]: the same preparation, headless, for recomplauncher and
 * scripts ("--prepare <iso>" works too). Without the ISO it works from what an earlier run copied, as after
 * an update. Exit code 0 on success. Prints RecompLauncher's
 * "progress <0..1> <text>" lines, and "wrong-input game <reason>" for a file that is not the game. */
static int prepare_cli(int argc, char **argv) {
    const char *iso = NULL;
    int on = 0;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--prepare")) {
            on = 1;
            if (i + 1 < argc && argv[i + 1][0] != '-') iso = argv[i + 1];
        } else if (!strncmp(argv[i], "--game=", 7) && argv[i][7]) iso = argv[i] + 7;
    }
    if (!on) return -1;
    default_paths(argc, argv);
    char err[256];
    rs_prepare_print_progress(1);
    const int rc = rs_prepare(iso, A.data, err, sizeof err);
    rs_i18n_set(rs_i18n_system());
    if (rc == RS_PREPARE_WRONG_FILE) printf("wrong-input game %s\n", rs_tr(err));
    fflush(stdout);
    if (rc != 0) { fprintf(stderr, "prepare: %s\n", rs_tr(err)); return 1; }
    if (!SDL_GetPathInfo(A.settings, NULL)) {   /* RecompLauncher shows this file: it should say what the game will use */
        settings_load();
        settings_save();
    }
    fprintf(stderr, "prepare: ok, game ready in %s\n", A.data);
    return 0;
}


#if !defined(_WIN32)
/* A crash writes the signal and a backtrace to stderr, which log_setup points at reshadows.log. */
static void crash_handler(int sig) {
    static const char msg[] = "\n*** ReShadows crashed, signal ";
    char num[4] = { (char)('0' + sig / 10 % 10), (char)('0' + sig % 10), '\n', 0 };
    (void)!write(2, msg, sizeof msg - 1);
    (void)!write(2, num, 3);
#ifdef RS_HAVE_BACKTRACE
    void *bt[64];
    backtrace_symbols_fd(bt, backtrace(bt, 64), 2);
#endif
    signal(sig, SIG_DFL);
    raise(sig);
}

/* Started from a file manager or Steam (no terminal), stderr goes nowhere: send it to <pref>/reshadows.log
 * (the previous run's log is kept as reshadows.old.log). */
static void log_setup(void) {
    static const int sigs[] = { SIGSEGV, SIGBUS, SIGFPE, SIGILL, SIGABRT };
    for (size_t i = 0; i < sizeof sigs / sizeof sigs[0]; i++) signal(sigs[i], crash_handler);
    if (isatty(2)) return;
    char pref[900], path[1024], old[1024];
    rs_user_dir(pref, sizeof pref);
    snprintf(path, sizeof path, "%sreshadows.log", pref);
    snprintf(old, sizeof old, "%sreshadows.old.log", pref);
    rename(path, old);
    const int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) return;
    dup2(fd, 2);
    close(fd);
    setvbuf(stderr, NULL, _IONBF, 0);
}
#else
/* A window program has no stderr unless its parent gave it one: write the same log as elsewhere. */
static void log_setup(void) {
    if (_fileno(stderr) >= 0 && _get_osfhandle(_fileno(stderr)) != -1) return;
    char pref[900], path[1024], old[1024];
    rs_user_dir(pref, sizeof pref);
    snprintf(path, sizeof path, "%sreshadows.log", pref);
    snprintf(old, sizeof old, "%sreshadows.old.log", pref);
    remove(old);
    rename(path, old);
    if (freopen(path, "w", stderr)) setvbuf(stderr, NULL, _IONBF, 0);
}
#endif

int main(int argc, char **argv) {
    { const int rc = prepare_cli(argc, argv); if (rc >= 0) return rc; }   /* before the log: its errors are for the caller */
    log_setup();
    SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI_STEAMDECK, "1"); /* back buttons when Steam Input is off */
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD)) { fprintf(stderr, "SDL: %s\n", SDL_GetError()); return 1; }
    default_paths(argc, argv);
    {
        const char *sc = getenv("RS_UI_SCRIPT");
        if (sc && *sc && ui_script_load(sc) == 0) A.scripted = A.nosave = 1;
    }
    rs_input_init();
    rs_input_load(A.cfg);

    A.win = SDL_CreateWindow("ReShadows", A.win_w > 0 ? A.win_w : 1280, A.win_h > 0 ? A.win_h : 800,
                             SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY | SDL_WINDOW_FULLSCREEN);
    A.r = SDL_CreateRenderer(A.win, NULL);
    if (!A.win || !A.r) { fprintf(stderr, "SDL: %s\n", SDL_GetError()); return 1; }
#ifndef _WIN32                  /* on Windows the window takes the program's own icon */
    char icon[1200];
    SDL_snprintf(icon, sizeof icon, "%sassets/icon.png", SDL_GetBasePath());
    SDL_Surface *ic = SDL_LoadPNG(icon);
    if (!ic || !SDL_SetWindowIcon(A.win, ic)) fprintf(stderr, "icon: %s\n", SDL_GetError());
    SDL_DestroySurface(ic);
#endif
    SDL_SetRenderVSync(A.r, 1);
    SDL_SetRenderDrawBlendMode(A.r, SDL_BLENDMODE_BLEND);
    SDL_HideCursor();
    ui_in_set_device(SDL_HasGamepad() ? UI_DEV_PAD : UI_DEV_KEY);
    settings_load();
    settings_apply();
    check_game();
    A.t0 = SDL_GetTicks();
    A.now = A.t0;
    if (A.shot[0]) SDL_SetWindowFullscreen(A.win, false);
    if (A.scr == SCR_GAME && (!A.has_game || rs_game_start(A.data) != 0)) {
        A.scr = SCR_MAIN;
        check_game();
        if (A.has_files && !A.has_game) { A.play_after = 1; prepare_start(NULL); }
    }
    if (A.scr == SCR_SETTINGS) A.tab = A.set_page;
    if (A.scr == SCR_CONTROLS) A.tab = 2;
    if (A.scr == SCR_SETTINGS || A.scr == SCR_CONTROLS) A.back_to = SCR_MAIN;

    for (int run = 1, was_preparing = 0; run;) {
        A.frame_no++;
        int w, h, ww = 0, wh = 0;
        SDL_GetRenderOutputSize(A.r, &w, &h);
        SDL_GetWindowSize(A.win, &ww, &wh);
        A.w = (float)w; A.h = (float)h;
        A.u = fmaxf(0.25f, fminf(h / 1080.0f, w / 1500.0f));
        A.ptr_scale = ww > 0 ? (float)w / (float)ww : 1.0f;
        if (A.scripted) { A.now = (Uint64)A.frame_no * 16; A.dt = 0.016f; }
        else { const Uint64 t = SDL_GetTicks(); A.dt = fminf(0.1f, (t - A.now) / 1000.0f); A.now = t; }
        ensure_fonts();
        {   /* a preparation that just finished may have made the game playable */
            const int now = SDL_GetAtomicInt(&A.preparing);
            if (was_preparing && !now) {
                check_game();
                if (A.play_after && A.has_game && A.scr == SCR_MAIN && rs_game_start(A.data) == 0) A.scr = SCR_GAME;
                A.play_after = 0;
            }
            was_preparing = now;
        }
        if (A.scripted) {
            SDL_Event se;
            char cmd[256];
            for (int k; (k = ui_script_next(A.frame_no, &se, cmd, sizeof cmd));) {
                if (k == 1) SDL_PushEvent(&se); else script_cmd(cmd);
            }
        }
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            if (e.type == SDL_EVENT_QUIT) run = 0;
            const ui_dev dev0 = ui_in_device();
            rs_input_event(&e);
            ui_in_event(&e, A.now);
            if (e.type == SDL_EVENT_KEY_DOWN && dev0 == UI_DEV_PAD && !rs_input_key_down(e.key.scancode))
                ui_in_set_device(UI_DEV_PAD);     /* an echo of the pad does not change the button names */
            if (e.type == SDL_EVENT_KEY_DOWN && e.key.scancode == SDL_SCANCODE_F11)
            { S.fullscreen = !(SDL_GetWindowFlags(A.win) & SDL_WINDOW_FULLSCREEN);
                SDL_SetWindowFullscreen(A.win, S.fullscreen != 0); settings_save(); }
            else if (run) {
                if (A.scr == SCR_CAPTURE) capture_event(&e);
                if (!on_pointer(&e)) run = 0;
            }
        }
        capture_tick();
        /* Start must never open our menu: on the Deck's desktop Steam types Esc with it, whenever it likes. */
        ui_in_ignore_esc(A.scr == SCR_GAME && rs_input_pad_in_use());
        for (ui_navev ne; run && ui_in_pop(&ne, A.now);) {
            if (A.cap_end_frame == A.frame_no) continue;   /* the press that ended a remap must not also act */
            const int scr0 = A.scr;
            if (!do_nav(ne.nav, ne.repeat, 0)) run = 0;
            if (A.scr != scr0) A.scr_since = A.now;
        }
        if (A.scr == SCR_GAME) {
            uint32_t b; uint8_t ax, ay;
            rs_input_poll(&b, &ax, &ay);
            rs_game_input(b, ax, ay);
            update_prompts();
        } else if (rs_game_running()) {
            rs_game_input(0, 128, 128); /* menus own the controller */
        }
        char live_shot[700] = "";
        if (!rs_game_live(live_shot, sizeof live_shot) && !getenv("RS_LIVE") && rs_game_running())
            rs_game_pause(A.scr != SCR_GAME);
        {
            const int want = A.real_mouse && ui_in_device() == UI_DEV_MOUSE && A.scr != SCR_GAME;
            if (want != A.cursor_on) { if (want) SDL_ShowCursor(); else SDL_HideCursor(); A.cursor_on = want; }
        }
        A.nhit = 0; A.clip_on = 0;
        if (rs_game_running()) draw_game(w, h);
        else draw_background(w, h);
        A.hits_off = A.conf || A.pk_open;                  /* a modal covers everything below it */
        if (A.scr == SCR_MAIN) draw_main(w, h);
        else if (A.scr == SCR_SETTINGS) {
            if (rs_game_running()) fill(0, 0, (float)w, (float)h, (SDL_Color){6, 7, 10, 230});
            draw_settings(w, h);
        }
        else if (A.scr == SCR_CONTROLS || A.scr == SCR_CAPTURE) {
            if (rs_game_running()) fill(0, 0, (float)w, (float)h, (SDL_Color){6, 7, 10, 230});
            draw_controls(w, h);
        } else if (A.scr == SCR_PAUSE) draw_pause(w, h);
        A.hits_off = 0;
        if (A.pk_open) draw_picker();
        if (A.conf) draw_confirm();
        if (A.shot[0] && A.shot_every > 0 && ++A.shot_count % A.shot_every == 0) {
            char path[1100];
            SDL_snprintf(path, sizeof path, "%s_%04d.bmp", A.shot, A.shot_count / A.shot_every);
            save_shot(path);
        }
        if (A.shot[0] && A.shot_req[0]) {   /* scripted named screenshot: <shot minus .bmp>_<name>.bmp */
            char base[1024], path[1200];
            SDL_strlcpy(base, A.shot, sizeof base);
            const size_t bl = strlen(base);
            if (bl > 4 && !SDL_strcasecmp(base + bl - 4, ".bmp")) base[bl - 4] = 0;
            SDL_snprintf(path, sizeof path, "%s_%s.bmp", base, A.shot_req);
            save_shot(path);
            A.shot_req[0] = 0;
        }
        if (A.shot[0] && --A.shot_frames == 0) {
            save_shot(A.shot);
            if (rs_game_running()) rs_game_debug_dump();
            run = 0;
        }
        if (live_shot[0]) save_shot(live_shot);
        SDL_RenderPresent(A.r);
    }
    rs_code_cancel();        /* do not leave compilers running */
    for (int i = 0; i < 300 && SDL_GetAtomicInt(&A.preparing); i++) SDL_Delay(10);
    fflush(stdout);
    _Exit(0); /* the game's threads are not unwound */
}
