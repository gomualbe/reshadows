#include "input.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* sceCtrl button bits */
enum {
    PSP_SELECT = 0x0001, PSP_START = 0x0008, PSP_UP = 0x0010, PSP_RIGHT = 0x0020,
    PSP_DOWN = 0x0040, PSP_LEFT = 0x0080, PSP_L = 0x0100, PSP_R = 0x0200,
    PSP_TRIANGLE = 0x1000, PSP_CIRCLE = 0x2000, PSP_CROSS = 0x4000, PSP_SQUARE = 0x8000
};

static const uint32_t act_bits[RS_ACT_COUNT] = {
    PSP_CROSS, PSP_CIRCLE, PSP_SQUARE, PSP_TRIANGLE, PSP_L, PSP_R, PSP_START, PSP_SELECT,
    PSP_UP, PSP_DOWN, PSP_LEFT, PSP_RIGHT, 0, 0, 0, 0
};

static const char *act_names[RS_ACT_COUNT] = {
    "Croce", "Cerchio", "Quadrato", "Triangolo", "L", "R", "Start", "Select",
    "Croce direzionale su", "Croce direzionale giù", "Croce direzionale sinistra", "Croce direzionale destra",
    "Analogico su", "Analogico giù", "Analogico sinistra", "Analogico destra"
};

static const char *act_keys[RS_ACT_COUNT] = {
    "cross", "circle", "square", "triangle", "l", "r", "start", "select",
    "up", "down", "left", "right", "stick_up", "stick_down", "stick_left", "stick_right"
};

static rs_binding binds[RS_ACT_COUNT][RS_BINDS_PER_ACTION];
static SDL_Gamepad *pads[8];
static rs_pad_family last_family = RS_PAD_KEYBOARD;

#define AXIS_PRESS 16000

/* Steam's desktop layout types keys along with the pad: A also sends Enter, B Esc, the D-pad the arrows. Those echoes
 * must not reach the game (Enter is START) nor turn the prompts into keyboard ones. Once a pad has been used, a key
 * counts only if no pad control is held and none moved within ECHO_NS of it, before or after; that key then hands the
 * game back to the keyboard, whose next keys act at once. */
#define ECHO_NS (120 * SDL_NS_PER_MS)
#define AXIS_TOUCHED 8000
enum { KEY_UP, KEY_WAITING, KEY_DOWN, KEY_ECHO };
static uint8_t key_st[SDL_SCANCODE_COUNT];
static Uint64 key_at[SDL_SCANCODE_COUNT];
static int pad_owner;                /* the pad was used last */
static Uint64 pad_at;                /* last time one of its controls moved */
static uint32_t pad_btns, pad_axes;  /* controls held, all pads together */
static int key_new;                  /* key just accepted, for the remap screen */

static rs_binding B(int code) { rs_binding b = {RS_BIND_BUTTON, (int16_t)code}; return b; }
static rs_binding K(int code) { rs_binding b = {RS_BIND_KEY, (int16_t)code}; return b; }
static rs_binding AP(int code) { rs_binding b = {RS_BIND_AXIS_POS, (int16_t)code}; return b; }
static rs_binding AN(int code) { rs_binding b = {RS_BIND_AXIS_NEG, (int16_t)code}; return b; }

void rs_input_defaults(void) {
    memset(binds, 0, sizeof binds);
    /* positional: PSP Cross is the bottom face button on every pad */
    binds[RS_ACT_CROSS][0] = B(SDL_GAMEPAD_BUTTON_SOUTH);    binds[RS_ACT_CROSS][2] = K(SDL_SCANCODE_K);
    binds[RS_ACT_CIRCLE][0] = B(SDL_GAMEPAD_BUTTON_EAST);    binds[RS_ACT_CIRCLE][2] = K(SDL_SCANCODE_L);
    binds[RS_ACT_SQUARE][0] = B(SDL_GAMEPAD_BUTTON_WEST);    binds[RS_ACT_SQUARE][2] = K(SDL_SCANCODE_J);
    binds[RS_ACT_TRIANGLE][0] = B(SDL_GAMEPAD_BUTTON_NORTH); binds[RS_ACT_TRIANGLE][2] = K(SDL_SCANCODE_I);
    binds[RS_ACT_L][0] = B(SDL_GAMEPAD_BUTTON_LEFT_SHOULDER);  binds[RS_ACT_L][1] = AP(SDL_GAMEPAD_AXIS_LEFT_TRIGGER);  binds[RS_ACT_L][2] = K(SDL_SCANCODE_Q);
    binds[RS_ACT_R][0] = B(SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER); binds[RS_ACT_R][1] = AP(SDL_GAMEPAD_AXIS_RIGHT_TRIGGER); binds[RS_ACT_R][2] = K(SDL_SCANCODE_E);
    binds[RS_ACT_START][0] = B(SDL_GAMEPAD_BUTTON_START);    binds[RS_ACT_START][2] = K(SDL_SCANCODE_RETURN);
    binds[RS_ACT_SELECT][0] = B(SDL_GAMEPAD_BUTTON_BACK);    binds[RS_ACT_SELECT][2] = K(SDL_SCANCODE_BACKSPACE);
    binds[RS_ACT_UP][0] = B(SDL_GAMEPAD_BUTTON_DPAD_UP);       binds[RS_ACT_UP][2] = K(SDL_SCANCODE_UP);
    binds[RS_ACT_DOWN][0] = B(SDL_GAMEPAD_BUTTON_DPAD_DOWN);   binds[RS_ACT_DOWN][2] = K(SDL_SCANCODE_DOWN);
    binds[RS_ACT_LEFT][0] = B(SDL_GAMEPAD_BUTTON_DPAD_LEFT);   binds[RS_ACT_LEFT][2] = K(SDL_SCANCODE_LEFT);
    binds[RS_ACT_RIGHT][0] = B(SDL_GAMEPAD_BUTTON_DPAD_RIGHT); binds[RS_ACT_RIGHT][2] = K(SDL_SCANCODE_RIGHT);
    binds[RS_ACT_STICK_UP][0] = AN(SDL_GAMEPAD_AXIS_LEFTY);    binds[RS_ACT_STICK_UP][2] = K(SDL_SCANCODE_W);
    binds[RS_ACT_STICK_DOWN][0] = AP(SDL_GAMEPAD_AXIS_LEFTY);  binds[RS_ACT_STICK_DOWN][2] = K(SDL_SCANCODE_S);
    binds[RS_ACT_STICK_LEFT][0] = AN(SDL_GAMEPAD_AXIS_LEFTX);  binds[RS_ACT_STICK_LEFT][2] = K(SDL_SCANCODE_A);
    binds[RS_ACT_STICK_RIGHT][0] = AP(SDL_GAMEPAD_AXIS_LEFTX); binds[RS_ACT_STICK_RIGHT][2] = K(SDL_SCANCODE_D);
}

static SDL_Gamepad *pad_open(SDL_JoystickID id) {
    SDL_Gamepad *g = SDL_OpenGamepad(id);
    if (g) fprintf(stderr, "pad: %s (%04X:%04X)\n", SDL_GetGamepadName(g) ? SDL_GetGamepadName(g) : "?", SDL_GetGamepadVendor(g), SDL_GetGamepadProduct(g));
    return g;
}

void rs_input_init(void) {
    rs_input_defaults();
    int n = 0;
    SDL_JoystickID *ids = SDL_GetGamepads(&n);
    for (int i = 0; i < n && i < 8; i++) pads[i] = pad_open(ids[i]);
    SDL_free(ids);
}

static rs_pad_family family_of(SDL_Gamepad *g) {
    if (!g) return RS_PAD_GENERIC;
    if (SDL_GetGamepadVendor(g) == 0x28DE) {
        const Uint16 p = SDL_GetGamepadProduct(g);
        const char *deck = SDL_getenv("SteamDeck");
        if (p == 0x1205 || (p == 0x11FF && deck && *deck == '1')) return RS_PAD_STEAMDECK;   /* 11FF: Steam's virtual pad */
    }
    switch (SDL_GetGamepadType(g)) {
    case SDL_GAMEPAD_TYPE_XBOX360: case SDL_GAMEPAD_TYPE_XBOXONE: return RS_PAD_XBOX;
    case SDL_GAMEPAD_TYPE_PS3: case SDL_GAMEPAD_TYPE_PS4: case SDL_GAMEPAD_TYPE_PS5: return RS_PAD_PLAYSTATION;
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO:
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_LEFT:
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_RIGHT:
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_PAIR: return RS_PAD_NINTENDO;
    default: return RS_PAD_XBOX; /* most generic pads print Xbox-style labels */
    }
}

static void key_echo(int sc) {
    static int told;
    key_st[sc] = KEY_ECHO;
    if (!told++) fprintf(stderr, "input: key %s ignored, it came with the pad\n", SDL_GetScancodeName((SDL_Scancode)sc));
}

static void pad_moved(Uint64 t, int pressed, SDL_JoystickID which) {
    pad_at = t;
    if (!pressed) return;
    pad_owner = 1;
    last_family = family_of(SDL_GetGamepadFromID(which));
    for (int i = 0; i < SDL_SCANCODE_COUNT; i++)       /* the echo can come first */
        if (key_st[i] == KEY_WAITING || (key_st[i] == KEY_DOWN && t < key_at[i] + ECHO_NS)) key_echo(i);
}

static void key_accept(int sc) {
    key_st[sc] = KEY_DOWN;
    key_new = sc;
    if (sc == SDL_SCANCODE_ESCAPE) return;      /* Steam types it for Start, perhaps late: it proves no keyboard */
    pad_owner = 0;
    last_family = RS_PAD_KEYBOARD;
}

int rs_input_pad_in_use(void) { return pad_owner; }

void rs_input_settle(Uint64 now) {
    for (int i = 0; i < SDL_SCANCODE_COUNT; i++)
        if (key_st[i] == KEY_WAITING && now >= key_at[i] + ECHO_NS) key_accept(i);
}

int rs_input_key_down(int scancode) {
    return scancode > 0 && scancode < SDL_SCANCODE_COUNT && key_st[scancode] == KEY_DOWN;
}

void rs_input_event(const SDL_Event *e) {
    const Uint64 t = e->common.timestamp;
    switch (e->type) {
    case SDL_EVENT_GAMEPAD_ADDED:
        for (int i = 0; i < 8; i++) if (!pads[i]) { pads[i] = pad_open(e->gdevice.which); break; }
        break;
    case SDL_EVENT_GAMEPAD_REMOVED:
        for (int i = 0; i < 8; i++)
            if (pads[i] && SDL_GetGamepadID(pads[i]) == e->gdevice.which) { SDL_CloseGamepad(pads[i]); pads[i] = NULL; }
        pad_btns = pad_axes = 0;
        break;
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
        pad_btns |= 1u << (e->gbutton.button & 31);
        pad_moved(t, 1, e->gbutton.which);
        break;
    case SDL_EVENT_GAMEPAD_BUTTON_UP:
        pad_btns &= ~(1u << (e->gbutton.button & 31));
        pad_moved(t, 0, e->gbutton.which);
        break;
    case SDL_EVENT_GAMEPAD_AXIS_MOTION: {
        const int v = e->gaxis.value < 0 ? -(int)e->gaxis.value : e->gaxis.value;
        const uint32_t bit = 1u << (e->gaxis.axis & 31);
        if (v > AXIS_TOUCHED || (pad_axes & bit)) pad_moved(t, v > AXIS_PRESS, e->gaxis.which);
        if (v > AXIS_TOUCHED) pad_axes |= bit; else pad_axes &= ~bit;
        break;
    }
    case SDL_EVENT_KEY_DOWN: {
        const int sc = e->key.scancode;
        if (e->key.repeat || sc <= 0 || sc >= SDL_SCANCODE_COUNT) break;
        key_at[sc] = t;
        if (!pad_owner) key_accept(sc);
        else if (pad_btns || pad_axes || t < pad_at + ECHO_NS) key_echo(sc);
        else key_st[sc] = KEY_WAITING;
        break;
    }
    case SDL_EVENT_KEY_UP: {
        const int sc = e->key.scancode;
        if (sc <= 0 || sc >= SDL_SCANCODE_COUNT) break;
        /* A short tap still hands over to the keyboard, though the game does not see it. */
        if (key_st[sc] == KEY_WAITING && t < pad_at + ECHO_NS) key_st[sc] = KEY_ECHO;
        if (key_st[sc] == KEY_WAITING) key_accept(sc);
        key_st[sc] = KEY_UP;
        break;
    }
    default: break;
    }
}

static int bind_value(rs_binding b) {
    if (b.kind == RS_BIND_KEY) return rs_input_key_down(b.code) ? 32767 : 0;
    int best = 0;
    for (int i = 0; i < 8; i++) {
        SDL_Gamepad *g = pads[i];
        if (!g) continue;
        int v = 0;
        if (b.kind == RS_BIND_BUTTON) v = SDL_GetGamepadButton(g, (SDL_GamepadButton)b.code) ? 32767 : 0;
        else if (b.kind == RS_BIND_AXIS_POS) v = SDL_GetGamepadAxis(g, (SDL_GamepadAxis)b.code);
        else if (b.kind == RS_BIND_AXIS_NEG) v = -SDL_GetGamepadAxis(g, (SDL_GamepadAxis)b.code);
        if (v > best) best = v;
    }
    return best;
}

static int action_value(rs_action a) {
    int best = 0;
    for (int k = 0; k < RS_BINDS_PER_ACTION; k++) {
        if (binds[a][k].kind == RS_BIND_NONE) continue;
        int v = bind_value(binds[a][k]);
        if (v > best) best = v;
    }
    return best > 32767 ? 32767 : best;
}

void rs_input_poll(uint32_t *buttons, uint8_t *ax, uint8_t *ay) {
    rs_input_settle(SDL_GetTicksNS());
    uint32_t m = 0;
    for (int a = 0; a < RS_ACT_STICK_UP; a++)
        if (action_value((rs_action)a) > AXIS_PRESS) m |= act_bits[a];
    int x = action_value(RS_ACT_STICK_RIGHT) - action_value(RS_ACT_STICK_LEFT);
    int y = action_value(RS_ACT_STICK_DOWN) - action_value(RS_ACT_STICK_UP);
    *buttons = m;
    *ax = (uint8_t)(128 + x * 127 / 32767);
    *ay = (uint8_t)(128 + y * 127 / 32767);
}

rs_binding *rs_input_binds(rs_action a) { return binds[a]; }
const char *rs_action_name(rs_action a) { return act_names[a]; }
rs_pad_family rs_input_family(void) { return last_family; }

const char *rs_family_name(rs_pad_family f) {
    static const char *n[] = {"Tastiera", "Xbox", "PlayStation", "Nintendo", "Steam Deck", "Controller"};
    return n[f];
}

static const char *button_label(int b, rs_pad_family f) {
    /* rows: Xbox, PlayStation, Nintendo, Steam Deck */
    int col = f == RS_PAD_PLAYSTATION ? 1 : f == RS_PAD_NINTENDO ? 2 : f == RS_PAD_STEAMDECK ? 3 : 0;
    static const char *t[][4] = {
        [SDL_GAMEPAD_BUTTON_SOUTH] = {"A", "Croce", "B", "A"},
        [SDL_GAMEPAD_BUTTON_EAST] = {"B", "Cerchio", "A", "B"},
        [SDL_GAMEPAD_BUTTON_WEST] = {"X", "Quadrato", "Y", "X"},
        [SDL_GAMEPAD_BUTTON_NORTH] = {"Y", "Triangolo", "X", "Y"},
        [SDL_GAMEPAD_BUTTON_BACK] = {"View", "Create", "-", "View"},
        [SDL_GAMEPAD_BUTTON_GUIDE] = {"Xbox", "PS", "Home", "Steam"},
        [SDL_GAMEPAD_BUTTON_START] = {"Menu", "Options", "+", "Menu"},
        [SDL_GAMEPAD_BUTTON_LEFT_STICK] = {"LS", "L3", "L stick", "L3"},
        [SDL_GAMEPAD_BUTTON_RIGHT_STICK] = {"RS", "R3", "R stick", "R3"},
        [SDL_GAMEPAD_BUTTON_LEFT_SHOULDER] = {"LB", "L1", "L", "L1"},
        [SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER] = {"RB", "R1", "R", "R1"},
        [SDL_GAMEPAD_BUTTON_DPAD_UP] = {"Su", "Su", "Su", "Su"},
        [SDL_GAMEPAD_BUTTON_DPAD_DOWN] = {"Giù", "Giù", "Giù", "Giù"},
        [SDL_GAMEPAD_BUTTON_DPAD_LEFT] = {"Sinistra", "Sinistra", "Sinistra", "Sinistra"},
        [SDL_GAMEPAD_BUTTON_DPAD_RIGHT] = {"Destra", "Destra", "Destra", "Destra"},
        [SDL_GAMEPAD_BUTTON_MISC1] = {"Share", "Mic", "Capture", "..."},
        [SDL_GAMEPAD_BUTTON_RIGHT_PADDLE1] = {"P1", "RB pad", "SR", "R4"},
        [SDL_GAMEPAD_BUTTON_LEFT_PADDLE1] = {"P3", "LB pad", "SL", "L4"},
        [SDL_GAMEPAD_BUTTON_RIGHT_PADDLE2] = {"P2", "RB pad 2", "SR2", "R5"},
        [SDL_GAMEPAD_BUTTON_LEFT_PADDLE2] = {"P4", "LB pad 2", "SL2", "L5"},
        [SDL_GAMEPAD_BUTTON_TOUCHPAD] = {"Touchpad", "Touchpad", "Touchpad", "Trackpad"},
    };
    if (b < 0 || b >= (int)(sizeof t / sizeof t[0]) || !t[b][col]) return "?";
    return t[b][col];
}

static const char *axis_label(int a, int neg, rs_pad_family f) {
    int col = f == RS_PAD_PLAYSTATION ? 1 : f == RS_PAD_NINTENDO ? 2 : f == RS_PAD_STEAMDECK ? 3 : 0;
    static const char *trig[2][4] = {{"LT", "L2", "ZL", "L2"}, {"RT", "R2", "ZR", "R2"}};
    static const char *sticks[4][2] = {
        {"Levetta sin. destra", "Levetta sin. sinistra"}, {"Levetta sin. giù", "Levetta sin. su"},
        {"Levetta des. destra", "Levetta des. sinistra"}, {"Levetta des. giù", "Levetta des. su"}};
    if (a == SDL_GAMEPAD_AXIS_LEFT_TRIGGER) return trig[0][col];
    if (a == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) return trig[1][col];
    if (a >= 0 && a < 4) return sticks[a][neg];
    return "?";
}

const char *rs_binding_label(rs_binding b, rs_pad_family f) {
    switch (b.kind) {
    case RS_BIND_BUTTON: return button_label(b.code, f == RS_PAD_KEYBOARD ? RS_PAD_XBOX : f);
    case RS_BIND_AXIS_POS: return axis_label(b.code, 0, f == RS_PAD_KEYBOARD ? RS_PAD_XBOX : f);
    case RS_BIND_AXIS_NEG: return axis_label(b.code, 1, f == RS_PAD_KEYBOARD ? RS_PAD_XBOX : f);
    case RS_BIND_KEY: return SDL_GetScancodeName((SDL_Scancode)b.code);
    default: return "-";
    }
}

int rs_input_capture(const SDL_Event *e, rs_binding *out) {
    if (e->type == SDL_EVENT_GAMEPAD_BUTTON_DOWN) { *out = B(e->gbutton.button); return 1; }
    if (e->type == SDL_EVENT_GAMEPAD_AXIS_MOTION && (e->gaxis.value > 24000 || e->gaxis.value < -24000)) {
        *out = e->gaxis.value > 0 ? AP(e->gaxis.axis) : AN(e->gaxis.axis);
        return 1;
    }
    return 0;
}

int rs_input_capture_key(rs_binding *out) {
    rs_input_settle(SDL_GetTicksNS());
    if (!key_new) return 0;
    *out = K(key_new);
    key_new = 0;
    return 1;
}

int rs_input_save(const char *path) {
    FILE *f = fopen(path, "w");
    if (!f) return -1;
    for (int a = 0; a < RS_ACT_COUNT; a++) {
        fprintf(f, "%s=", act_keys[a]);
        for (int k = 0; k < RS_BINDS_PER_ACTION; k++)
            fprintf(f, "%s%d:%d", k ? "," : "", binds[a][k].kind, binds[a][k].code);
        fputc('\n', f);
    }
    fclose(f);
    return 0;
}

int rs_input_load(const char *path) {
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    char line[256];
    while (fgets(line, sizeof line, f)) {
        char *eq = strchr(line, '=');
        if (!eq) continue;
        *eq = 0;
        for (int a = 0; a < RS_ACT_COUNT; a++) {
            if (strcmp(line, act_keys[a])) continue;
            int k0, c0, k1, c1, k2, c2;
            if (sscanf(eq + 1, "%d:%d,%d:%d,%d:%d", &k0, &c0, &k1, &c1, &k2, &c2) == 6) {
                binds[a][0] = (rs_binding){(uint8_t)k0, (int16_t)c0};
                binds[a][1] = (rs_binding){(uint8_t)k1, (int16_t)c1};
                binds[a][2] = (rs_binding){(uint8_t)k2, (int16_t)c2};
            }
        }
    }
    fclose(f);
    return 0;
}
