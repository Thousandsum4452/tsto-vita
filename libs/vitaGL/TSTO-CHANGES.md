# vitaGL in TSTO Vita

This folder is vitaGL by Rinnegatamante (https://github.com/Rinnegatamante/vitaGL), commit `a226645`, with a few changes
of ours. It keeps its own licence, the LGPL 3 (`COPYING.LESSER`, `COPYING`). Only its `source/` folder is here; samples and
its own makefile are left out, our Makefile builds it (see `VGL_FLAGS` there).

Why it is in the source and not taken ready-made from the VitaSDK: up to 0.2.4 a vitaGL built with `NO_DEBUG=1` was
used. That leaves out its checks, so a shader that came back empty from the Vita's compiler was used all the same, and the
game crashed inside `glLinkProgram`. Built from here its checks are on, and what it has to say goes to our `log.txt`.

## How it is built
`-DLOG_ERRORS` (its messages on), `-DVGL_LOG_FUNCTION=vitagl_log` (where they go: `src/gfx/gl_vita.c`), `-DSKIP_SPLASHSCREEN`
(no vitaGL logo at the start), and no `SKIP_ERROR_HANDLING`. Everything else is vitaGL's default, GLSL support included.
The bench builds the same files for the PC (`bench/build.sh`, `real_gl`).

## What was changed (search for `TSTO:`)
| File | Change |
| --- | --- |
| `source/utils/debug_utils.h` | `VGL_LOG_FUNCTION` names the function that gets the messages |
| `source/buffers.c`, `glNamedBufferData` (and with it `glBufferData`) | **a buffer that is made again as large as it was keeps its content when no data comes with it** (0.4.1): it stays where it is, or is copied when the chip still reads it. With data it is written in place. Before, the block went back to the pool and came again with the pool's own notes in its first 24 bytes |
| `source/custom_shaders.c`, `glUseProgram` | a program that was never linked counts as none: what it would draw stays away |
| `source/custom_shaders.c`, `glLinkProgram` | returns when a shader is missing or its text has no `main` (the translator can't handle that) |
| `source/custom_shaders.c`, `glBindAttribLocation` | returns when the program has no usable vertex shader |
| `source/custom_shaders.c`, `shark_log_cb` | a long compiler message can't run over its buffer |
| `source/gxm.c`, `vglSetDisplayHold` | while it is on, the game's frames are drawn but not shown: the menu has the screen (`src/platform/vita/menu.c`) |
| `source/custom_shaders.c`, `packed_vbo_start`, `attribs_near` (0.2.9) | the place in a vertex buffer goes into the stream's address. In the attribute's offset it has 16 bits: everything more than 64 KB into a buffer was drawn wrong, and each place made another program |
| `source/textures.c`, `_glTexSubImage2D` (0.2.9) | writes into the texture itself, where it copied all of it first when it was in use |
| `source/utils/mem_utils.c`, `alloc_vram_pool` (0.2.9) | a smaller block of video memory when the wanted one isn't free in one piece |
| `source/utils/mem_utils.c`, `vgl_mem_get_free_space` (0.2.9) | 0 for a pool that couldn't be made |
| `source/custom_shaders.c`, `unserialize_shader` (0.3.0) | a kept shader that the Vita doesn't take counts as not compiled |
| `source/draw.c`, `lacks_memory` (0.3.4) | a drawing whose buffer got no memory is left out: the graphics chip would read from address 0, and that takes the whole console down |
| `source/utils/gpu_utils.c` (0.3.4) | memory for a buffer: `vgl_out_of_memory()` is asked before it gives up, as for pictures |
| `source/draw.c`, `glDrawElements` (0.2.9) | drawing nothing (count 0) is no error |
| `source/buffers.c`, `vglBufferPointer`, `vglBufferUser`, and `user` in `vbo` (`source/shared.h`) (0.3.8) | where a buffer lies, and one word that belongs to who made it: `src/gfx/batch.c` reads the corners of the game's drawings and keeps a copy of small buffers there |
| `source/textures.c`, `vglTextureRows`, `vglTextureBlocks` (0.5.3) | where a texture lies and how: for writing pictures into it from another thread, as rows or as DXT5 blocks |
| `source/utils/mem_utils.c`, `MSPACE_LOCKED` (0.3.9) | a lock around the heaps in the graphics' memory: the game's threads and ours take some for other things as well |

To take a newer vitaGL: replace `source/`, make these changes again, then `GPU=1 bench/run.sh` and
`tests/run_bench.sh` (the graphics test covers each of them).
