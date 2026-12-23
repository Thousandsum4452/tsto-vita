#!/bin/sh
# OpenAL Soft for the PC bench (32-bit ARM Linux), with its "wave" output: bench/run.sh with SOUND=OUT/libopenal.a.
#   tools/sdk/bench_openal.sh OPENAL_SOFT_SOURCE OUT      (the same 1.19.1 with the Vita patch that the app links, or plain)
set -e
SRC=$(cd "$1" && pwd); mkdir -p "$2"; cd "$2"
printf 'set(CMAKE_SYSTEM_NAME Linux)\nset(CMAKE_SYSTEM_PROCESSOR arm)\nset(CMAKE_C_COMPILER arm-linux-gnueabihf-gcc)\nset(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)\nset(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)\n' > arm.cmake
cmake "$SRC" -DCMAKE_POLICY_VERSION_MINIMUM=3.5 -DCMAKE_TOOLCHAIN_FILE=arm.cmake -DLIBTYPE=STATIC -DALSOFT_UTILS=OFF -DALSOFT_EXAMPLES=OFF \
    -DALSOFT_TESTS=OFF -DALSOFT_NO_CONFIG_UTIL=ON -DALSOFT_BACKEND_OSS=OFF -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_C_FLAGS="-mcpu=cortex-a9 -mfpu=neon -mfloat-abi=hard -O2" > cmake.log
make OpenAL > make.log 2>&1 || { tail -5 make.log; exit 1; }
ls -la "$PWD/libopenal.a"
