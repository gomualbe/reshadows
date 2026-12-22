/* ReShadows -- one navigation stream for the menus (gamepad, keyboard), with
 * de-duplication of mirrored devices and our own auto-repeat. */
#ifndef RS_UINPUT_H
#define RS_UINPUT_H

#include <SDL3/SDL.h>

typedef enum {
    NAV_NONE, NAV_UP, NAV_DOWN, NAV_LEFT, NAV_RIGHT, NAV_OK, NAV_BACK, NAV_MENU,
    NAV_START, NAV_SELECT, NAV_TAB_PREV, NAV_TAB_NEXT
} ui_nav;

typedef enum { UI_DEV_PAD, UI_DEV_KEY, UI_DEV_MOUSE } ui_dev;

typedef struct { ui_nav nav; int repeat; } ui_navev;

#define UI_DEDUPE_MS 120
#define UI_REPEAT_DELAY_MS 350
#define UI_REPEAT_RATE_MS 90

/* Feed every SDL event; `now` is a millisecond clock. */
void ui_in_event(const SDL_Event *e, Uint64 now);
/* Next navigation (auto-repeats are generated here). Returns 0 when empty. */
int ui_in_pop(ui_navev *out, Uint64 now);
/* 1 if a gamepad event belongs to the pad used last (or is not a gamepad event). */
int ui_in_pad_ok(const SDL_Event *e);
ui_dev ui_in_device(void);
void ui_in_ignore_esc(int on);        /* Esc does nothing while on */
void ui_in_set_device(ui_dev d);
/* Forget held directions (screen changes, focus loss). */
void ui_in_release_all(void);

#endif
