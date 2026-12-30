# Third-party components

## psprecomp (MIT)
Vendored in `third_party/psprecomp`, from sp00nznet/psprecomp. See `third_party/psprecomp/VENDORED.md`.

```
MIT License

Copyright (c) 2026 sp00nznet

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

## SDL 3 (zlib)
Linked into the program. https://libsdl.org

```
Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>
  
This software is provided 'as-is', without any express or implied
warranty.  In no event will the authors be held liable for any damages
arising from the use of this software.

Permission is granted to anyone to use this software for any purpose,
including commercial applications, and to alter it and redistribute it
freely, subject to the following restrictions:
  
1. The origin of this software must not be misrepresented; you must not
   claim that you wrote the original software. If you use this software
   in a product, an acknowledgment in the product documentation would be
   appreciated but is not required. 
2. Altered source versions must be plainly marked as such, and must not be
   misrepresented as being the original software.
3. This notice may not be removed or altered from any source distribution.
```

## stb_truetype (MIT, or public domain)
By Sean Barrett. Vendored in `third_party/stb`. https://github.com/nothings/stb

```
Copyright (c) 2017 Sean Barrett
Permission is hereby granted, free of charge, to any person obtaining a copy of
this software and associated documentation files (the "Software"), to deal in
the Software without restriction, including without limitation the rights to
use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies
of the Software, and to permit persons to whom the Software is furnished to do
so, subject to the following conditions:
The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.
THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

## Inter (SIL Open Font License 1.1)
The launcher's typeface, in `assets/fonts`. The license text ships beside the fonts as `OFL-Inter.txt`.
https://rsms.me/inter/

## FFmpeg (LGPL 2.1 or later)
ReShadows decodes the game's ATRAC3plus music with FFmpeg when its shared
libraries are present next to the executable (`avutil`, `swresample`,
`avcodec`, `avformat`, major versions 60/6/62/62). FFmpeg is never linked
into ReShadows and is not part of this repository. Release packages include its
unmodified shared libraries and its license as `FFMPEG-LICENSE.txt`: it is loaded at
run time with `SDL_LoadObject`, so the libraries can be replaced by any
compatible build. Without them the game runs with silent music.

The reference builds are BtbN's `ffmpeg-n8.1-latest-win64-lgpl-shared-8.1` and
`ffmpeg-n8.1-latest-linux64-lgpl-shared-8.1`
(https://github.com/BtbN/FFmpeg-Builds), built with LGPL-only options. These builds are under
version 3 of the LGPL. The Mac package has FFmpeg 8.1 built from the unmodified source of its release 8.1 (tag n8.1; also at
https://ffmpeg.org/releases/ffmpeg-8.1.tar.xz) with `scripts/build-ffmpeg-macos.sh`, under version 2.1 or later of the LGPL.
FFmpeg source: https://ffmpeg.org/download.html. License: https://ffmpeg.org/legal.html.
Builds distributed with ReShadows must ship this notice and FFmpeg's LICENSE.

## LLVM: clang and lld (Apache-2.0 with LLVM exception)
Release packages carry the part of llvm-mingw 20261202 (https://github.com/mstorsjo/llvm-mingw), LLVM 23.1.7, that
compiles C, unmodified, in `gamecode/cc`. The launcher runs it once to build the game's code on the player's PC. Its
license is in `gamecode/cc/LICENSE.TXT`. The Mac package has only the arm64 half of its universal files, signed again. It is not part of this repository.
Source: https://github.com/llvm/llvm-project.

## Icon
The icon (`assets/icon.png`, `packaging/windows/reshadows.ico`) shows a character of Tenchu, which belongs to its owners.
It is not covered by this project's MIT license.
