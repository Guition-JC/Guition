#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Generate the diagnostic melody and the LVGL bitmap font using Python's standard library."""

import argparse
import math
from pathlib import Path
import struct
import wave

ROOT = Path(__file__).resolve().parents[1]


def make_audio():
    rate = 16000
    # Ten half-second tones: an original diagnostic sequence, not a song recording.
    notes = [60, 64, 67, 72, 69, 65, 62, 67, 64, 60]
    pcm = bytearray()
    for note in notes:
        frequency = 440 * 2 ** ((note - 69) / 12)
        for sample in range(rate // 2):
            t = sample / rate
            envelope = max(0, min(1, t / 0.015, (0.46 - t) / 0.035))
            value = 0.18 * envelope * (math.sin(2 * math.pi * frequency * t)
                                      + 0.15 * math.sin(4 * math.pi * frequency * t))
            pcm.extend(struct.pack('<h', round(value * 32767)))
    path = ROOT / 'assets/audio/tone.wav'
    path.parent.mkdir(parents=True, exist_ok=True)
    with wave.open(str(path), 'wb') as output:
        output.setparams((1, 2, rate, 0, 'NONE', 'not compressed'))
        output.writeframes(pcm)
    print(f'{path.name}: {len(pcm)} PCM bytes; 5 seconds, 16000 Hz, mono PCM16')


def make_font(source):
    charset = set((ROOT / 'assets/fonts/characters.txt').read_text().strip())
    codes = sorted(ord(c) for c in charset if ord(c) > 127 and not c.isspace())
    glyphs = {}
    for line in source.read_text().splitlines():
        code, bitmap = line.split(':')
        if int(code, 16) in codes:
            glyphs[int(code, 16)] = bytes.fromhex(bitmap)
    missing = set(codes) - glyphs.keys()
    if missing:
        raise ValueError(f'Missing glyphs: {"".join(chr(c) for c in sorted(missing))}')
    subset = ROOT / 'assets/fonts/guition-test-16.hex'
    subset.write_text(''.join(f'{c:04X}:{glyphs[c].hex().upper()}\n' for c in codes))
    bitmap = bytearray()
    descriptors = ['    {0, 0, 0, 0, 0, 0},']
    for code in codes:
        data = glyphs[code]
        width = len(data) // 2
        if width not in (8, 16):
            raise ValueError(f'Unexpected glyph width: {code:04X} = {width}')
        descriptors.append(f'    {{{len(bitmap)}, {width * 16}, {width}, 16, 0, -2}},')
        bitmap.extend(data)
    body = ['/* Generated from GNU Unifont 13.0.06. Font data: OFL-1.1.',
            ' * See assets/fonts/OFL-1.1.txt and assets/README.md. */',
            '#include "test_font.h"', '#include "sdkconfig.h"',
            '#if CONFIG_GUITION_TEST_LANGUAGE_CHINESE',
            'static const uint8_t glyph_bitmap[] = {']
    for i in range(0, len(bitmap), 16):
        body.append('    ' + ', '.join(f'0x{b:02x}' for b in bitmap[i:i + 16]) + ',')
    body += ['};', 'static const lv_font_fmt_txt_glyph_dsc_t glyph_dsc[] = {',
             *descriptors, '};', 'static const uint16_t unicode_list[] = {']
    for i in range(0, len(codes), 12):
        body.append('    ' + ', '.join(f'0x{c - codes[0]:04x}' for c in codes[i:i + 12]) + ',')
    body += ['};', 'static const lv_font_fmt_txt_cmap_t cmap = {',
             f'    .range_start = {codes[0]}, .range_length = {codes[-1] - codes[0] + 1},',
             '    .glyph_id_start = 1, .unicode_list = unicode_list,',
             f'    .list_length = {len(codes)}, .type = LV_FONT_FMT_TXT_CMAP_SPARSE_TINY,',
             '};', 'static const lv_font_fmt_txt_dsc_t descriptor = {',
             '    .glyph_bitmap = glyph_bitmap, .glyph_dsc = glyph_dsc,',
             '    .cmaps = &cmap, .cmap_num = 1, .bpp = 1,',
             '    .bitmap_format = LV_FONT_FMT_TXT_PLAIN,', '};',
             'const lv_font_t test_font_chinese = {',
             '    .get_glyph_dsc = lv_font_get_glyph_dsc_fmt_txt,',
             '    .get_glyph_bitmap = lv_font_get_bitmap_fmt_txt,',
             '    .line_height = 20, .base_line = 4,',
             '    .static_bitmap = 1, .dsc = &descriptor, .fallback = LV_FONT_DEFAULT,',
             '};', '#endif', '']
    (ROOT / 'main/test_font.c').write_text('\n'.join(body))
    print(f'Chinese font: {len(codes)} glyphs; {len(bitmap)} bitmap bytes')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--font-source', type=Path,
                        default=ROOT / 'assets/fonts/guition-test-16.hex')
    args = parser.parse_args()
    make_audio()
    make_font(args.font_source)


if __name__ == '__main__':
    main()
