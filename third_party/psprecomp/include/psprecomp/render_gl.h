/* psprecomp -- OpenGL 3.3 core backend ("gl"). See docs/gpu-renderer.md in the
 * ReShadows tree. SDL-free: the host owns the window and the context and
 * hands over a function loader.
 *
 * Threading: draw() runs on the GE (or guest) thread and only *records*;
 * every GL call happens inside psp_gl_frame(), on the thread that made the
 * context current (the host's main thread). */
#ifndef PSPRECOMP_RENDER_GL_H
#define PSPRECOMP_RENDER_GL_H

#include <stdint.h>


/* Give the backend its GL entry points. Call on the context thread, with the
 * context current, before the game starts. `scale` is the internal render
 * scale (1 = native 480x272). Returns 0 if every needed function resolved. */
int psp_gl_attach(void *(*getproc)(const char *name), int scale);

/* Run everything recorded so far and copy the displayed framebuffer, as
 * 0xAABBGGRR (480*S) x (272*S) pixels, into `out`; S = psp_gl_scale(). Context
 * thread only. Returns 0 on success, -1 if there is nothing new to show (the
 * copy is collected asynchronously, one call late). When the game displays
 * memory the GPU never drew into, falls back to reading VRAM. */
int psp_gl_frame(uint32_t *out);

/* Test aid: save the frame the *next* present() shows as a PPM at `path`.
 * Callable from the recording thread; the file is written once the host has
 * run the queue up to that present. */
void psp_gl_shot(const char *path);

/* Internal scale S (>= 1) chosen at attach time; the size of psp_gl_frame's output is 480S x 272S. */
int psp_gl_scale(void);
/* Frame width in pixels (480*S unless a widescreen aspect is set; height is always 272*S). */
int psp_gl_width(void);
/* Widescreen: aspect spec like "16:9", "16:10", "21:9" ("" = original). After psp_gl_attach, before the game runs. */
void psp_gl_set_aspect(const char *spec);

#endif
