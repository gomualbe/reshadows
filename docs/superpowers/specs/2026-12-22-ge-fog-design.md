# GE fog — design

## Intent
The start of mission 1 showed flat grey shapes in the sky, and scenery ended in hard edges.

## Findings
- The grey is not a polygon: it is the cleared background. No draw covers it.
- The game clears to `0x2B2B29`, the same colour it gives the fog, and enables fog on 2730 of the frame's 2813 draws
  (end 260, slope 1/135, so it starts at 125).
- The game clips its own scenery at distance 260 (clipped fans end at exactly w = 260). On a PSP everything has faded
  into the background colour by then. We ignored the fog commands, so the cut was visible.

## Decided
- State: FGE `0x1F`, FFAR `0xCD` (end), FDIST `0xCE` (1 / (end - start)), FCOL `0xCF`, in `psp_draw_state`.
- `f = clamp((end - w) * slope, 0, 1)`; `rgb = f * rgb + (1 - f) * fog`. Alpha is unchanged. It applies after the texture
  function and before the alpha test and blending. Never in through mode or clear mode.
- `w` is the clip-space w that both renderers already interpolate, so there is no new vertex attribute. It equals the
  distance along the view axis under a perspective projection, as in the mission scene checked here.
  Fog under an orthographic projection would need a separate attribute.

## Verified
`test_fog` in `test_raster.c` (fails without the state commands). In game, both renderers match the frame of a longplay
at the same spot: haze, tree, far building and guard.
