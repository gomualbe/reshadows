# Third-party components

## psprecomp (MIT)
Vendored in `third_party/psprecomp`, from sp00nznet/psprecomp. See `third_party/psprecomp/VENDORED.md`.

## FFmpeg (LGPL 2.1 or later) -- optional, not included
ReShadows decodes the game's ATRAC3plus music with FFmpeg when its shared
libraries are present next to the executable (`avutil`, `swresample`,
`avcodec`, `avformat`, major versions 60/6/62/62). FFmpeg is never linked
into ReShadows and its source is not part of this repository: it is loaded at
run time with `SDL_LoadObject`, so the libraries can be replaced by any
compatible build. Without them the game runs with silent music.

The reference builds are BtbN's `ffmpeg-n8.1-latest-win64-lgpl-shared-8.1` and
`ffmpeg-n8.1-latest-linux64-lgpl-shared-8.1`
(https://github.com/BtbN/FFmpeg-Builds), built with LGPL-only options.
FFmpeg source: https://ffmpeg.org/download.html. License: https://ffmpeg.org/legal.html.
Builds distributed with ReShadows must ship this notice and FFmpeg's LICENSE.
