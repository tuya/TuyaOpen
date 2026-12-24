#!/bin/sh
set -eu
here=$(cd "$(dirname "$0")" && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
cc -std=c99 -Wall -Wextra -Werror -I"$here/mock" -I"$here/../src" \
    "$here/check_catalog.c" "$here/../src/gif_catalog.c" -o "$tmp/check"
cd "$tmp"
./check 0 0
mkdir -p animations/sub.gif
./check 0 0
printf GIF89a > animations/short.gif
printf 'GIF89a\377\377\377\377\200\000\000' > animations/huge.gif
printf 'GIF89a\000\000\010\000\200\000\000' > animations/zero.gif
cp "$here/../assets/animations/orbit.gif" animations/ignored.bin
cp animations/ignored.bin "animations/$(printf '%150d' 1).gif"
./check 0 0
cp animations/ignored.bin animations/renamed.GIF
./check 1 65536
cp "$here/../assets/animations/wave.gif" animations/wave.gif
./check 2 67584
i=0
while [ "$i" -lt 34 ]; do
    cp animations/wave.gif "animations/$i.gif"
    i=$((i+1))
done
./check 32 67584
echo "GIF catalog checks passed"
