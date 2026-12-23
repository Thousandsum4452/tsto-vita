# Building and testing

## The app

`make VITASDK=/path/to/vitasdk` makes `tsto-vita.vpk`. You need [VitaSDK](https://vitasdk.org/) with vitaShaRK, SceShaccCgExt, math-neon, kubridge, taiHEN, openal-soft and zlib (`vdpm` has them). vitaGL is not taken from there: it is built from `libs/vitaGL`, with our changes and the flags in the `Makefile`.

- The `Makefile` doesn't see changes in `.h` files. Delete `build/` first when one has changed, and for every build you give to others.
- `python3 tools/sdk/check_start.py build/tsto-vita.velf` checks that the stack setting is in the build (4096 KB).
- The version is in the `Makefile` (`APP_VER`) and in `src/platform/vita/main_vita.c` (`APP_VERSION`).
- Can't download the ready-made VitaSDK? `tools/sdk` builds it from source, which takes a few hours.

## The tests

The PC bench runs the app's code as 32-bit ARM Linux programs under qemu.

```
apt-get install gcc-arm-linux-gnueabihf g++-arm-linux-gnueabihf qemu-user
sh tests/run_bench.sh
```

These tests need none of the game's files. With `VITASDK` set they also test the graphics, with the real vitaGL on a stand-in for the Vita's chip.

## The real game on the bench

With files from your own copy of the game (they never go into this repository):

| Command | What it does |
| --- | --- |
| `python3 tools/bench_card.py FILES DATA` | makes a data folder like the Vita's from your files, and names what is missing |
| `PLAY=60 bench/run.sh DATA` | title, tap, a new town, taps for a minute. Once more: that town is loaded |
| `GPU=1 PICTURES=10 PLAY=30 bench/run.sh DATA` | with the real vitaGL and a picture every 10 seconds. "PROBLEM" in `DATA/run.out` is something the Vita would choke on |
| `GPU=1 MENU=1 PICTURES=3 PRESS="2:down 4:yes" bench/run.sh DATA` | the app's own menus, with these buttons pressed |
| `GPU=1 SIZE=720x408 PLAY=1 CONTROL=/tmp/tsto.control bench/run.sh DATA 5000000 &` | play by remote control: `sh bench/control.sh /tmp/tsto.control "tap 360 90" "shot /tmp/a.ppm"`. All commands are at the top of `bench/control.c` |
| `HEAP_LIMIT=190 ...` | as little memory as a late-game town has on a Vita |
| `SLOW_MS=8 ...` | a memory card as slow as a Vita's |
| `GUARD=1 ...` | who writes into memory that isn't theirs |
| `WHERE=1 ...`, then `python3 bench/where.py DATA` | which functions take the time |
| `CHECK_ORDER=1 ...` | compares our faster functions with the game's own while it runs |

The bench can't show the speed or the sound of a Vita.
