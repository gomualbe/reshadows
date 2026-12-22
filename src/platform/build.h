#pragma once
#include <stddef.h>

/* The game's code: a library made on this PC from the player's BOOT.BIN (see build.c). */
int  rs_code_available(const char *data);
/* Make it from <data>/disc. 0, or -1 with a message (Italian, for the UI) in err. progress gets 0..100. */
int  rs_code_build(const char *data, void (*progress)(int pct), char *err, size_t errn);
/* The program is closing: a build that is running, or about to, ends its programs and returns -1. */
void rs_code_cancel(void);
/* Load it and return the function that registers the game's functions, or NULL. A library that does not load is
 * deleted, so the next Play makes it again. */
typedef void (*rs_code_register_fn)(void);
rs_code_register_fn rs_code_load(const char *data);
