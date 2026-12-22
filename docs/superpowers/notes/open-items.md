# Open items

Things seen but not fixed. Remove an entry in the commit that fixes it.

| Area | Item | Evidence |
|---|---|---|
| GE | A triangle with any vertex behind the eye is dropped instead of clipped | 78 of 2782 3D draws in one frame are partly behind the eye |
| GE | Curved patches (BEZIER, SPLINE), points and lines are not drawn | `ge.c`, `render.c` |
| Renderer | Foreground plants have a dark fringe. It is the game's own: alpha test "greater than 32 of 255" on filtered textures, blending off. Fading the edge would be an improvement over the PSP, not a fix | `GE prim` trace, 2026-12-22 |
| Renderer | The software renderer shows thin dark seams on the ground; the GPU one does not | seen 2026-12-22, cause unknown |
| Prompts | The D-pad and stick icons are not replaced, so keyboard players see the PSP's | `PROMPT_TEX` in `game.c` |
| Prompts | The guide's sentences say "L" and "R" even where the pad says LB or L1, and keep the PSP symbol for a control whose name is longer than one character | `text_read` in `game.c` |
| Setup | Only `.iso` is read. RecompLauncher's standards ask PSP recomps for CHD and CSO too | its `DEVELOPERS.md` |
| Package | The Linux build needs glibc 2.38; building in `ubuntu:22.04` would lower it. No Mac package exists | `scripts/package-linux.sh` |
| VFPU | `cos` of an exact quarter turn gives about -4e-8, not 0 | `src/vfpu.c` |
| VFPU | About 1340 words are emitted as unimplemented. They look like data, and none was seen to run | generated C |
| Movies | `mpeg.c` keeps global state that ring-buffer callbacks and create/delete could race on | code review |
| Threads | `sceKernelDeleteThread` ignores threads waiting for the end of the deleted one | code review |
| Tests | `scheduler` failed once with `ctest -j8`, then passed 5 of 5 alone and once with `-j4`. Suspected to be sensitive to load | 2026-12-22 |
