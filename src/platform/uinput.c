#include "uinput.h"

#define SLOTS 6              /* 0 = keyboard, 1..5 = gamepad instances */
#define QN 32
#define AXIS_ON 24000
#define AXIS_OFF 12000

static SDL_JoystickID pad_ids[SLOTS];
static SDL_JoystickID active_pad;
static unsigned btn_held[SLOTS], stick_held[SLOTS];   /* bit n = direction ui_nav n-1 (UP..RIGHT) */
static ui_navev q[QN];
static int q_head, q_n;
static struct { int dir; Uint64 next; } rep;
static struct { ui_nav nav; int src; Uint64 t; } last = { NAV_NONE, -1, 0 };
static ui_dev dev = UI_DEV_PAD;
/* Esc waits ESC_HOLD_MS: Steam's desktop layout sends it along with a pad button (Menu/≡, B), in either order,
 * and then it must not open the launcher menu. */
#define ESC_HOLD_MS 120
static Uint64 esc_at, pad_btn_at;
static int esc_pending, esc_off;

static int slot_of(SDL_JoystickID id) {
    for (int i = 1; i < SLOTS; i++) if (pad_ids[i] == id) return i;
    for (int i = 1; i < SLOTS; i++) if (!pad_ids[i]) { pad_ids[i] = id; return i; }
    pad_ids[SLOTS - 1] = id;
    return SLOTS - 1;
}

static void push(ui_nav n, int repeat) {
    if (q_n == QN) return;
    q[(q_head + q_n++) % QN] = (ui_navev){ n, repeat };
}

static unsigned held_mask(void) {
    unsigned m = 0;
    for (int i = 0; i < SLOTS; i++) m |= btn_held[i] | stick_held[i];
    return m;
}

/* Emit one navigation unless an identical one from another source just happened. */
/* Back and Menu count as one for the dedupe: Steam's desktop layout sends Esc along with the pad's B. */
static ui_nav dedupe_class(ui_nav n) { return n == NAV_MENU ? NAV_BACK : n; }

static int emit(ui_nav n, int src, Uint64 now) {
    if (dedupe_class(last.nav) == dedupe_class(n) && last.src != src && now - last.t < UI_DEDUPE_MS) return 0;
    last.nav = n; last.src = src; last.t = now;
    push(n, 0);
    return 1;
}

static void press_dir(ui_nav n, int slot, unsigned *held, Uint64 now) {
    const unsigned bit = 1u << n;
    if (*held & bit) return;
    *held |= bit;
    if (emit(n, slot, now)) { rep.dir = (int)n; rep.next = now + UI_REPEAT_DELAY_MS; }
}

static ui_nav dir_of_key(SDL_Scancode s) {
    switch (s) {
    case SDL_SCANCODE_UP: case SDL_SCANCODE_W: return NAV_UP;
    case SDL_SCANCODE_DOWN: case SDL_SCANCODE_S: return NAV_DOWN;
    case SDL_SCANCODE_LEFT: case SDL_SCANCODE_A: return NAV_LEFT;
    case SDL_SCANCODE_RIGHT: case SDL_SCANCODE_D: return NAV_RIGHT;
    default: return NAV_NONE;
    }
}

static ui_nav dir_of_button(int b) {
    switch (b) {
    case SDL_GAMEPAD_BUTTON_DPAD_UP: return NAV_UP;
    case SDL_GAMEPAD_BUTTON_DPAD_DOWN: return NAV_DOWN;
    case SDL_GAMEPAD_BUTTON_DPAD_LEFT: return NAV_LEFT;
    case SDL_GAMEPAD_BUTTON_DPAD_RIGHT: return NAV_RIGHT;
    default: return NAV_NONE;
    }
}

static ui_nav action_of_button(int b) {
    switch (b) {
    case SDL_GAMEPAD_BUTTON_SOUTH: return NAV_OK;
    case SDL_GAMEPAD_BUTTON_EAST: return NAV_BACK;
    case SDL_GAMEPAD_BUTTON_START: return NAV_START;
    case SDL_GAMEPAD_BUTTON_BACK: return NAV_SELECT;
    case SDL_GAMEPAD_BUTTON_GUIDE: case SDL_GAMEPAD_BUTTON_RIGHT_STICK: return NAV_MENU;   /* R3: the PSP has none */
    case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER: return NAV_TAB_PREV;
    case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER: return NAV_TAB_NEXT;
    default: return NAV_NONE;
    }
}

static ui_nav action_of_key(SDL_Scancode s) {
    switch (s) {
    case SDL_SCANCODE_RETURN: case SDL_SCANCODE_KP_ENTER: case SDL_SCANCODE_SPACE: return NAV_OK;
    case SDL_SCANCODE_BACKSPACE: return NAV_BACK;
    case SDL_SCANCODE_HOME: return NAV_START;
    case SDL_SCANCODE_DELETE: return NAV_SELECT;
    case SDL_SCANCODE_Q: case SDL_SCANCODE_PAGEUP: return NAV_TAB_PREV;
    case SDL_SCANCODE_E: case SDL_SCANCODE_PAGEDOWN: return NAV_TAB_NEXT;
    default: return NAV_NONE;
    }
}

void ui_in_event(const SDL_Event *e, Uint64 now) {
    switch (e->type) {
    case SDL_EVENT_KEY_DOWN: {
        dev = UI_DEV_KEY;
        if (e->key.repeat) break;              /* we repeat on our own */
        if (e->key.scancode == SDL_SCANCODE_ESCAPE) { esc_pending = 1; esc_at = now; break; }
        ui_nav d = dir_of_key(e->key.scancode);
        if (d) press_dir(d, 0, &btn_held[0], now);
        else { ui_nav a = action_of_key(e->key.scancode); if (a) emit(a, 0, now); }
        break;
    }
    case SDL_EVENT_KEY_UP: {
        ui_nav d = dir_of_key(e->key.scancode);
        if (d) btn_held[0] &= ~(1u << d);
        break;
    }
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN: {
        const SDL_JoystickID id = e->gbutton.which;
        const int slot = slot_of(id);
        active_pad = id;                       /* any button press switches the active pad */
        pad_btn_at = now;
        dev = UI_DEV_PAD;
        ui_nav d = dir_of_button(e->gbutton.button);
        if (d) press_dir(d, slot, &btn_held[slot], now);
        else { ui_nav a = action_of_button(e->gbutton.button); if (a) emit(a, slot, now); }
        break;
    }
    case SDL_EVENT_GAMEPAD_BUTTON_UP: {
        ui_nav d = dir_of_button(e->gbutton.button);
        if (d) btn_held[slot_of(e->gbutton.which)] &= ~(1u << d);
        break;
    }
    case SDL_EVENT_GAMEPAD_AXIS_MOTION: {
        const int ax = e->gaxis.axis;
        if (ax != SDL_GAMEPAD_AXIS_LEFTX && ax != SDL_GAMEPAD_AXIS_LEFTY) break;
        const int slot = slot_of(e->gaxis.which), v = e->gaxis.value;
        const unsigned neg = 1u << (ax == SDL_GAMEPAD_AXIS_LEFTY ? NAV_UP : NAV_LEFT);
        const unsigned pos = 1u << (ax == SDL_GAMEPAD_AXIS_LEFTY ? NAV_DOWN : NAV_RIGHT);
        const ui_nav nneg = ax == SDL_GAMEPAD_AXIS_LEFTY ? NAV_UP : NAV_LEFT;
        const ui_nav npos = ax == SDL_GAMEPAD_AXIS_LEFTY ? NAV_DOWN : NAV_RIGHT;
        if ((v > -AXIS_OFF && v < AXIS_OFF)) { stick_held[slot] &= ~(neg | pos); break; }
        if (v > -AXIS_ON && v < AXIS_ON) break;                  /* hysteresis band: keep the state */
        if (active_pad && e->gaxis.which != active_pad) break;   /* a mirrored/idle pad must not steer */
        if (!active_pad) active_pad = e->gaxis.which;
        dev = UI_DEV_PAD;
        if (v < 0) { stick_held[slot] &= ~pos; press_dir(nneg, slot, &stick_held[slot], now); }
        else { stick_held[slot] &= ~neg; press_dir(npos, slot, &stick_held[slot], now); }
        break;
    }
    case SDL_EVENT_GAMEPAD_REMOVED:
        for (int i = 1; i < SLOTS; i++) if (pad_ids[i] == e->gdevice.which) { pad_ids[i] = 0; btn_held[i] = stick_held[i] = 0; }
        if (active_pad == e->gdevice.which) active_pad = 0;
        break;
    case SDL_EVENT_WINDOW_FOCUS_LOST:
        ui_in_release_all();
        break;
    default: break;
    }
}

int ui_in_pop(ui_navev *out, Uint64 now) {
    if (esc_pending && now - esc_at >= ESC_HOLD_MS) {
        esc_pending = 0;
        const Uint64 d = pad_btn_at > esc_at ? pad_btn_at - esc_at : esc_at - pad_btn_at;
        if (!esc_off && (!pad_btn_at || d > ESC_HOLD_MS)) emit(NAV_MENU, 0, now);
    }
    if (rep.dir) {
        if (!(held_mask() & (1u << rep.dir))) rep.dir = 0;
        else if (now >= rep.next) {
            push((ui_nav)rep.dir, 1);
            rep.next = (now > rep.next + UI_REPEAT_RATE_MS ? now : rep.next) + UI_REPEAT_RATE_MS;
        }
    }
    if (!q_n) return 0;
    *out = q[q_head];
    q_head = (q_head + 1) % QN;
    q_n--;
    return 1;
}

int ui_in_pad_ok(const SDL_Event *e) {
    SDL_JoystickID id;
    switch (e->type) {
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN: case SDL_EVENT_GAMEPAD_BUTTON_UP: id = e->gbutton.which; break;
    case SDL_EVENT_GAMEPAD_AXIS_MOTION: id = e->gaxis.which; break;
    default: return 1;
    }
    return !active_pad || id == active_pad;
}

void ui_in_ignore_esc(int on) { esc_off = on; }

ui_dev ui_in_device(void) { return dev; }
void ui_in_set_device(ui_dev d) { dev = d; }

void ui_in_release_all(void) {
    for (int i = 0; i < SLOTS; i++) btn_held[i] = stick_held[i] = 0;
    rep.dir = 0;
}
