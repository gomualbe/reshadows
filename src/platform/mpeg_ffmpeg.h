/* ReShadows -- PSMF cutscenes through FFmpeg (LGPL), loaded at run time if
 * present; without it movies are skipped. */
#ifndef RS_MPEG_FFMPEG_H
#define RS_MPEG_FFMPEG_H
#ifdef __cplusplus
extern "C" {
#endif
/* Loads FFmpeg, indexes the game's .pmf movies under data_dir and installs the
 * psprecomp sceMpeg provider. Returns 1 if movies will play, 0 otherwise. */
int  rs_mpeg_ffmpeg_init(const char *data_dir);
void rs_mpeg_ffmpeg_shutdown(void);
#ifdef __cplusplus
}
#endif
#endif
