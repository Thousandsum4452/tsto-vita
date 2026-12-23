#!/bin/sh
# Plays the game that runs with CONTROL=FILE: control.sh FILE "tap 400 200" "wait 1500" "shot /tmp/a.ppm" ...; waits until it is done.
file=$1; shift
rm -f "$file.done"
for line in "$@"; do echo "$line"; done > "$file.new"
mv "$file.new" "$file"
for i in $(seq 300); do [ -f "$file.done" ] && exit 0; sleep 0.2; done
echo "no answer: is the game still running?"; exit 1
