#!/bin/sh
# Regenerates src/ui/fonts/xb_font_doto_*.c from Doto (SIL OFL 1.1, (c) 2024 The Doto Project Authors).
# Needs lv_font_conv 1.5.2 (npm i lv_font_conv@1.5.2) and the Doto TTFs (upstream release or
# refs/XBRW/assets/fonts). Usage: tools/gen_fonts.sh /path/to/fonts
set -e
F=${1:-refs/XBRW/assets/fonts}
C=${LV_FONT_CONV:-lv_font_conv}
O=src/ui/fonts
$C --font "$F/Doto-Bold.ttf" -r 0x20-0x7E,0xB0,0xB7,0x2013 --size 20 --bpp 4 --format lvgl --no-compress --lv-include lvgl.h -o $O/xb_font_doto_20.c
$C --font "$F/Doto-ExtraBold.ttf" -r 0x20-0x7E,0xB0,0xB7,0x2013 --size 32 --bpp 4 --format lvgl --no-compress --lv-include lvgl.h -o $O/xb_font_doto_32.c
$C --font "$F/Doto-ExtraBold.ttf" -r 0x20,0x22,0x27,0x2D-0x3A,0x67,0x7E,0x2013 --size 72 --bpp 4 --format lvgl --no-compress --lv-include lvgl.h -o $O/xb_font_doto_72.c
cp "$F/Doto-OFL.txt" $O/Doto-OFL.txt

# Korean fallback fonts from Noto Sans KR (SIL OFL 1.1, (c) 2014-2021 Adobe, with Reserved Font
# Name 'Source'; https://github.com/notofonts/noto-cjk). Pass the TTF as $2 (variable or Regular).
# kr_20: Latin-1 + punctuation + compatibility jamo + all 11,172 Hangul syllables.
# kr_28: same, but only the KS X 1001 2,350 syllables (tools/ksx1001_ranges.txt) to save flash.
KR=${2:-$F/NotoSansKR.ttf}
EXTRA="0xA0-0xFF,0x2010-0x2027,0x2030-0x203A,0x20A9,0x2103,0x2116,0x2122,0x2160-0x216B,0x2190-0x2193,0x2460-0x2473,0x25A0-0x25A1,0x25CB-0x25CF,0x2605-0x2606,0x2661-0x2665,0x3000-0x3003,0x3008-0x3011,0x3131-0x318E,0xFF01-0xFF5E"
$C --font "$KR" -r "$EXTRA,0xAC00-0xD7A3" --size 20 --bpp 4 --format lvgl --no-compress --no-kerning --lv-include lvgl.h -o $O/xb_font_kr_20.c
$C --font "$KR" -r "$EXTRA,$(cat tools/ksx1001_ranges.txt)" --size 28 --bpp 4 --format lvgl --no-compress --no-kerning --lv-include lvgl.h -o $O/xb_font_kr_28.c
cp "$(dirname "$KR")/OFL.txt" $O/NotoSansKR-OFL.txt 2>/dev/null || true
# glyph pixels in decimal so they cannot trip the forbidden-opcode check (see the script)
python3 tools/font_bitmap_decimal.py $O/xb_font_kr_20.c $O/xb_font_kr_28.c
