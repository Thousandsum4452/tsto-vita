#!/bin/bash
# Plays the game on the PC bench: the real game code with our loader, server and stand-ins, without picture or sound.
#   bench/run.sh DATA [FRAMES]
# DATA is a folder like the Vita's ux0:data/tsto-vita; tools/bench_card.py makes one from the user's files. The log
# is DATA/log.txt as on the Vita (with the game's own lines), what the graphics saw is in DATA/run.out.
#   GPU=1                  with the real vitaGL on a stand-in for the Vita's graphics chip (bench/gpu) instead of graphics
#                          that accept everything; "[gpu] PROBLEM" in run.out is what the console would choke on
#   BEHIND=1               with GPU=1: is what a drawing reads still there, and the same, two frames later? The console's chip is that far behind
#   PICTURES=5             with GPU=1: a picture every 5 seconds, DATA/picture-001.ppm, ...
#   PLAY=60                taps until the town is open, then anywhere for 60 seconds; then the run ends
#   TAPS="20000:480:272"   taps in places of your own, as frame:x:y,... on the 960x544 screen
#   TOWN="Town 2:20"       chooses that town 20 seconds after the start, as the user does on the Vita while the game loads
#   TIMES=50               so many runs one after the other, and how many ended well (for faults that come and go)
#   GUARD=1                with the checking allocator (bench/guard.c): who writes outside a block or into a freed one?
#   SIZE=720x408           the screen the game thinks of (960x544): the smaller, the bigger its buttons
#   PICTURE=960x544        the size of its picture (as SIZE)
#   SLOW_MS=8              with a memory card as slow as the Vita's (bench/slow_card.c)
#   SOUND=libopenal.a      with the real OpenAL Soft, built for the bench's system (tools/sdk/bench_openal.sh), in place of silence;
#                          what a Vita would play is in DATA/sound.wav
#   CONTROL=/tmp/tsto.control      with PLAY=1: once the town is open it is played with bench/control.sh
#   MENU=1 PRESS="5:down 6:yes"     with GPU=1: the Vita's own menus, and the buttons pressed on them (bench/gpu/console.c)
#   QEMU="... -plugin ..."  another qemu-arm: what would this cost on a Vita? (bench/cost)
#   WHERE=1                which functions take the time: DATA/where.bin, for bench/where.py (works while the game still runs)
#   CHECK_XML=FOLDER       only reads all .xml files of that folder, with the game's reader and with ours, and compares (bench/check_xml.c)
#   CHECK_ORDER=1          every building is put into the drawing order twice, by the game's code and by ours, and the lists are compared;
#                          is every building asleep, awake and drawn as the game wants it? (bench/check_order.c)
#   CHECK_ROADS=1          only the part of that for the road maps (src/game/roads.c)
#   NO_DAILY=1             the window of the daily tasks doesn't open by itself (its package is needed for it, or the game crashes)
#   LATER=86400            the console's clock goes ahead by so many seconds: the app was closed for a day
#   HEAP_LIMIT=200         as if the heap had only so many MB for the game (src/android/heap.c)
#   LIMIT=300              seconds a run may take before it counts as hung
#   NOBUILD=1              the program is built already
set -e
[ -n "$1" ] || { sed -n 2,30p "$0"; exit 1; }
DATA=$(cd "$1" && pwd); FRAMES=${2:-$([ -n "$PLAY" ] && echo 100000000 || echo 3000)}
cd "$(dirname "$0")/.."
. bench/build.sh
OUT=${OUT:-/tmp/tsto-bench}; mkdir -p "$OUT"
PROGRAM=$OUT/run_game${SOUND:+_sound}${GUARD:+_guard}${SLOW_MS:+_slow}${WHERE:+_where}${GPU:+_gpu}${MENU:+_menu}
if [ -n "$SOUND" ]; then
    GAME=$(echo $GAME | sed "s#src/platform/bench/fake_al.c#bench/sound.c#"); LIBS="$OUT/libopenal.a -ldl -latomic $LIBS"
    ${CROSS:-arm-linux-gnueabihf-}objcopy $(printf -- '--redefine-sym %s=sound_%s ' malloc malloc calloc calloc realloc realloc free free strdup strdup aligned_alloc aligned_alloc) "$SOUND" "$OUT/libopenal.a"    # as in the Makefile
    printf "[general]\ndrivers = wave\n[wave]\nfile = $DATA/sound.wav\n" > "$OUT/alsoft.conf"; export ALSOFT_CONF=$OUT/alsoft.conf
fi
wrap() { printf -- '-Wl'; printf -- ',--wrap=%s' "$@"; }     # calls of these go to __wrap_... in the file added
EXTRA=bench/objects.c                        # counts kernel objects: the Vita has a limit
WRAPS="$(wrap pthread_mutex_init pthread_mutex_destroy pthread_cond_init pthread_cond_destroy pthread_rwlock_init \
    pthread_rwlock_destroy pthread_create)"
[ -n "$GUARD" ] && EXTRA="$EXTRA bench/guard.c" && CFLAGS="$CFLAGS -DNO_SMALL_HEAP" && WRAPS="$WRAPS $(wrap malloc calloc realloc memalign free strdup)"
[ -n "$HEAP_LIMIT" ] && CFLAGS="$CFLAGS -DHEAP_LIMIT=$HEAP_LIMIT"
[ -n "$SLOW_MS" ] && EXTRA="$EXTRA bench/slow_card.c" &&
    WRAPS="$WRAPS $(wrap fopen64 open64 __stat64_time64 opendir readdir64 mkdir rmdir remove unlink rename)"
[ -n "$WHERE" ] && EXTRA="$EXTRA bench/where.c" && CFLAGS="$CFLAGS -DWHERE" && export BENCH_WHERE="$DATA/where.bin"
if [ -z "$NOBUILD" ] && [ -n "$GPU" ]; then
    mkdir -p "$OUT/gpu"
    real_gl "$OUT/gpu"
    $CC $CFLAGS -DREAL_GL ${MENU:+-DBENCH_MENU} -r -o "$OUT/gpu/app.o" bench/run_game.c bench/control.c bench/quests.c bench/check_xml.c bench/check_order.c $CORE $ANDROID $GAME $EXTRA
    $LINK_CXX -o "$PROGRAM" "$OUT/gpu/app.o" $REAL_GL_LIBS $WRAPS $LIBS
elif [ -z "$NOBUILD" ]; then
    $CC $CFLAGS -o "$PROGRAM" bench/run_game.c bench/control.c bench/quests.c bench/check_xml.c bench/check_order.c $CORE $ANDROID $GAME $FAKE_GL $EXTRA $WRAPS $LIBS
fi
[ -n "$BEHIND" ] && export BENCH_BEHIND=1
[ -n "$PICTURES" ] && export BENCH_PICTURES="$PICTURES"
[ -n "$PLAY" ] && export BENCH_PLAY="$PLAY"
[ -n "$TAPS" ] && export BENCH_TAPS="$TAPS"
[ -n "$PRESS" ] && export BENCH_PRESS="$PRESS"
[ -n "$CONTROL" ] && export BENCH_CONTROL="$CONTROL"
[ -n "$TOWN" ] && export BENCH_TOWN="$TOWN"
[ -n "$SIZE" ] && export BENCH_SIZE="$SIZE"
[ -n "$PICTURE" ] && export BENCH_PICTURE="$PICTURE"
[ -n "$SLOW_MS" ] && export SLOW_MS
[ -n "$NO_DAILY" ] && export BENCH_NO_DAILY=1
[ -n "$CHECK_XML" ] && export BENCH_CHECK_XML="$CHECK_XML"
[ -n "$CHECK_ORDER" ] && export BENCH_CHECK_ORDER=1
[ -n "$CHECK_ROADS" ] && export BENCH_CHECK_ROADS=1
[ -n "$LATER" ] && export BENCH_LATER="$LATER"
well=0; crashed=0; hung=0
for i in $(seq 1 "${TIMES:-1}"); do
    rm -f "$DATA/log.txt"
    TSTO_GAME_LOG=1 TSTO_BENCH_DIR=$DATA timeout "${LIMIT:-300}" \
        ${QEMU:-qemu-arm} -cpu cortex-a9 -L /usr/arm-linux-gnueabihf "$PROGRAM" setup "$FRAMES" > "$DATA/run.out" 2>&1 || true
    if grep -q "\[crash\]" "$DATA/log.txt"; then crashed=$((crashed + 1)); cp "$DATA/log.txt" "$DATA/crashed-$i.txt"
    elif grep -aq "bench run done" "$DATA/run.out"; then well=$((well + 1))
    else hung=$((hung + 1)); cp "$DATA/log.txt" "$DATA/hung-$i.txt"; fi
    grep -a -A2 "^GUARD" "$DATA/run.out" || true
done
echo "$well ended well, $crashed crashed, $hung hung (or were stopped after ${LIMIT:-300} s)"
grep -h "TapToContinue> from\|<GameState_InGame> from\|\[town\]\|\[crash\] memory" "$DATA/log.txt" | cut -c1-150 | sort -u -k3,6 | sort -n | head -12
