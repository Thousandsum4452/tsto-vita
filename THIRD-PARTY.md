# Work by others in TSTO Vita

The MIT licence in [LICENSE](LICENSE) is for our own code and pictures. These parts keep their own licence.

**The finished app (`.vpk`) as a whole is under the GNU GPL 3**, because one of the libraries in it, SceShaccCgExt, is. In short: whoever passes the app on also has to offer the full source code. It is in this repository, and the exact versions of the libraries are in `tools/sdk/fetch_libs.sh`.

| Part | Who | Licence | Where |
| --- | --- | --- | --- |
| [vitaGL](https://github.com/Rinnegatamante/vitaGL), with our changes | Rinnegatamante | LGPL 3 | `libs/vitaGL`; the changes are in `TSTO-CHANGES.md` there |
| [libdeflate](https://github.com/ebiggers/libdeflate) 1.23, the part that unpacks | Eric Biggers, Google | MIT | `libs/libdeflate` |
| [stb_image](https://github.com/nothings/stb), reads your loading pictures | Sean Barrett and others | public domain or MIT | `libs/stb` |
| [Fredoka](https://github.com/hafontia/Fredoka-One) font | The Fredoka Project Authors | SIL OFL 1.1 | `ui`, `docs/fonts` |
| [Atkinson Hyperlegible Next](https://github.com/googlefonts/atkinson-hyperlegible-next) font, website only | The Atkinson Hyperlegible Next Project Authors | SIL OFL 1.1 | `docs/fonts` |
| [SceShaccCgExt](https://github.com/bythos14/SceShaccCgExt) | bythos14 | GPL 3 | in the app |
| [vitaShaRK](https://github.com/Rinnegatamante/vitaShaRK) | Rinnegatamante | LGPL 3 | in the app |
| [openal-soft](https://github.com/kcat/openal-soft) 1.19.1 with [isage's Vita changes](https://github.com/isage/openal-soft); the `Makefile` gives it memory of its own (`src/audio/sound_memory.c`) | kcat, isage and others | LGPL 2 | in the app |
| [math-neon](https://github.com/Rinnegatamante/math-neon) | Lachlan Tychsen-Smith | MIT | in the app |
| [zlib](https://zlib.net/) | Jean-loup Gailly, Mark Adler | zlib | in the app |
| [VitaSDK](https://vitasdk.org/): newlib, pthread-embedded, headers and tools | the VitaSDK team and others | their own free licences | in the app, and to build it |
| [kubridge](https://github.com/bythos14/kubridge), [taiHEN](https://github.com/yifanlu/taiHEN) | bythos14, yifanlu and others | their own | on your Vita, not in the app |

## Untapped

TSTO Vita was written with the code and notes of [Untapped](https://github.com/akajimmy/tsto-untapped) by akajimmy, which continues sp00nznet's tstorecomp, as its map. Untapped's licence:

```
MIT License

Copyright (c) 2026 sp00nznet
Copyright (c) 2026 akajimmy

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

Untapped's offline server (tsto-springfield, based on tsto_server) has no licence. Nothing of it was used here: the server in `src/server` is our own.
