#!/bin/sh
set -eu
here=$(cd "$(dirname "$0")" && pwd)
lib="$here/../../../../src/liblvgl/v9/lvgl"
gif="$lib/src/libs/gif"
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
head -c 64 "$1" > "$tmp/truncated.gif"
for cache in 1 0; do
    cc -O2 -DLV_CONF_PATH="$here/lv_conf.h" -DLV_GIF_CACHE_DECODE_DATA=$cache \
        -I"$lib" -I"$gif" "$here/check_frames.c" "$gif/gifdec.c" -o "$tmp/check"
    "$tmp/check" "$@"
    status=0
    "$tmp/check" "$tmp/truncated.gif" || status=$?
    case "$status" in
        1|2) ;;
        *) echo "Unexpected result for truncated input: $status" >&2; exit 1 ;;
    esac
done
