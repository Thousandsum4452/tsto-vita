#!/bin/sh
# zlib for the PC bench (32-bit ARM Linux): bench_zlib.sh FOLDER
set -e
[ -n "$1" ] || { sed -n 2p "$0"; exit 1; }
W=$(mktemp -d)
git -c advice.detachedHead=false clone -q --depth 1 --branch v1.3.1 https://github.com/madler/zlib "$W/zlib"
mkdir -p "$1"
cd "$W/zlib"
CHOST=arm-linux-gnueabihf CFLAGS="-O2 -fPIC" ./configure --static --prefix="$1" > /dev/null
make -j2 libz.a > /dev/null
make install > /dev/null
rm -rf "$W"
echo "zlib for the bench is in $1"
