#!/bin/bash
set -x
W=${WORK:-$HOME/vita-build}                      # where everything is fetched and built
S=$W/libsrc
mkdir -p $S && cd $S
find . -maxdepth 1 -name '*:*'
pin() { # dir url ref
  local d=$S/$1
  [ -d $d/.git ] && return 0
  mkdir -p $d && git -C $d init -q && git -C $d remote add origin $2 && \
  GIT_LFS_SKIP_SMUDGE=1 timeout 300 git -C $d fetch -q --depth 1 origin $3 && git -C $d checkout -q FETCH_HEAD && echo "PINNED $1 $(git -C $d rev-parse HEAD)"
}
pin vitaGL https://github.com/Rinnegatamante/vitaGL a226645aa83088ec6824b3e2c695c9bdf5b51217
pin vitaShaRK https://github.com/Rinnegatamante/vitaShaRK refs/tags/v.1.7
pin SceShaccCgExt https://github.com/bythos14/SceShaccCgExt refs/tags/v1.0.1
pin math-neon https://github.com/Rinnegatamante/math-neon 0faab814782c071ff4015527f1ca955ab1ccc470
pin kubridge https://github.com/bythos14/kubridge 417ddde9a744eba98d769382c1c1372b8e119139
pin taiHEN https://github.com/yifanlu/taiHEN refs/tags/v0.11
pin openal-soft https://github.com/kcat/openal-soft refs/tags/openal-soft-1.19.1
pin isage-openal https://github.com/isage/openal-soft master
pin zlib https://github.com/madler/zlib refs/tags/v1.3.1
echo LIBS FETCHED
