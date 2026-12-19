# GPU renderer (phase 1)

`RS_RENDERER=gl` (default `sw`). OpenGL 3.3 core, GLSL 330 at run time, no GL headers/loader library
(`third_party/psprecomp/src/render_gl.c` takes a `getproc` from the host). `RS_GL_SCALE=n` sets the
internal scale S (default 1; every FBO/viewport/scissor size goes through S).

## Seams (found in survey)
- `psp_render_backend` already existed: `src/hle/ge.c` decodes vertices, transforms, lights and viewport-maps
  on the CPU and calls `backend->draw(prim, verts, n, psp_draw_state*)`. The GL backend hooks exactly there.
- Presentation was a poll: `app.c` -> `rs_game_frame()` -> `psp_display_read()` converts VRAM on every UI frame.
  Now `sceDisplaySetFrameBuf` calls `backend->present()` and `rs_game_frame()` calls `psp_gl_frame()`.
- psprecomp stays SDL-free; `src/platform/game.c` makes the context and passes `SDL_GL_GetProcAddress`.

## Threading
The GE runs on its own host thread (`ge_thread`), the guest on another. GL contexts are bound to one thread,
so: **record on the GE thread, execute on the main thread.** `draw/set_target/present/vram_write` only append
`gl_cmd`s + vertices to a queue under a mutex (texture decode and hashing also happen there, because that is
when guest memory has the right contents). `psp_gl_frame()` (main thread, once per UI frame) swaps the queue
out in O(1), runs it, blits the shown FBO into a 480x272 FBO and reads it back. Rejected: a GL context on the
GE thread (shared textures + presenting from another thread complicates the SDL_Renderer window and macOS)
and a render thread of its own (nothing to gain over the UI thread at 60 Hz). Back-pressure: producer waits
(max 2 s) when >96 MB is queued. Guest frames per UI frame are unbounded, so `RS_NOPACE` still runs free.

## Pipeline
- Primitives become triangle lists (sprites -> 2 triangles, strips/fans expanded); flat colour = last vertex
  (`glProvokingVertex(LAST)`), gouraud via a second varying; perspective via (u/w, v/w, 1/w) per vertex.
- Uber-shader: texture function (all 5 modes, alpha/double), alpha test, clear mode. Blend, depth, scissor,
  colour mask are fixed function; SFIX is folded into the source colour so SFIX and DFIX can differ.
- Textures: decoded to RGBA8 with `psp_tex_fetch`, cached by (addr, fmt, size, swizzle, CLUT hash, content
  hash), LRU, 256 MB; content hash memoised until the next frame boundary. `tex_host` (button prompts) works.
- One FBO (RGBA8 + depth32f, 512x272 x S) per guest framebuffer address. A texture whose address is a known
  framebuffer is sampled straight from that FBO (render-to-texture). Movie CSC (`sceMpegAvcCsc`) calls
  `psp_render_vram_write`, which uploads into the destination FBO when it is one.

## Not done / known gaps
Stencil, colour test, logic ops, dithering, colour mask state, lines/points (sw skips them too), blend op 5
(abs diff -> add), blend factors 8/9 (2*dst alpha, approximated), SFIX+alpha-doubling combos, CPU reads of
GPU-written VRAM, depth-buffer reads, texture/FBO aliasing at non-matching offsets, CPU writes into a shown
framebuffer other than the movie CSC (falls back to VRAM read only if no FBO exists for the shown address),
mipmaps, S>1 for CPU uploads is nearest. Present path reads back (480x272 RGBA, ~0.5 MB) into the existing
SDL texture; phase 2 should present the FBO directly.
