#!/usr/bin/env python3
"""Fail the build if a brew-start (coffee commit, tea execute) / pause / resume code appears in
product code (PLAN.md §0).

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
    # 8002 coffee commit, 40518 / 40524 pause / resume, 4512 tea execute (start)
    re.compile(r"\b(8002|40518|40524|4512)\b"),                  # decimal codes
    re.compile(r"0x(1f42|9e46|9e4c|11a0)\b", re.I),               # u16 literals
    re.compile(r"580101(421f|469e|4c9e|a011)", re.I),             # frame hex prefixes
    re.compile(r"0x42\s*,\s*0x1f|0x46\s*,\s*0x9e|0x4c\s*,\s*0x9e|0xa0\s*,\s*0x11", re.I),  # LE byte pairs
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


WRITE_API = re.compile(r"\b(writeValue|ble_gattc_write\w*|ble_att_clt_tx_write\w*)\s*\(")
TRANSPORT_IMPL = re.compile(r"(public|private|protected)\s+(xb::)?Transport\b")


def _walk_product(root):
    for d in SCAN_DIRS:
        for dirpath, _, files in os.walk(os.path.join(root, d)):
            for fn in files:
                if fn.endswith(EXTS) and not fn.endswith(".py"):
                    yield os.path.join(dirpath, fn)


def write_sites(root):
    """Exactly one GATT write call in src/ and the linked product libraries: BleLink::send.

    Counting sites alone does not prove gate dominance; the C++ side enforces that
    (xb::Transport::send is private, TxGate is its only friend). This check keeps the radio
    write in that one place and the Transport implementation to BleLink (PLAN.md §0).
    """
    sites, impls = [], []
    for path in _walk_product(root):
        rel = os.path.relpath(path, root)
        with open(path, encoding="utf-8", errors="replace") as fh:
            for no, line in enumerate(fh, 1):
                code = line.split("//", 1)[0]
                if WRITE_API.search(code):
                    sites.append(f"{rel}:{no}")
                if TRANSPORT_IMPL.search(code):
                    impls.append(f"{rel}:{no}")
    return sites, impls


def main(root):
    hits = scan(root)
    sites, impls = write_sites(root)
    if len(sites) != 1 or not sites[0].startswith(os.path.join("src", "machine", "ble_link.cpp")):
        hits.append("GATT write call sites must be exactly one, in src/machine/ble_link.cpp; found: " + ", ".join(sites))
    if len(impls) != 1 or not impls[0].startswith(os.path.join("src", "machine", "ble_link.h")):
        hits.append("xb::Transport must be implemented only by BleLink; found: " + ", ".join(impls))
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
