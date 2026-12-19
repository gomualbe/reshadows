/* ReShadows -- headless UI test script. Drafted by the local Qwen model, reviewed and
 * fixed by hand (up-event types, uninitialised args, stable sort). */
#include "uiscript.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_ENTRIES 4096

typedef struct { int frame, is_text; SDL_Event ev; char text[256]; } entry;

static entry *g_e;
static int g_count, g_pos;

static int parse_scancode(const char *n) {
    if (!SDL_strcasecmp(n, "enter")) return SDL_SCANCODE_RETURN;
    if (!SDL_strcasecmp(n, "esc")) return SDL_SCANCODE_ESCAPE;
    SDL_Scancode sc = SDL_GetScancodeFromName(n);
    return sc == SDL_SCANCODE_UNKNOWN ? -1 : (int)sc;
}

static int parse_button(const char *n) {
    static const struct { const char *n; int b; } t[] = {
        {"a", SDL_GAMEPAD_BUTTON_SOUTH}, {"b", SDL_GAMEPAD_BUTTON_EAST}, {"x", SDL_GAMEPAD_BUTTON_WEST},
        {"y", SDL_GAMEPAD_BUTTON_NORTH}, {"back", SDL_GAMEPAD_BUTTON_BACK}, {"start", SDL_GAMEPAD_BUTTON_START},
        {"guide", SDL_GAMEPAD_BUTTON_GUIDE}, {"lstick", SDL_GAMEPAD_BUTTON_LEFT_STICK},
        {"rstick", SDL_GAMEPAD_BUTTON_RIGHT_STICK}, {"lb", SDL_GAMEPAD_BUTTON_LEFT_SHOULDER},
        {"rb", SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER}, {"up", SDL_GAMEPAD_BUTTON_DPAD_UP},
        {"down", SDL_GAMEPAD_BUTTON_DPAD_DOWN}, {"left", SDL_GAMEPAD_BUTTON_DPAD_LEFT},
        {"right", SDL_GAMEPAD_BUTTON_DPAD_RIGHT}};
    for (size_t i = 0; i < sizeof t / sizeof t[0]; i++) if (!SDL_strcasecmp(n, t[i].n)) return t[i].b;
    return -1;
}

static int parse_axis(const char *n) {
    if (!SDL_strcasecmp(n, "lx")) return SDL_GAMEPAD_AXIS_LEFTX;
    if (!SDL_strcasecmp(n, "ly")) return SDL_GAMEPAD_AXIS_LEFTY;
    if (!SDL_strcasecmp(n, "rx")) return SDL_GAMEPAD_AXIS_RIGHTX;
    if (!SDL_strcasecmp(n, "ry")) return SDL_GAMEPAD_AXIS_RIGHTY;
    return -1;
}

static entry *add(int frame) {
    if (g_count >= MAX_ENTRIES) return NULL;
    entry *e = &g_e[g_count++];
    SDL_zerop(e);
    e->frame = frame;
    return e;
}

static void add_key(int fr, int sc, bool down) {
    entry *e = add(fr); if (!e) return;
    e->ev.type = e->ev.key.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
    e->ev.key.scancode = (SDL_Scancode)sc;
    e->ev.key.down = down;
    e->ev.key.key = SDL_GetKeyFromScancode((SDL_Scancode)sc, SDL_KMOD_NONE, false);
}
static void add_pad(int fr, int b, bool down, int id) {
    entry *e = add(fr); if (!e) return;
    e->ev.type = e->ev.gbutton.type = down ? SDL_EVENT_GAMEPAD_BUTTON_DOWN : SDL_EVENT_GAMEPAD_BUTTON_UP;
    e->ev.gbutton.which = (SDL_JoystickID)id; e->ev.gbutton.button = (Uint8)b; e->ev.gbutton.down = down;
}
static void add_axis(int fr, int a, int v, int id) {
    entry *e = add(fr); if (!e) return;
    e->ev.type = e->ev.gaxis.type = SDL_EVENT_GAMEPAD_AXIS_MOTION;
    e->ev.gaxis.which = (SDL_JoystickID)id; e->ev.gaxis.axis = (Uint8)a; e->ev.gaxis.value = (Sint16)v;
}
static void add_move(int fr, SDL_MouseID who, float x, float y, float dx, float dy) {
    entry *e = add(fr); if (!e) return;
    e->ev.type = e->ev.motion.type = SDL_EVENT_MOUSE_MOTION;
    e->ev.motion.which = who; e->ev.motion.x = x; e->ev.motion.y = y;
    e->ev.motion.xrel = dx; e->ev.motion.yrel = dy;
}
static void add_btn(int fr, SDL_MouseID who, int button, bool down, float x, float y) {
    entry *e = add(fr); if (!e) return;
    e->ev.type = e->ev.button.type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
    e->ev.button.which = who; e->ev.button.button = (Uint8)button; e->ev.button.down = down;
    e->ev.button.clicks = 1; e->ev.button.x = x; e->ev.button.y = y;
}
static void add_click(int fr, SDL_MouseID who, int button, float x, float y) {
    add_move(fr, who, x, y, 0, 0); add_btn(fr, who, button, true, x, y); add_btn(fr, who, button, false, x, y);
}

int ui_script_load(const char *path) {
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    g_e = (entry *)malloc(MAX_ENTRIES * sizeof(entry));
    if (!g_e) { fclose(f); return -1; }
    g_count = g_pos = 0;
    char line[512];
    while (fgets(line, sizeof line, f)) {
        char *p = line, cmd[64] = "", args[384] = "";
        while (*p == ' ' || *p == '\t') p++;
        if (*p == '#' || *p == '\n' || *p == '\r' || !*p) continue;
        int frame, n = 0;
        if (sscanf(p, "%d %63s %n", &frame, cmd, &n) < 2) continue;
        SDL_strlcpy(args, p + n, sizeof args);
        for (char *q = args + strlen(args); q > args && (q[-1] == '\n' || q[-1] == '\r'); ) *--q = 0;
        for (char *q = cmd; *q; q++) *q = (char)tolower((unsigned char)*q);
        char nm[64] = "";
        float x = 0, y = 0, x2 = 0, y2 = 0;
        int v = 0, id = 1;
        if (!strcmp(cmd, "key") || !strcmp(cmd, "keydown") || !strcmp(cmd, "keyup")) {
            sscanf(args, "%63s", nm);
            const int sc = parse_scancode(nm);
            if (sc < 0) continue;
            if (strcmp(cmd, "keyup")) add_key(frame, sc, true);
            if (strcmp(cmd, "keydown")) add_key(frame, sc, false);
        } else if (!strcmp(cmd, "pad") || !strcmp(cmd, "paddown") || !strcmp(cmd, "padup")) {
            sscanf(args, "%63s %d", nm, &id);
            const int b = parse_button(nm);
            if (b < 0) continue;
            if (strcmp(cmd, "padup")) add_pad(frame, b, true, id);
            if (strcmp(cmd, "paddown")) add_pad(frame, b, false, id);
        } else if (!strcmp(cmd, "axis")) {
            sscanf(args, "%63s %d %d", nm, &v, &id);
            const int a = parse_axis(nm);
            if (a >= 0) add_axis(frame, a, v, id);
        } else if (!strcmp(cmd, "mouse")) {
            sscanf(args, "%f %f", &x, &y); add_move(frame, 1, x, y, 0, 0);
        } else if (!strcmp(cmd, "click") || !strcmp(cmd, "rclick")) {
            sscanf(args, "%f %f", &x, &y); add_click(frame, 1, cmd[0] == 'r' ? SDL_BUTTON_RIGHT : SDL_BUTTON_LEFT, x, y);
        } else if (!strcmp(cmd, "wheel")) {
            sscanf(args, "%f", &y);
            entry *e = add(frame);
            if (e) { e->ev.type = e->ev.wheel.type = SDL_EVENT_MOUSE_WHEEL; e->ev.wheel.which = 1; e->ev.wheel.y = y; }
        } else if (!strcmp(cmd, "tap")) {
            sscanf(args, "%f %f", &x, &y); add_click(frame, SDL_TOUCH_MOUSEID, SDL_BUTTON_LEFT, x, y);
        } else if (!strcmp(cmd, "drag")) {
            sscanf(args, "%f %f %f %f", &x, &y, &x2, &y2);
            add_move(frame, SDL_TOUCH_MOUSEID, x, y, 0, 0);
            add_btn(frame, SDL_TOUCH_MOUSEID, SDL_BUTTON_LEFT, true, x, y);
            for (int i = 1; i <= 6; i++) {
                const float t = i / 6.0f;
                add_move(frame, SDL_TOUCH_MOUSEID, x + (x2 - x) * t, y + (y2 - y) * t, (x2 - x) / 6, (y2 - y) / 6);
            }
            add_btn(frame, SDL_TOUCH_MOUSEID, SDL_BUTTON_LEFT, false, x2, y2);
        } else {                       /* text command: family / shot / quit ... */
            entry *e = add(frame);
            if (e) { e->is_text = 1; SDL_snprintf(e->text, sizeof e->text, "%s%s%s", cmd, args[0] ? " " : "", args); }
        }
    }
    fclose(f);
    for (int i = 1; i < g_count; i++) {      /* stable insertion sort by frame */
        entry t = g_e[i];
        int j = i - 1;
        while (j >= 0 && g_e[j].frame > t.frame) { g_e[j + 1] = g_e[j]; j--; }
        g_e[j + 1] = t;
    }
    return 0;
}

int ui_script_active(void) { return g_e && g_pos < g_count; }

int ui_script_next(int frame, SDL_Event *ev, char *cmd, size_t cmdsz) {
    if (!g_e || g_pos >= g_count || g_e[g_pos].frame > frame) return 0;
    entry *e = &g_e[g_pos++];
    if (e->is_text) { SDL_strlcpy(cmd, e->text, cmdsz); return 2; }
    *ev = e->ev;
    return 1;
}
