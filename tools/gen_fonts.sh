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
