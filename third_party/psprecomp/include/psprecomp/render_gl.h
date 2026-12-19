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
 * 0xAABBGGRR 480x272, into `out`. Context thread only. Returns 0 on success,
 * -1 if nothing is on display yet. When the game displays memory the GPU never
 * drew into, falls back to reading VRAM. */
int psp_gl_frame(uint32_t *out);

#endif
