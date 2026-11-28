"""python3 -m unittest tools/test_release_manifest.py (XS-12)."""
import hashlib
import importlib.util
import os
import struct
import unittest

_spec = importlib.util.spec_from_file_location(
    "release_manifest", os.path.join(os.path.dirname(os.path.abspath(__file__)), "release_manifest.py"))
rm = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(rm)


def image(size=4096, chip=9):
    d = bytearray(size)
    d[0] = 0xE9
    struct.pack_into("<H", d, 12, chip)
    struct.pack_into("<I", d, 0x20, 0xABCD5432)
    d[0xB0:0xB8] = bytes(range(8))
    return bytes(d)


class Manifest(unittest.TestCase):
    def test_fields(self):
        d = image()
        m = rm.manifest(d, "v1.2.3")
        self.assertEqual(m["version"], "1.2.3")
        self.assertEqual(m["size"], len(d))
        self.assertEqual(m["sha256"], hashlib.sha256(d).hexdigest())
        self.assertEqual(m["elf_sha256_prefix"], "0001020304050607")
        self.assertEqual(m["file"], "firmware.bin")

    def test_refuses_wrong_images(self):
        for bad in (b"\0" * 4096, image(chip=0), image(size=rm.APP_SLOT_BYTES + 1)):
            with self.assertRaises(ValueError):
                rm.manifest(bad, "v1.0.0")


if __name__ == "__main__":
    unittest.main()
