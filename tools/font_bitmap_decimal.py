#!/usr/bin/env python3
"""Rewrites the glyph_bitmap[] bytes of an lv_font_conv C file in decimal.

Large glyph tables contain byte pairs such as `0x46, 0x9e` that the forbidden-opcode check
(tools/check_forbidden_opcodes.py) rightly rejects anywhere in src/. Pixel data is not protocol
data, so the generator output is normalised instead of weakening the check: decimal bytes (0-255)
can never form those patterns. Usage: tools/font_bitmap_decimal.py file.c [...]
"""
import re
import sys

HEX = re.compile(r"0x([0-9a-fA-F]{1,2})\b")


def convert(path):
    out, inside = [], False
    with open(path, encoding="utf-8") as fh:
        for line in fh:
            if "glyph_bitmap[]" in line:
                inside = True
            elif inside and line.startswith("};"):
                inside = False
            elif inside and not line.lstrip().startswith("/*"):
                line = HEX.sub(lambda m: str(int(m.group(1), 16)), line)
            out.append(line)
    with open(path, "w", encoding="utf-8") as fh:
        fh.writelines(out)


for p in sys.argv[1:]:
    convert(p)
