#!/bin/sh
set -eu
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
cd "$here/../../../.."
platform=platform/GD32H77X
adapter=$platform/tuyaos/tuyaos_adapter/include
power=src/peripherals/power/tdl_power
out=$(mktemp -d)
trap 'rm -f "$out/estimate" "$out/status" "$out/adc"; rmdir "$out"' EXIT
compile_power_test() {
    cc -std=gnu11 -Wall -Wextra -Werror -ffunction-sections -fdata-sections -Wl,--gc-sections \
        -I"$platform/tests/fixtures" -I"$adapter/utilities/include" -I"$adapter/adc" -I"$adapter/gpio" \
        -Isrc/common/include -Isrc/tal_system/include -I"$power/include" "$@"
}
compile_power_test "$here/test_battery.c" -o "$out/estimate"
compile_power_test "$here/test_power_status.c" "$power/src/tdl_power_manage.c" "$adapter/utilities/src/tuya_list.c" -o "$out/status"
"$out/status"
compile_power_test -DENABLE_POWER_ADC_DIAGNOSTICS=1 "$here/test_power_status.c" \
    "$power/src/tdl_power_manage.c" "$adapter/utilities/src/tuya_list.c" -o "$out/adc"
"$out/adc"
"$out/estimate" "$@"
