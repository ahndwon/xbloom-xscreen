#!/usr/bin/env python3
"""release_manifest.py firmware.bin vX.Y.Z  -> manifest.json on stdout (XS-12).

The manifest a board-side update (docs/SELF_UPDATE.md) reads before downloading firmware.bin:
version (tag without the v), file, size, sha256, chip, the app ELF SHA-256 prefix the device
reports after an update, and the OTA slot size the image must fit. Refuses an image that is not
an ESP32-S3 app or does not fit the slot, so a bad build never becomes a release.
"""
import hashlib
import json
import re
import struct
import sys

RELEASE_TAG = re.compile(r"v(?:0|[1-9][0-9]{0,8})(?:\.(?:0|[1-9][0-9]{0,8})){2}")
APP_SLOT_BYTES = 0x640000  # default_16MB.csv app0 / app1
CHIP_ESP32S3 = 9


def manifest(data, tag):
    if len(data) < 0x100 or data[0] != 0xE9:
        raise ValueError("not an ESP32 app image")
    if struct.unpack_from("<H", data, 12)[0] != CHIP_ESP32S3:
        raise ValueError("not an ESP32-S3 image")
    if struct.unpack_from("<I", data, 0x20)[0] != 0xABCD5432:
        raise ValueError("no app description (not the app image)")
    if len(data) > APP_SLOT_BYTES:
        raise ValueError("image does not fit the app slot")
    if not RELEASE_TAG.fullmatch(tag):
        raise ValueError("expected a stable release tag vX.Y.Z")
    version = tag[1:]
    return {
        "name": "xbloom-xscreen",
        "board": "t_rgb_21",
        "version": version,
        "tag": tag,
        "file": "firmware.bin",
        "image_type": "app-only",
        "size": len(data),
        "sha256": hashlib.sha256(data).hexdigest(),
        "elf_sha256_prefix": data[0xB0:0xB8].hex(),
        "chip": "esp32s3",
        "app_slot_bytes": APP_SLOT_BYTES,
    }


def main(argv):
    if len(argv) != 3:
        print(__doc__.splitlines()[0], file=sys.stderr)
        return 2
    with open(argv[1], "rb") as f:
        data = f.read()
    try:
        m = manifest(data, argv[2])
    except ValueError as e:
        print("release_manifest: %s" % e, file=sys.stderr)
        return 1
    print(json.dumps(m, indent=2, sort_keys=True))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
