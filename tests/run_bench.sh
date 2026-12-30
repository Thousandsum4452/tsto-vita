#!/bin/sh
# Builds and runs the unit tests on the PC bench (what it is and needs: bench/build.sh). To play the game itself on
# the bench: bench/run.sh.
#   TSTO_LIBS   a folder with the game's three libraries (from the user's APK): also loads and links them
#   TSTO_APK    the user's APK: also tests the setup with it (TSTO_META: tools/make_init_meta.py's text, to compare)
set -e
cd "$(dirname "$0")/.."
. bench/build.sh
OUT=${OUT:-/tmp/tsto-bench}
mkdir -p "$OUT"

# check NAME SOURCES...: builds tests/test_NAME.c with them and runs it with an empty data folder of its own.
# Shows the result, and on a failure what failed.
check() {
    name=$1; shift
    $CC $CFLAGS -o "$OUT/test_$name" "tests/test_$name.c" "$@" $CORE $ANDROID $LIBS
    rm -rf "$OUT/$name" && mkdir -p "$OUT/$name"
    TSTO_BENCH_DIR=$OUT/$name run "$OUT/test_$name" > "$OUT/$name.txt" 2>&1 || { grep -a "FAIL" "$OUT/$name.txt" || tail -5 "$OUT/$name.txt"; exit 1; }
    tail -1 "$OUT/$name.txt"
}

$CC $CFLAGS -w -r -o "$OUT/deflate.o" $DEFLATE
check bionic                                                                     # Android's C library
check content src/server/content.c                                               # finding content on the card
check packages $CONTENT "$OUT/deflate.o"                                                 # unpacking it, the next start, repairs
check server src/server/login.c src/server/town.c src/server/towns.c src/server/pb.c src/server/http.c $CONTENT "$OUT/deflate.o"   # login and town
check hand                                                                       # the second hand of the thread that draws
check safely                                                                     # donuts, settings: never half a file
check squeeze src/gfx/squeeze.c                                                   # pictures in half the memory
check in_order src/content/in_order.c                                                # what a loading reads, read ahead in the next one
check touch src/game/touch.c                                                    # from the touch screen to the game
check ui $(ls src/ui/*.c) src/game/buttons.c src/game/size.c src/game/language.c src/server/towns.c src/server/pb.c    # what the menus do and how they are drawn, the buttons
check sound src/audio/sound_memory.c                                              # the sound library's own memory
check java $(ls src/jni/*.c) src/server/content.c                                # the Java stand-ins
$CC $CFLAGS -o "$OUT/test_album" tests/test_album.c src/content/album.c src/content/pack.c "$OUT/deflate.o" $CORE $ANDROID $LIBS       # the pictures' file: five starts, one after the other
rm -rf "$OUT/album" && mkdir -p "$OUT/album"
for start in first kept cut damaged other; do
    TSTO_BENCH_DIR=$OUT/album run "$OUT/test_album" $start > "$OUT/album.txt" 2>&1 || { grep -a "FAIL" "$OUT/album.txt" || tail -5 "$OUT/album.txt"; exit 1; }
    tail -1 "$OUT/album.txt"
done
$CC $CFLAGS -o "$OUT/test_small" tests/test_small.c src/content/small.c src/content/pack.c "$OUT/deflate.o" $CORE $ANDROID $LIBS       # the small ones, shown until the real ones are there
rm -rf "$OUT/small" && mkdir -p "$OUT/small"
for start in first kept cut kept other; do
    TSTO_BENCH_DIR=$OUT/small run "$OUT/test_small" $start > "$OUT/small.txt" 2>&1 || { grep -a "FAIL" "$OUT/small.txt" || tail -5 "$OUT/small.txt"; exit 1; }
    tail -1 "$OUT/small.txt"
done
check home src/setup/livearea.c src/setup/zip.c src/ui/pictures.c                                  # the picture on the home screen

# The graphics: the real vitaGL on a stand-in for the Vita's chip. Needs a VitaSDK for its headers.
if [ -f "${VITASDK:-/usr/local/vitasdk}/arm-vita-eabi/include/psp2/gxm.h" ]; then
    mkdir -p "$OUT/gpu" "$OUT/graphics"
    real_gl "$OUT/gpu"
    $CC $REAL_GL_FLAGS -Wall -Wextra -c -o "$OUT/gpu/test_graphics.o" tests/test_graphics.c
    $CC $CFLAGS -r -o "$OUT/gpu/test_app.o" $CORE src/gfx/gl_syms.c src/gfx/squeeze.c src/android/spare.c src/android/heap.c
    $LINK_CXX -o "$OUT/test_graphics" "$OUT/gpu/test_graphics.o" "$OUT/gpu/test_app.o" $REAL_GL_LIBS $LIBS
    rm -rf "$OUT/graphics" && mkdir -p "$OUT/graphics"
    for start in first kept damaged; do                                          # the compiled shaders are kept between two starts
        TSTO_BENCH_DIR=$OUT/graphics run "$OUT/test_graphics" $start > "$OUT/graphics.txt" 2>&1 || { grep -a "FAIL\|PROBLEM\|^at " "$OUT/graphics.txt" || tail -5 "$OUT/graphics.txt"; exit 1; }
        tail -1 "$OUT/graphics.txt"
    done
else
    echo "graphics: skipped (no VitaSDK in \$VITASDK)"
fi

# Load and link the game's libraries
TSTO_LIBS=${TSTO_LIBS:-/tmp/tsto-bench/game/lib}
if [ -d "$TSTO_LIBS" ]; then
    $CC $CFLAGS -o "$OUT/load_probe" tests/load_probe.c src/game/events.c $CORE $ANDROID $LIBS
    TSTO_BENCH_DIR=$OUT/bionic run "$OUT/load_probe" "$TSTO_LIBS" > "$OUT/probe.txt" 2>&1 || { tail -20 "$OUT/probe.txt"; exit 1; }
    grep -E "linked|probe ok|JNI_OnLoad|^dates" "$OUT/probe.txt" | sed 's/^.*\[loader\] //'
fi

# The setup, with the user's APK
TSTO_APK=${TSTO_APK:-/tmp/tsto-bench/game/game.apk}
if [ -f "$TSTO_APK" ]; then
    $CC $CFLAGS -o "$OUT/test_setup" tests/test_setup.c src/setup/zip.c src/setup/manifest.c $CORE $LIBS
    run "$OUT/test_setup" "$TSTO_APK" "${TSTO_META:-/tmp/init-meta.txt}"
fi
