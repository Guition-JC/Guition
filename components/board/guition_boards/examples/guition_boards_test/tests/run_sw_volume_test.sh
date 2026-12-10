#!/usr/bin/env bash
set -euo pipefail

test_dir="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
project_dir="$(cd -- "$test_dir/.." && pwd)"
codec_dir="${CODEC_DEV_DIR:-$project_dir/managed_components/espressif__esp_codec_dev}"
if [[ ! -f "$codec_dir/src/audio_codec_sw_vol.c" && -z "${CODEC_DEV_DIR:-}" ]]; then
    codec_dir="$project_dir/../demo/managed_components/espressif__esp_codec_dev"
fi
if [[ ! -f "$codec_dir/src/audio_codec_sw_vol.c" ]]; then
    echo "Set CODEC_DEV_DIR to an existing esp_codec_dev component directory" >&2
    exit 2
fi
build_dir="$project_dir/build-host-tests/backends"
mkdir -p "$build_dir"
printf 'Software volume source: %s\n' "$codec_dir/src/audio_codec_sw_vol.c"
"${CC:-cc}" -std=c11 -Wall -Wextra -Werror -Wno-unused-parameter \
    '-DESP_CODEC_DEV_VERSION="host-source-test"' \
    -I"$test_dir/stubs/software_volume" -I"$codec_dir/private_inc" \
    -I"$codec_dir/interface" -I"$codec_dir/include" \
    "$test_dir/test_backends_sw_volume.c" "$codec_dir/src/audio_codec_sw_vol.c" \
    -lm -o "$build_dir/test_sw_volume"
"$build_dir/test_sw_volume" "$@"
