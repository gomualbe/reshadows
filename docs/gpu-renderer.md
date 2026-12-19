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

## Phase 2/3 additions
- **Comparing with software** (`RS_GL_TEE=<threshold>`): every draw also goes to the software rasteriser; each presented frame is
  compared with the software frame (mean abs RGB diff, printed as `tee N diff`) and frames above the threshold are saved as
  `tee_NNNNN_{gl,sw}.ppm` in `RS_TEE_DIR` (max `RS_TEE_MAX`, at least 25 frames apart). The software copy is read at the *next*
  present (the GE may still be finishing the shown buffer). Movie frames compare badly (the CPU writes them) - ignore those.
  `RS_SHOT_GUEST=N` + `RS_SHOT_PREFIX` saves every N-th guest frame (sceDisplaySetFrameBuf) as PPM, any renderer; with it the
  input script is keyed to guest frames (x2). Runs are not deterministic frame for frame, hence the tee.
- **Shader blending** for what fixed-function cannot do: blend op 5 (abs diff, factors ignored as in the software path) and
  factors 8/9 (2 x dst alpha). The draw copies the scissor box of the target into a texture and blends in the fragment shader.
- **Present**: the shown FBO is blitted to a 480S x 272S FBO and read back through two PBOs (async, one UI tick late); no GPU stall.
  Showing the FBO without any readback needs the window's SDL_Renderer to be OpenGL and share textures with our context -
  not done; the readback is ~1 ms.
- **Internal scale** `RS_GL_SCALE=1..4` (or Settings: "Risoluzione interna"): FBOs, viewport, scissor scale; CPU uploads
  (movie CSC) are upscaled bilinearly; the window texture is 480S x 272S. Shots (`RS_SHOT_GUEST`) are saved at that size.
- **Settings** (`renderer`, `resolution`): applied at the next game start; `RS_RENDERER` / `RS_GL_SCALE` override.

## CPU reads of GPU-written VRAM
Not detectable: guest memory is a flat array and loads/stores are compiled inline, so the runtime sees no read of a framebuffer
region. Consequences: a game that copies the framebuffer with the CPU, or uploads it as a texture from a *non-exact* address, sees
stale VRAM. Texture addresses that equal a framebuffer address are sampled from the FBO. Tenchu's mission, menus and the "sense"
view do not use anything else (all texture addresses seen inside VRAM were in the texture pool). `RS_GL_TEE` still shows the software
result since VRAM is written by the software path there.

## Not done / known gaps
Stencil, colour test, logic ops, dithering, colour mask state (none of these are in `psp_draw_state`, and the software renderer
does not do them either), lines/points, SFIX+alpha-doubling combos with fixed-function blend, depth-buffer reads, texture/FBO
aliasing at non-matching offsets, CPU writes into a shown framebuffer other than the movie CSC, mipmaps.
Open visual difference: the "sense" view (ring overlay) is ~7/255 off the software result in G/B (cause not found).
