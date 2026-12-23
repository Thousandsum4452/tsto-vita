#!/bin/bash
# Builds a VitaSDK (arm-vita-eabi) the way vitasdk/buildscripts does, from sources fetched by git/apt.
set -e
W=${WORK:-$HOME/vita-build}                      # where everything is fetched and built
export VITASDK=$W/vitasdk
DEPS=$W/deps
S=$W/src
B=$W/build
P=$W/buildscripts/patches
J=2
mkdir -p $VITASDK $DEPS $B
export PATH=$VITASDK/bin:$PATH
T=arm-vita-eabi
step() { echo; echo "=== $1 $(date +%T)"; }
done_mark() { touch $B/.done-$1; }
is_done() { [ -f $B/.done-$1 ]; }

if ! is_done libelf; then step libelf
  rm -rf $B/libelf && cp -r $S/libelf $B/libelf && cd $B/libelf
  patch -p1 < $P/libelf-configure-in.patch
  autoreconf -i >/dev/null 2>&1 || true
  cp $W/buildscripts/config.guess $W/buildscripts/config.sub . 2>/dev/null || true
  CC=gcc ./configure --prefix=$DEPS --libdir=$DEPS/lib --disable-shared --disable-nls >/dev/null
  make -j$J >/dev/null && make install >/dev/null
  done_mark libelf
fi

if ! is_done binutils; then step binutils
  rm -rf $B/binutils-src $B/binutils && mkdir -p $B/binutils-src $B/binutils
  tar -xf $S/binutils-deb/binutils_2.42.orig.tar.xz -C $B/binutils-src --strip-components=1
  cd $B/binutils-src
  # 0001 (64 KiB data segment alignment) is written against binutils 2.46's elf.sc; same two lines, placed for 2.42
  python3 - <<'PYEOF'
p='ld/scripttempl/elf.sc'
s=open(p).read()
anchor='  ${CREATE_PIE+. = ${SHLIB_DATA_ADDR-${DATA_SEGMENT_ALIGN}};}\n'
assert s.count(anchor)==1, s.count(anchor)
add=anchor+'\n  /* Vita load segments require 64 KiB alignment and optional headroom for SCE metadata */\n  ${RELOCATING+. += DEFINED(__sce_headroom) ? __sce_headroom : 0;}\n  ${RELOCATING+. = ALIGN(0x10000);}\n'
open(p,'w').write(s.replace(anchor,add))
PYEOF
  for p in 0002-fix-broken-reloc 0003-fix-elf-vaddr 0004-fix-interworking-veneers 0005-genscripts-mkdir; do echo "patch $p"; patch -p1 --no-backup-if-mismatch < $P/binutils/$p.patch; done
  cp $W/buildscripts/config.guess $W/buildscripts/config.sub .
  cd $B/binutils
  CFLAGS="-O2 -std=gnu11" $B/binutils-src/configure --target=$T --prefix=/ --with-sysroot=$VITASDK \
     --disable-nls --disable-werror --disable-separate-code --enable-interwork --enable-plugins --without-zstd \
     --disable-gdb --disable-gdbserver --disable-sim --disable-gprofng "--with-pkgversion=GNU Tools for ARM Embedded Processors" >/dev/null
  make -j$J MAKEINFO=true INFO_DEPS= DVIS= pdfs= htmls= >/dev/null
  make install DESTDIR=$VITASDK MAKEINFO=true INFO_DEPS= DVIS= pdfs= htmls= >/dev/null
  done_mark binutils
fi

if ! is_done vita-toolchain; then step vita-toolchain
  rm -rf $B/vita-toolchain && mkdir -p $B/vita-toolchain && cd $B/vita-toolchain
  PKG_CONFIG_PATH=$DEPS/lib/pkgconfig cmake $S/vita-toolchain -DCMAKE_INSTALL_PREFIX=$VITASDK -DCMAKE_BUILD_TYPE=Release \
     -DCMAKE_PREFIX_PATH=$DEPS -DBUILD_TESTING=OFF >/dev/null
  make -j$J >/dev/null && make install >/dev/null
  done_mark vita-toolchain
fi

if ! is_done gcc-config; then step gcc-configure
  cd $S/gcc
  if [ ! -f .vita-patched ]; then
    for p in 0001-vita-target 0002-vita-driver 0004-host-compat; do echo "patch $p"; patch -p1 --no-backup-if-mismatch < $P/gcc/$p.patch; done
    touch .vita-patched
  fi
  rm -rf $B/gcc && mkdir -p $B/gcc && cd $B/gcc
  $S/gcc/configure --target=$T --prefix=$VITASDK --libdir=$VITASDK/lib --libexecdir=$VITASDK/lib \
    --with-sysroot=$VITASDK/$T \
    AR_FOR_TARGET=$VITASDK/bin/$T-ar LD_FOR_TARGET=$VITASDK/bin/$T-ld OBJDUMP_FOR_TARGET=$VITASDK/bin/$T-objdump \
    NM_FOR_TARGET=$VITASDK/bin/$T-nm RANLIB_FOR_TARGET=$VITASDK/bin/$T-ranlib READELF_FOR_TARGET=$VITASDK/bin/$T-readelf \
    STRIP_FOR_TARGET=$VITASDK/bin/$T-strip AS_FOR_TARGET=$VITASDK/bin/$T-as \
    --with-python-dir=share/gcc-$T --enable-languages=c,c++ --disable-decimal-float --disable-libcc1 --disable-libffi \
    --disable-libmudflap --disable-libquadmath --disable-libssp --disable-libstdcxx-pch --disable-nls --disable-shared \
    --disable-tls --with-gnu-as --with-gnu-ld --with-newlib --without-zstd --disable-multilib --with-arch=armv7-a \
    --with-tune=cortex-a9 --with-fpu=neon --with-float=hard --with-mode=thumb \
    "--with-pkgversion=GNU Tools for ARM Embedded Processors" --with-headers=yes --enable-threads=posix --disable-libgomp \
    --disable-bootstrap --disable-libsanitizer >/dev/null
  done_mark gcc-config
fi

if ! is_done gcc-core; then step gcc-core
  cd $B/gcc
  make -j$J all-gcc all-lto-plugin INHIBIT_LIBC_CFLAGS="-DUSE_TM_CLONE_REGISTRY=0" > $B/gcc-core.log 2>&1 || { tail -30 $B/gcc-core.log; exit 1; }
  make install-gcc install-lto-plugin >/dev/null
  done_mark gcc-core
fi

if ! is_done vita-headers; then step vita-headers
  rm -rf $B/vita-headers && mkdir -p $B/vita-headers && cd $B/vita-headers
  $VITASDK/bin/vita-libs-gen-2 -yml=$S/vita-headers/db -output=$B/vita-headers > /dev/null
  ARCH=$VITASDK/bin/$T make -j$J > $B/vita-headers.log 2>&1 || { tail -20 $B/vita-headers.log; exit 1; }
  mkdir -p $VITASDK/$T/lib $VITASDK/$T/include $VITASDK/share/vita-headers
  cp $B/vita-headers/*.a $VITASDK/$T/lib/
  cp -r $S/vita-headers/include/. $VITASDK/$T/include/
  cp -r $S/vita-headers/db $VITASDK/share/vita-headers/
  done_mark vita-headers
fi

if ! is_done newlib; then step newlib
  rm -rf $B/newlib && mkdir -p $B/newlib && cd $B/newlib
  CC_FOR_TARGET=$VITASDK/bin/$T-gcc GCC_FOR_TARGET=$VITASDK/bin/$T-gcc CXX_FOR_TARGET=$VITASDK/bin/$T-g++ \
  AR_FOR_TARGET=$VITASDK/bin/$T-ar AS_FOR_TARGET=$VITASDK/bin/$T-as LD_FOR_TARGET=$VITASDK/bin/$T-ld \
  NM_FOR_TARGET=$VITASDK/bin/$T-nm RANLIB_FOR_TARGET=$VITASDK/bin/$T-ranlib OBJDUMP_FOR_TARGET=$VITASDK/bin/$T-objdump \
  READELF_FOR_TARGET=$VITASDK/bin/$T-readelf STRIP_FOR_TARGET=$VITASDK/bin/$T-strip \
  $S/newlib/configure "CFLAGS_FOR_TARGET=-g -O2 -ffunction-sections -fdata-sections" --target=$T --prefix=/ \
    --with-build-sysroot=$VITASDK/$T --enable-newlib-io-long-long --enable-newlib-register-fini \
    --disable-newlib-supplied-syscalls --enable-newlib-long-time_t --disable-nls --enable-newlib-iconv --enable-newlib-mb >/dev/null
  make -j$J > $B/newlib.log 2>&1 || { tail -30 $B/newlib.log; exit 1; }
  make install DESTDIR=$VITASDK >/dev/null 2>&1
  done_mark newlib
fi

if ! is_done pthread; then step pthread-embedded
  rm -rf $B/pthread && cp -r $S/pthread-embedded $B/pthread && cd $B/pthread
  make -C platform/vita CC=$VITASDK/bin/$T-gcc CXX=$VITASDK/bin/$T-g++ AR=$VITASDK/bin/$T-ar \
     GLOBAL_CFLAGS=-Wno-error=int-conversion PREFIX=$VITASDK > $B/pthread.log 2>&1 || { tail -20 $B/pthread.log; exit 1; }
  make -C platform/vita PREFIX=$VITASDK/$T install >/dev/null
  done_mark pthread
fi

if ! is_done gcc-libs; then step gcc-target-libs
  cd $B/gcc
  make -j$J INHIBIT_LIBC_CFLAGS="-DUSE_TM_CLONE_REGISTRY=0" > $B/gcc-libs.log 2>&1 || { tail -40 $B/gcc-libs.log; exit 1; }
  make install > /dev/null 2>&1
  done_mark gcc-libs
fi
step "SDK DONE"
