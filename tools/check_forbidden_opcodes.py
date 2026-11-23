#!/usr/bin/env python3
"""Fail the build if a brew-start / pause / resume code appears in product code (PLAN.md §0).

The commit (start), pause and resume codes may be written down in exactly one file:
lib/xbloom_proto/src/forbidden_codes.h. Anywhere else under src/ or lib/ (our libraries only,
not the vendored SensorLib) their hex or decimal literals, or the frame prefixes that would
carry them, fail the build.

Usage: python3 tools/check_forbidden_opcodes.py        (standalone / CI)
       extra_scripts = pre:tools/check_forbidden_opcodes.py   (PlatformIO, runs before every build)
"""
import os
import re
import sys

ALLOWED = {os.path.normpath("lib/xbloom_proto/src/forbidden_codes.h")}
SCAN_DIRS = ["src", "lib/xbloom_proto", "lib/xbloom_cloud", "lib/hal"]
EXTS = (".c", ".cc", ".cpp", ".h", ".hpp", ".ino", ".py", ".html", ".js")

PATTERNS = [
    re.compile(r"\b(8002|40518|40524)\b"),                       # decimal codes
    re.compile(r"0x(1f42|9e46|9e4c)\b", re.I),                    # u16 literals
    re.compile(r"580101(421f|469e|4c9e)", re.I),                  # frame hex prefixes
    re.compile(r"0x42\s*,\s*0x1f|0x46\s*,\s*0x9e|0x4c\s*,\s*0x9e", re.I),  # little-endian byte pairs
]


def scan(root):
    hits = []
    for d in SCAN_DIRS:
        base = os.path.join(root, d)
        for dirpath, _, files in os.walk(base):
            for fn in files:
                if not fn.endswith(EXTS):
                    continue
                path = os.path.join(dirpath, fn)
                rel = os.path.normpath(os.path.relpath(path, root))
                if rel in ALLOWED:
                    continue
                with open(path, encoding="utf-8", errors="replace") as fh:
                    for no, line in enumerate(fh, 1):
                        for pat in PATTERNS:
                            if pat.search(line):
                                hits.append(f"{rel}:{no}: {line.strip()}")
    return hits


def write_sites(root):
    """Exactly one NimBLE writeValue call in the firmware: BleLink::send (PLAN.md §0)."""
    sites = []
    for dirpath, _, files in os.walk(os.path.join(root, "src")):
        for fn in files:
            if fn.endswith(EXTS):
                path = os.path.join(dirpath, fn)
                with open(path, encoding="utf-8", errors="replace") as fh:
                    for no, line in enumerate(fh, 1):
                        if re.search(r"\bwriteValue\s*\(", line) and not line.strip().startswith("//"):
                            sites.append(f"{os.path.relpath(path, root)}:{no}")
    return sites


def main(root):
    hits = scan(root)
    sites = write_sites(root)
    if len(sites) != 1 or not sites[0].startswith(os.path.join("src", "machine", "ble_link.cpp")):
        hits.append("writeValue call sites must be exactly one, in src/machine/ble_link.cpp; found: " + ", ".join(sites))
    if hits:
        sys.stderr.write("FORBIDDEN OPCODE LITERAL(S) FOUND (PLAN.md §0):\n" + "\n".join(hits) + "\n")
        return 1
    print("check_forbidden_opcodes: OK")
    return 0


try:  # running as a PlatformIO extra_script
    Import("env")  # noqa: F821  (SCons builtin)
    _root = env.subst("$PROJECT_DIR")  # noqa: F821
    if main(_root) != 0:
        env.Exit(1)  # noqa: F821
except NameError:
    if __name__ == "__main__":
        sys.exit(main(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))
