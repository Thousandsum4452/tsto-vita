# The bench's compiler, source lists and runner; bench/run.sh and tests/run_bench.sh read this file with ".".
# The bench builds the app's own code as 32-bit ARM Linux programs (hard float, like the Vita) and runs them under
# qemu-arm. Needs the packages gcc-arm-linux-gnueabihf and qemu-user, and zlib built for that system in $BENCH_ZLIB
# (made here when it isn't there; that needs GitHub).
CC=arm-linux-gnueabihf-gcc
BENCH_ZLIB=${BENCH_ZLIB:-/tmp/tsto-bench/zlib}
command -v $CC > /dev/null && command -v qemu-arm > /dev/null || { echo "first: apt-get install gcc-arm-linux-gnueabihf qemu-user"; exit 1; }
[ -f "$BENCH_ZLIB/lib/libz.a" ] || sh tools/sdk/bench_zlib.sh "$BENCH_ZLIB"

CFLAGS="-${OPTIMIZE:-O1} -mfpu=neon -g -Wall -Wextra -Wno-format-truncation -D_FILE_OFFSET_BITS=64 -D_GNU_SOURCE -I$BENCH_ZLIB/include"
LIBS="$BENCH_ZLIB/lib/libz.a -lpthread -lm"
CORE="src/core/log.c src/core/work.c src/core/hand.c src/core/pause.c src/core/settings.c src/core/safely.c src/core/tidy.c src/core/crash.c src/core/fmt.c src/loader/so_loader.c src/loader/symbols.c src/loader/trampoline.S src/platform/bench/plat_bench.c"
ANDROID="$(ls src/android/*.c) src/android/setjmp.S"
CONTENT="$(ls src/content/*.c) src/server/content.c src/setup/zip.c"
DEFLATE="libs/libdeflate/lib/deflate_decompress.c libs/libdeflate/lib/utils.c"
GAME="$DEFLATE $(ls src/setup/*.c) $(ls src/content/*.c) $(ls src/server/*.c) $(ls src/game/*.c) $(ls src/game/*.S) $(ls src/ui/*.c) $(ls src/jni/*.c)
      src/gfx/gl_syms.c src/gfx/squeeze.c src/audio/al_syms.c src/audio/sound_memory.c src/platform/bench/fake_al.c"
FAKE_GL=src/platform/bench/fake_gl.c

# The other graphics: the real vitaGL (libs/vitaGL) on a stand-in for the Vita's chip (bench/gpu), as a library in
# $1. Needs g++-arm-linux-gnueabihf and a VitaSDK (only its headers: the structures are the same on both systems).
real_gl() {
    local out=$1 inc=$1/vita-include cxx=arm-linux-gnueabihf-g++ f o newest
    command -v $cxx > /dev/null || cxx=arm-linux-gnueabihf-g++-13
    command -v $cxx > /dev/null || { echo "first: apt-get install g++-arm-linux-gnueabihf"; return 1; }
    local sdk=${VITASDK:-/usr/local/vitasdk}/arm-vita-eabi/include
    [ -f "$sdk/psp2/gxm.h" ] || { echo "no VitaSDK headers in $sdk: set VITASDK"; return 1; }
    mkdir -p "$inc"
    for f in psp2 psp2common vitasdk vitasdk.h vitashark.h shacccg_ext.h math_neon.h; do ln -sfn "$sdk/$f" "$inc/$f"; done
    REAL_GL_FLAGS="-I$BENCH_ZLIB/include -g -O2 -fno-strict-aliasing -mcpu=cortex-a9 -mfpu=neon -mfloat-abi=hard -mfp16-format=ieee -fshort-enums -D_GNU_SOURCE -Ilibs/vitaGL/source -I$inc"
    local vgl="$REAL_GL_FLAGS -w -ffast-math -DVGL_GIT_HASH=\"tsto\" -DSKIP_SPLASHSCREEN -DLOG_ERRORS -DVGL_LOG_FUNCTION=vitagl_log"
    newest=$(ls -t $(find libs/vitaGL/source -type f) | head -1)
    if [ ! -f "$out/libvitaGL.a" ] || [ "$newest" -nt "$out/libvitaGL.a" ]; then
        echo "building vitaGL for the bench..."
        rm -f "$out"/vgl_*.o "$out/libvitaGL.a"
        for f in libs/vitaGL/source/*.c libs/vitaGL/source/utils/*.c; do $CC $vgl -Wno-incompatible-pointer-types -c "$f" -o "$out/vgl_$(basename "$f").o" || return 1; done
        for f in libs/vitaGL/source/utils/*.cpp libs/vitaGL/source/utils/preprocessor/*.cpp; do $cxx $vgl -std=gnu++11 -c "$f" -o "$out/vgl_$(basename "$f").o" || return 1; done
        ar rcs "$out/libvitaGL.a" "$out"/vgl_*.o
    fi
    REAL_GL_OBJECTS=""
    local menu=""
    [ -n "$MENU" ] && menu="src/platform/vita/menu.c src/platform/vita/watch.c src/platform/vita/screen.c"
    for f in bench/gpu/*.c src/gfx/shaders.c src/gfx/gl_vita.c src/gfx/batch.c src/gfx/show.c $menu; do
        [ -z "$MENU" ] && [ "$f" = bench/gpu/console.c ] && continue
        o="$out/gpu_$(basename "$f").o"
        $CC $REAL_GL_FLAGS -Wall -Wextra -Wno-format-truncation -DQUICK_MS=6000 -DUI_FOLDER=\"$PWD/ui/\" -c "$f" -o "$o" || return 1
        REAL_GL_OBJECTS="$REAL_GL_OBJECTS $o"
    done
    REAL_GL_LIBS="$REAL_GL_OBJECTS $out/libvitaGL.a -Wl,--no-enum-size-warning"
    LINK_CXX=$cxx
}

# -cpu cortex-a9: the Vita's CPU, so an instruction it lacks fails here too
run() { qemu-arm -cpu cortex-a9 -L /usr/arm-linux-gnueabihf "$@"; }
