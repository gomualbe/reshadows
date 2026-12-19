/* ReShadows -- ATRAC3plus music through FFmpeg (LGPL), loaded at run time if
 * present; without it tracks play as silence. */
#ifndef RS_ATRAC_FFMPEG_H
#define RS_ATRAC_FFMPEG_H

#ifdef __cplusplus
extern "C" {
#endif

/* Loads FFmpeg, indexes the game's .at3 streams under data_dir and installs the
 * psprecomp ATRAC provider. Returns 1 if music will play, 0 otherwise (the game
 * still runs, music is silent). */
int  rs_atrac_ffmpeg_init(const char *data_dir);
void rs_atrac_ffmpeg_shutdown(void);

/* The FFmpeg loader, shared with the movie player (mpeg_ffmpeg.c). */
int   rs_ffmpeg_load(void);
void *rs_ffmpeg_func(const char *name);

#ifdef __cplusplus
}
#endif
#endif
