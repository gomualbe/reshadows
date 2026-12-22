/* ReShadows -- any controller (SDL3 gamepads + keyboard), remappable, with
 * button names that follow the controller family in use. */
#ifndef RS_INPUT_H
#define RS_INPUT_H

#include <SDL3/SDL.h>
#include <stdint.h>

/* The PSP controls the game reads, in display order. */
typedef enum {
    RS_ACT_CROSS, RS_ACT_CIRCLE, RS_ACT_SQUARE, RS_ACT_TRIANGLE,
    RS_ACT_L, RS_ACT_R, RS_ACT_START, RS_ACT_SELECT,
    RS_ACT_UP, RS_ACT_DOWN, RS_ACT_LEFT, RS_ACT_RIGHT,
    RS_ACT_STICK_UP, RS_ACT_STICK_DOWN, RS_ACT_STICK_LEFT, RS_ACT_STICK_RIGHT,
    RS_ACT_COUNT
} rs_action;

typedef enum { RS_BIND_NONE, RS_BIND_BUTTON, RS_BIND_AXIS_POS, RS_BIND_AXIS_NEG, RS_BIND_KEY } rs_bind_kind;
typedef struct { uint8_t kind; int16_t code; } rs_binding;

#define RS_BINDS_PER_ACTION 3

typedef enum {
    RS_PAD_KEYBOARD, RS_PAD_XBOX, RS_PAD_PLAYSTATION, RS_PAD_NINTENDO, RS_PAD_STEAMDECK, RS_PAD_GENERIC
} rs_pad_family;

void rs_input_init(void);
void rs_input_defaults(void);
int  rs_input_load(const char *path);
int  rs_input_save(const char *path);

/* Feed every SDL event here (hot-plug, last-used device tracking). */
void rs_input_event(const SDL_Event *e);

/* Accept the keys that waited to be told from echoes of the pad (see input.c). Polling does it too. */
void rs_input_settle(Uint64 now);
int  rs_input_pad_in_use(void);                  /* the pad was used last; Esc alone does not change that */
int  rs_input_key_down(int scancode);             /* held, and not an echo of the pad */

/* Current PSP state: sceCtrl button mask and analog stick (0..255, 128 centre). */
void rs_input_poll(uint32_t *buttons, uint8_t *ax, uint8_t *ay);

rs_binding *rs_input_binds(rs_action a);          /* RS_BINDS_PER_ACTION slots */
const char *rs_action_name(rs_action a);          /* "Croce", "Cerchio", ... */
rs_pad_family rs_input_family(void);              /* family of the last device used */
const char *rs_family_name(rs_pad_family f);
/* Name of a binding as printed on the active controller (e.g. "RB" / "R1" / "R"). */
const char *rs_binding_label(rs_binding b, rs_pad_family f);

/* Turn a pad event into a binding while the remap screen is listening.
 * Returns 1 and fills *out when the event is a usable press. */
int rs_input_capture(const SDL_Event *e, rs_binding *out);
/* The same for the keyboard, once per frame: the last key accepted since the previous call. */
int rs_input_capture_key(rs_binding *out);

#endif
