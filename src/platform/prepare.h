#pragma once
#include <stddef.h>

/* Copy the game's files out of the player's ISO into <data>, build the
 * relocated boot image and the game's code (build.c). iso_path may be NULL when
 * the files are there already and only the code is missing. What is there already, from the same ISO, is
 * not made again. Returns 0, or -1 / RS_PREPARE_WRONG_FILE with a message (Italian, for the UI)
 * in err. Safe to run on a worker thread; rs_prepare_progress() reads 0..100
 * from any thread (-1 before the first run). */
#define RS_PREPARE_WRONG_FILE (-2)   /* the file is not the supported game */
void rs_prepare_print_progress(int on);   /* "progress 0.42 ..." lines on stdout */
int rs_prepare(const char *iso_path, const char *data, char *err, size_t errn);
int rs_prepare_progress(void);
int rs_prepare_building(void);            /* past the copy: the code is being built */
