#pragma once
#include <stddef.h>

/* Copy the game's files out of the player's ISO into <data> and build the
 * relocated boot image. Returns 0, or -1 with a message (Italian, for the UI)
 * in err. Safe to run on a worker thread; rs_prepare_progress() reads 0..100
 * from any thread (-1 before the first run). */
int rs_prepare(const char *iso_path, const char *data, char *err, size_t errn);
int rs_prepare_progress(void);
