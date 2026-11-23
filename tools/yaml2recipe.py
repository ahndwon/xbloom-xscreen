#!/usr/bin/env python3
"""Convert an xbloom-ble recipe YAML (refs/xbloom-ble/recipes/*.yaml) into the manual recipe JSON
schema accepted by the portal's "Recipe JSON" box (lib/xbloom_cloud/src/xc_map.h).

xbloom-ble's `agitation: true` encodes the vibration byte 02 (after) on the wire, so it maps to
"agitate": "after". `grind: 0` means grinder off. Usage: python3 tools/yaml2recipe.py recipe.yaml
Requires PyYAML.
"""
import json
import sys

import yaml

CUPS = {"omni": "omni", "xdripper": "omni", "xpod": "xpod", "other": "other", "tea": "tea"}

src = yaml.safe_load(open(sys.argv[1]))
out = {
    "name": src["name"],
    "dose_g": src["dose_g"],
    "grind": src.get("grind", 0),
    "cup": CUPS.get(str(src.get("dripper", "omni")).lower(), "other"),
    "pours": [],
}
rpm = None
for p in src["pours"]:
    rpm = rpm or p.get("rpm")
    out["pours"].append({
        "ml": p["ml"],
        "temp_c": p["temp_c"],
        "pattern": p.get("pattern", "spiral"),
        "agitate": "after" if p.get("agitation") else "none",
        "pause_s": p.get("pause_s", 0),
        "flow": p.get("flow_ml_s", 3.0),
    })
if out["grind"] and rpm:
    out["rpm"] = rpm
print(json.dumps(out))
