#!/usr/bin/env bash
set -euo pipefail
test_dir="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
project_dir="$(cd -- "$test_dir/.." && pwd)"
codec_dir="${CODEC_DEV_DIR:-$project_dir/managed_components/espressif__esp_codec_dev}"
if [[ ! -f "$codec_dir/src/codec_dev_i2s_bus.c" && -z "${CODEC_DEV_DIR:-}" ]]; then
    codec_dir="$project_dir/../demo/managed_components/espressif__esp_codec_dev"
fi
build_dir="$project_dir/build-host-tests/backends"
mkdir -p "$build_dir"
printf 'ES8389 and bus/layout sources: %s\n' "$codec_dir"
"${CC:-cc}" -std=c11 -Wall -Wextra -Wno-unused-parameter -Wno-unused-function \
    -Wno-sign-compare -Wno-unused-variable -ffunction-sections -fdata-sections -Wl,--gc-sections \
    '-DESP_CODEC_DEV_VERSION="host-source-test"' \
    "-DCODEC_ES8389_SOURCE=\"$codec_dir/device/es8389/es8389.c\"" \
    -I"$test_dir/stubs/es8389" -I"$test_dir/stubs/software_volume" \
    -I"$codec_dir/include" -I"$codec_dir/include/codec" -I"$codec_dir/interface" \
    -I"$codec_dir/device/include" -I"$codec_dir/device/private_inc" -I"$codec_dir/private_inc" \
    "$test_dir/test_backends_es8389_bus.c" "$codec_dir/src/codec_dev_i2s_bus.c" \
    "$codec_dir/src/codec_dev_map.c" "$codec_dir/src/codec_dev_layout.c" \
    "$codec_dir/src/audio_hw_base.c" -o "$build_dir/test_es8389_bus"
if [[ $# == 0 ]]; then set -- 4; fi
"$build_dir/test_es8389_bus" "$@"
