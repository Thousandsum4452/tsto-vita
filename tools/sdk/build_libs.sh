#!/bin/bash
# The libraries tsto-vita links, at the vitasdk/packages pins, built with our SDK.
set -e
W=${WORK:-$HOME/vita-build}                      # where everything is fetched and built
HERE=$(cd "$(dirname "$0")" && pwd)
export VITASDK=$W/vitasdk
export PATH=$VITASDK/bin:$PATH
L=$W/libsrc
B=$W/libbuild
P=$W/packages
T=arm-vita-eabi
PFX=$VITASDK/$T
J=2
mkdir -p $B
step() { echo; echo "=== $1 $(date +%T)"; }
fresh() { rm -rf $B/$1 && cp -r $L/$2 $B/$1 && cd $B/$1; }
run() { local log=$B/$1.log; shift; "$@" > $log 2>&1 || { tail -30 $log; exit 1; }; }
TC="-DCMAKE_TOOLCHAIN_FILE=$VITASDK/share/vita.toolchain.cmake"

step zlib
fresh zlib zlib
patch -p1 < $P/zlib/zlib-no-pic.diff || true
run zlib-conf env CHOST=$T CFLAGS="-O2 -std=gnu11 -Wno-error=implicit-function-declaration -Wno-error=int-conversion" ./configure --static --prefix=$PFX
run zlib-make make -j$J libz.a
run zlib-inst make install

step taihen-stubs
mkdir -p $B/taihen && cd $B/taihen && rm -rf out
python3 $HERE/taihen_stubs.py $L/taiHEN/exports.yml taihen.yml
vita-libs-gen taihen.yml out >/dev/null
cd out && run taihen-make make -j$J
cp *.a $PFX/lib/ && cp $L/taiHEN/taihen.h $PFX/include/

step math-neon
fresh math-neon math-neon
run mathneon-make make -j$J
cp libmathneon.a $PFX/lib/ && cp source/math_neon.h $PFX/include/

step SceShaccCgExt
fresh SceShaccCgExt SceShaccCgExt
mkdir build && cd build
run shacc-conf cmake .. $TC -DCMAKE_POLICY_VERSION_MINIMUM=3.5 \
   -DCMAKE_C_FLAGS="-std=gnu11 -Wno-error=implicit-function-declaration -Wno-error=int-conversion -Wno-error=incompatible-pointer-types" \
   -DCMAKE_CXX_FLAGS="-std=gnu++11 -Wno-error=implicit-function-declaration -Wno-error=int-conversion -Wno-error=incompatible-pointer-types"
run shacc-make make -j$J
run shacc-inst make install

step vitaShaRK
fresh vitaShaRK vitaShaRK
run shark-make make -j$J
cp libvitashark.a $PFX/lib/ && cp source/vitashark.h $PFX/include/

step vitaGL
fresh vitaGL vitaGL
run vitagl-make make NO_DEBUG=1 -j$J
cp libvitaGL.a $PFX/lib/ && cp source/vitaGL.h $PFX/include/

step kubridge
fresh kubridge kubridge
if grep -Eq 'ksceKernelSysrootGetCurrentAddressSpaceCB[[:space:]]*[(]' "$PFX/include/psp2kern/kernel/sysroot.h"; then patch -p1 < $P/kubridge/vita-headers-889.diff; fi
if grep -Eq '(^|[^[:alnum:]_])vbase[[:space:]]*;' "$PFX/include/psp2kern/kernel/sysmem.h"; then patch -p1 < $P/kubridge/vita-headers-890.diff; fi
mkdir build && cd build
run kub-conf cmake .. $TC -DCMAKE_INSTALL_PREFIX=$PFX
run kub-make make -j$J
run kub-inst make install

step openal-soft
fresh openal-soft openal-soft
patch --strip=1 --input=$L/isage-openal/openal-soft-1.19.1-vita-1.patch > $B/openal-patch.log
cd build
run oal-conf cmake .. $TC -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=$PFX \
    -DCMAKE_C_FLAGS="-std=gnu11 -Wno-error=implicit-function-declaration -Wno-error=int-conversion" \
    -DCMAKE_CXX_FLAGS="-std=gnu++11 -Wno-error=implicit-function-declaration -Wno-error=int-conversion"
run oal-make make -j$J
run oal-inst make install

step "LIBS DONE"
