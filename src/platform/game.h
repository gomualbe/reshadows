/* ReShadows -- the recompiled game, run on its own thread inside our window. */
#ifndef RS_GAME_H
#define RS_GAME_H

#include <stddef.h>
#include <stdint.h>

/* Folder of the player's own files (settings, controls, savedata/, log), with a trailing slash.
 * RecompLauncher names one data folder in RECOMPLAUNCHER_DATA: then it is <that>/user/.
 * Otherwise the system's per-user folder. The folder is created. */
void rs_user_dir(char *out, size_t n);

/* data_dir holds boot_reloc.elf, disc/ and code/ (made by the prepare step). */
int  rs_game_available(const char *data_dir);         /* everything is there */
int  rs_game_files_available(const char *data_dir);   /* the files from the ISO are; the code may be missing */
int  rs_game_start(const char *data_dir);   /* 0 if the boot thread started */
int  rs_game_running(void);
void rs_game_debug_dump(void);  /* stderr: HLE counters (debug runs) */
/* 480x272 0xAABBGGRR, returns -1 until the game has shown a frame */
/* Frame size is 480*S x 272*S, S = rs_game_scale() (1 unless the GPU renderer runs at a higher internal scale). */
int  rs_game_scale(void);
/* Frame width in pixels (480*S, or wider with the GPU renderer's widescreen "Formato"). */
int  rs_game_width(void);
/* Renderer for the next game start: gpu = 0 software / 1 OpenGL, scale = internal resolution multiplier (GPU only). */
void rs_game_set_renderer(int gpu, int scale, int aspect);   /* aspect: 0 original, 1 16:9, 2 21:9 */
int  rs_game_frame(uint32_t *pixels);
void rs_game_pause(int on);         /* freezes the game at its next frame; menus are over it */
/* RS_LIVE=<dir>: play step by step (test aid, see game.c). 1 and a path when a screenshot is due. */
int  rs_game_live(char *shot, size_t n);
void rs_game_input(uint32_t buttons, uint8_t ax, uint8_t ay);
void rs_game_set_volume(float v);   /* 0..1, takes effect at once */
/* In-game button prompts: the label to draw in place of the PSP cross,
 * circle, square, triangle, START, L and R (e.g. "A", "B", "X", "Y", "MENU"), or
 * NULL to keep the PSP glyph. font_path is a TTF for the letters. Cheap to call with
 * unchanged labels. */
void rs_game_set_prompts(const char *const labels[7], const char *font_path);

#endif
