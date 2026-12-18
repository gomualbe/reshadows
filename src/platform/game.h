/* ReShadows -- the recompiled game, run on its own thread inside our window. */
#ifndef RS_GAME_H
#define RS_GAME_H

#include <stdint.h>

/* data_dir holds boot_reloc.elf and disc/ (made by the prepare step). */
int  rs_game_available(const char *data_dir);
int  rs_game_start(const char *data_dir);   /* 0 if the boot thread started */
int  rs_game_running(void);
void rs_game_debug_dump(void);  /* stderr: HLE counters (debug runs) */
/* 480x272 0xAABBGGRR, returns -1 until the game has shown a frame */
int  rs_game_frame(uint32_t *pixels);
void rs_game_input(uint32_t buttons, uint8_t ax, uint8_t ay);
void rs_game_set_volume(float v);   /* 0..1, takes effect at once */
/* In-game button prompts: the label to draw in place of the PSP cross,
 * circle, square, triangle and START (e.g. "A", "B", "X", "Y", "MENU"), or
 * NULL to keep the PSP glyph. font_path is a TTF for the letters. Cheap to call with
 * unchanged labels. */
void rs_game_set_prompts(const char *const labels[5], const char *font_path);

#endif
