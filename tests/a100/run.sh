#!/usr/bin/env bash
set -eu
cd "$(dirname "$0")/../.."
tmp=$(mktemp -d)
trap 'rm -f -- "$tmp"/*.h "$tmp/input" "$tmp/voice"; rmdir "$tmp"' EXIT
gcc -std=c99 -Wall -Werror -Isrc/components/ai/ai_ui/include -Isrc/components/ai/ai_ui/src/guided_wechat tests/a100/input.c -o "$tmp/input"
"$tmp/input"
# Supply only the device API doubles declared in voice.c, without the MCU SDK.
touch "$tmp"/{tuya_cloud_types,tal_api,tuya_ai_agent,ai_audio_player,ai_manage_mode,ai_mode_a100}.h
gcc -std=c99 -Wall -Werror -I"$tmp" -Isrc/components/ai/ai_mode/src tests/a100/voice.c -o "$tmp/voice"
"$tmp/voice"
echo "A100 input and conversation tests passed"
