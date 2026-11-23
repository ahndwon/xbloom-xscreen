#!/usr/bin/env python3
"""DEV-ONLY: print DERIVED test vectors by running refs/xbloom-ble/xbloom_ble/protocol.py.

CI never runs this (refs/ is gitignored). The output is pasted into test/fixtures/vectors.h with the
DERIVED label; a derived vector can never validate a point where we deliberately deviate from
xbloom-ble (ceiling ratio, independent pattern/vibration bytes). Usage: python3 tools/gen_vectors.py
"""
import os
import sys

sys.path.insert(0, os.path.join(os.path.dirname(__file__), "..", "refs", "xbloom-ble"))
from xbloom_ble import protocol as p  # noqa: E402

simple = {"dose": 16, "grind": 62, "pours": [
    {"ml": 35, "temp": 90, "pattern": "spiral", "pause": 40, "rpm": 100, "flow": 3.0},
    {"ml": 115, "temp": 90, "pattern": "spiral", "pause": 5, "rpm": 100, "flow": 3.0}]}
over = {"dose": 18, "grind": 75, "pours": [
    {"ml": 45, "temp": 92, "pattern": "spiral", "agitation": True, "pause": 30, "rpm": 90, "flow": 3.0},
    {"ml": 235, "temp": 91, "pattern": "spiral", "pause": 5, "rpm": 90, "flow": 3.2}]}
print("V_A4           ", p.build_session_start().hex())
print("V_STATUS_QUERY ", p.build_status_query().hex())
print("V_CANCEL       ", p.build_cancel().hex())
for name, r in (("simple", simple), ("over_127ml", over)):
    for f in p.build_load_frames(r):
        print(name, f.hex())
