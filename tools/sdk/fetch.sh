#!/bin/bash
# Fetch toolchain sources, one at a time.
set -x
W=${WORK:-$HOME/vita-build}                      # where everything is fetched and built
S=$W/src
cd $S
find . -maxdepth 1 -name '*:*'
pin() { # name url sha
  local d=$S/$1
  [ -d $d/.git ] && return 0
  mkdir -p $d && git -C $d init -q && git -C $d remote add origin $2 && \
  GIT_LFS_SKIP_SMUDGE=1 git -C $d fetch -q --depth 1 origin $3 && git -C $d checkout -q FETCH_HEAD && echo "PINNED $1 $(git -C $d rev-parse HEAD)"
}
pin newlib https://github.com/vitasdk/newlib ae1fd167f9d08119b27186d7f8ec37a05ed54671
pin vita-headers https://github.com/vitasdk/vita-headers c00157c2abd6dfa05c126e7f2f4efb29e8431ba6
pin vita-toolchain https://github.com/vitasdk/vita-toolchain b91658c16525fde0f3ec1f86c7f5be97bc7d1be7
pin pthread-embedded https://github.com/vitasdk/pthread-embedded 808fe17c06a133f8f97f9dc5b0f56b1c7d96c766
# binutils from Ubuntu's source package (GNU mirrors are not reachable from here)
if [ ! -d $S/binutils-src ]; then
  sed 's/^Types: deb$/Types: deb deb-src/' /etc/apt/sources.list.d/ubuntu.sources > /tmp/ubuntu-src.sources 2>/dev/null
  if grep -q deb-src /tmp/ubuntu-src.sources; then cp /tmp/ubuntu-src.sources /etc/apt/sources.list.d/ubuntu.sources; fi
  DEBIAN_FRONTEND=noninteractive apt-get update -q >/dev/null 2>&1
  DEBIAN_FRONTEND=noninteractive apt-get install -y -q dpkg-dev >/dev/null 2>&1
  mkdir -p $S/binutils-deb && cd $S/binutils-deb && apt-get source --download-only binutils 2>&1 | tail -3
  ls -la $S/binutils-deb
  cd $S
fi
if [ ! -d $S/gcc/.git ]; then
  GIT_LFS_SKIP_SMUDGE=1 git clone -q --depth 1 --branch releases/gcc-15.2.0 https://github.com/gcc-mirror/gcc $S/gcc && echo "GCC CLONED"
fi
echo FETCH DONE
