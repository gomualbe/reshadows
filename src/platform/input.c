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

void rs_input_init(void) {
    rs_input_defaults();
    int n = 0;
    SDL_JoystickID *ids = SDL_GetGamepads(&n);
    for (int i = 0; i < n && i < 8; i++) pads[i] = SDL_OpenGamepad(ids[i]);
    SDL_free(ids);
}

static rs_pad_family family_of(SDL_Gamepad *g) {
    if (!g) return RS_PAD_GENERIC;
    if (SDL_GetGamepadVendor(g) == 0x28DE && SDL_GetGamepadProduct(g) == 0x1205) return RS_PAD_STEAMDECK;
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

void rs_input_event(const SDL_Event *e) {
    switch (e->type) {
    case SDL_EVENT_GAMEPAD_ADDED:
        for (int i = 0; i < 8; i++) if (!pads[i]) { pads[i] = SDL_OpenGamepad(e->gdevice.which); break; }
        break;
    case SDL_EVENT_GAMEPAD_REMOVED:
        for (int i = 0; i < 8; i++)
            if (pads[i] && SDL_GetGamepadID(pads[i]) == e->gdevice.which) { SDL_CloseGamepad(pads[i]); pads[i] = NULL; }
        break;
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
        last_family = family_of(SDL_GetGamepadFromID(e->gbutton.which));
        break;
    case SDL_EVENT_GAMEPAD_AXIS_MOTION:
        if (e->gaxis.value > AXIS_PRESS || e->gaxis.value < -AXIS_PRESS)
            last_family = family_of(SDL_GetGamepadFromID(e->gaxis.which));
        break;
    case SDL_EVENT_KEY_DOWN:
        last_family = RS_PAD_KEYBOARD;
        break;
    default: break;
    }
}

static int bind_value(rs_binding b, const bool *keys) {
    if (b.kind == RS_BIND_KEY) return keys[b.code] ? 32767 : 0;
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

static int action_value(rs_action a, const bool *keys) {
    int best = 0;
    for (int k = 0; k < RS_BINDS_PER_ACTION; k++) {
        if (binds[a][k].kind == RS_BIND_NONE) continue;
        int v = bind_value(binds[a][k], keys);
        if (v > best) best = v;
    }
    return best > 32767 ? 32767 : best;
}

void rs_input_poll(uint32_t *buttons, uint8_t *ax, uint8_t *ay) {
    const bool *keys = SDL_GetKeyboardState(NULL);
    uint32_t m = 0;
    for (int a = 0; a < RS_ACT_STICK_UP; a++)
        if (action_value((rs_action)a, keys) > AXIS_PRESS) m |= act_bits[a];
    int x = action_value(RS_ACT_STICK_RIGHT, keys) - action_value(RS_ACT_STICK_LEFT, keys);
    int y = action_value(RS_ACT_STICK_DOWN, keys) - action_value(RS_ACT_STICK_UP, keys);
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
    if (e->type == SDL_EVENT_KEY_DOWN && !e->key.repeat) { *out = K(e->key.scancode); return 1; }
    return 0;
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
