"""python3 -m unittest tools/test_fw_version.py — the version script's pure parts (XS-12)."""
import importlib.util
import os
import tempfile
import unittest

_spec = importlib.util.spec_from_file_location(
    "fw_version", os.path.join(os.path.dirname(os.path.abspath(__file__)), "fw_version.py"))
fv = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(fv)


class Version(unittest.TestCase):
    def test_normalize(self):
        self.assertEqual(fv.normalize("v1.2.3"), "1.2.3")
        self.assertEqual(fv.normalize("refs/tags/v0.4.0"), "0.4.0")
        self.assertEqual(fv.normalize("v1.2.3-4-gabc1234-dirty"), "1.2.3-4-gabc1234-dirty")
        self.assertEqual(fv.normalize('1.0 "x"; rm'), "1.0xrm")
        self.assertEqual(fv.normalize("vx"), "vx")
        self.assertEqual(len(fv.normalize("1" * 80)), fv.MAX_LEN)
        self.assertEqual(fv.normalize(None), "")

    def test_env_wins_then_git_then_dev(self):
        self.assertEqual(fv.fw_version({"XB_VERSION": "v2.0.1"}), "2.0.1")
        with tempfile.TemporaryDirectory() as d:  # not a git checkout: a source tarball
            self.assertEqual(fv.fw_version({}, cwd=d), "dev")


if __name__ == "__main__":
    unittest.main()
