#!/usr/bin/env bash
set -euo pipefail

test_dir="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
project_dir="$(cd -- "$test_dir/.." && pwd)"
build_dir="$project_dir/build-host-tests/backends"
mkdir -p "$build_dir"
compiler="${CC:-cc}"
flags=(-std=c11 -Wall -Wextra -Werror -I"$test_dir/stubs")
link_flags=(-ffunction-sections -fdata-sections -Wl,--gc-sections)

# Check boards with neither audio backend as well as both native DAC DMA layouts.
for config in "0 0 0" "1 0 0" "0 1 0" "0 1 1" "1 1 1"; do
    read -r codec dac align <<< "$config"
    "$compiler" "${flags[@]}" -fsyntax-only \
        -DCONFIG_ESP_BOARD_DEV_AUDIO_CODEC_SUPPORT="$codec" \
        -DCONFIG_ESP_BOARD_PERIPH_DAC_SUPPORT="$dac" \
        -DCONFIG_DAC_DMA_AUTO_16BIT_ALIGN="$align" "$project_dir/main/test_audio.c"
done

for align in 0 1; do
    binary="$build_dir/test_audio_wave_$align"
    "$compiler" "${flags[@]}" "${link_flags[@]}" \
        -DCONFIG_ESP_BOARD_DEV_AUDIO_CODEC_SUPPORT=0 \
        -DCONFIG_ESP_BOARD_PERIPH_DAC_SUPPORT=1 \
        -DCONFIG_DAC_DMA_AUTO_16BIT_ALIGN="$align" \
        "$test_dir/test_backends_audio_wave.c" -o "$binary"
    "$binary"
done

"$compiler" "${flags[@]}" "${link_flags[@]}" \
    -DCONFIG_ESP_BOARD_DEV_AUDIO_CODEC_SUPPORT=1 \
    -DCONFIG_ESP_BOARD_PERIPH_DAC_SUPPORT=0 \
    "$test_dir/test_backends_audio_capture.c" -o "$build_dir/test_audio_capture"
"$build_dir/test_audio_capture"

"$compiler" "${flags[@]}" "${link_flags[@]}" \
    -DCONFIG_ESP_BOARD_DEV_AUDIO_CODEC_SUPPORT=1 \
    -DCONFIG_ESP_BOARD_PERIPH_DAC_SUPPORT=0 \
    "$test_dir/test_backends_audio_output.c" -o "$build_dir/test_audio_output"
"$build_dir/test_audio_output"

"$compiler" "${flags[@]}" -DCONFIG_ESP_BOARD_DEV_FS_FAT_SUPPORT=1 "$test_dir/test_backends_storage.c" \
    "$project_dir/main/test_model.c" -o "$build_dir/test_storage"
"$build_dir/test_storage"

"$compiler" "${flags[@]}" "${link_flags[@]}" \
    "$test_dir/test_backends_storage_disabled.c" -o "$build_dir/test_storage_disabled"
"$build_dir/test_storage_disabled"
