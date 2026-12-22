/* Keys that only echo the pad (Steam's desktop layout) must not reach the game. */
#include "../src/platform/input.h"
#include <stdio.h>

static int fails;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "line %d: %s\n", __LINE__, #c); fails++; } } while (0)
#define MS SDL_NS_PER_MS

static void key(int down, int sc, Uint64 ms) {
    SDL_Event e = {0};
    e.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
    e.common.timestamp = ms * MS; e.key.scancode = (SDL_Scancode)sc;
    rs_input_event(&e);
}
static void btn(int down, int b, Uint64 ms) {
    SDL_Event e = {0};
    e.type = down ? SDL_EVENT_GAMEPAD_BUTTON_DOWN : SDL_EVENT_GAMEPAD_BUTTON_UP;
    e.common.timestamp = ms * MS; e.gbutton.button = (Uint8)b;
    rs_input_event(&e);
}
static void axis(int v, Uint64 ms) {
    SDL_Event e = {0};
    e.type = SDL_EVENT_GAMEPAD_AXIS_MOTION;
    e.common.timestamp = ms * MS; e.gaxis.axis = SDL_GAMEPAD_AXIS_LEFTX; e.gaxis.value = (Sint16)v;
    rs_input_event(&e);
}
static int on(int sc, Uint64 ms) { rs_input_settle(ms * MS); return rs_input_key_down(sc); }

int main(void) {
    const int ENTER = SDL_SCANCODE_RETURN, A = SDL_GAMEPAD_BUTTON_SOUTH;
    /* a keyboard alone acts at once */
    key(1, ENTER, 1000); CHECK(on(ENTER, 1000)); CHECK(rs_input_family() == RS_PAD_KEYBOARD);
    key(0, ENTER, 1050); CHECK(!on(ENTER, 1050));
    /* pad first, then its echo; it stays an echo however long A is held */
    btn(1, A, 2000); key(1, ENTER, 2005); CHECK(!on(ENTER, 2005)); CHECK(!on(ENTER, 4000));
    CHECK(rs_input_family() != RS_PAD_KEYBOARD);
    btn(0, A, 4000); key(0, ENTER, 4010); CHECK(!on(ENTER, 4500));
    /* echo first, then the pad */
    key(1, ENTER, 5000); CHECK(!on(ENTER, 5001)); btn(1, A, 5010); CHECK(!on(ENTER, 5300));
    btn(0, A, 5400); key(0, ENTER, 5405); CHECK(!on(ENTER, 6000));
    /* the stick held far while the desktop layout types arrows */
    axis(20000, 7000); key(1, SDL_SCANCODE_RIGHT, 7600); CHECK(!on(SDL_SCANCODE_RIGHT, 8000));
    key(0, SDL_SCANCODE_RIGHT, 8100); axis(0, 8100);
    CHECK(rs_input_family() != RS_PAD_KEYBOARD);
    /* a real key after the pad: accepted after a moment, the next ones at once */
    key(1, SDL_SCANCODE_K, 9000); CHECK(!on(SDL_SCANCODE_K, 9050)); CHECK(on(SDL_SCANCODE_K, 9130));
    CHECK(rs_input_family() == RS_PAD_KEYBOARD);
    key(1, ENTER, 9200); CHECK(on(ENTER, 9200));
    key(0, SDL_SCANCODE_K, 9300); key(0, ENTER, 9300);
    /* a short tap hands over to the keyboard too */
    btn(1, A, 10000); btn(0, A, 10050); key(1, ENTER, 11000); key(0, ENTER, 11040);
    CHECK(rs_input_family() == RS_PAD_KEYBOARD); key(1, ENTER, 11200); CHECK(on(ENTER, 11200)); key(0, ENTER, 11250);
    /* echo first while the keyboard owns the game: taken back at once */
    key(1, ENTER, 12000); btn(1, A, 12010); CHECK(!on(ENTER, 12010));
    btn(0, A, 12050); key(0, ENTER, 12050);
    /* Start held: Esc comes with it, long after it, or after its release, and never takes over from the pad */
    const int ESC = SDL_SCANCODE_ESCAPE, START = SDL_GAMEPAD_BUTTON_START;
    btn(1, START, 13000); key(1, ESC, 13500); on(ESC, 14000); CHECK(rs_input_pad_in_use());
    key(0, ESC, 14000); btn(0, START, 14000);
    key(1, ESC, 14600); on(ESC, 15000); CHECK(rs_input_pad_in_use()); CHECK(rs_input_family() != RS_PAD_KEYBOARD);
    key(0, ESC, 15000);
    key(1, SDL_SCANCODE_K, 16000); on(SDL_SCANCODE_K, 16200); CHECK(!rs_input_pad_in_use());
    printf(fails ? "%d failed\n" : "ok\n", fails);
    return fails != 0;
}
