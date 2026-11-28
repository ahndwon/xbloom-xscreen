"""Tests for tools/xb-ota-push.py (XS-10): run with `python3 -m unittest tools/test_xb_ota_push.py`.

The end-to-end test runs a fake device that speaks the ArduinoOTA exchange the way
ArduinoOTA.cpp (Arduino-ESP32 2.0.14) does: AUTH nonce, MD5(passhash:nonce:cnonce) check,
connect back, per-chunk byte counts, MD5 check, "OK".
"""
import hashlib
import importlib.util
import os
import socket
import struct
import sys
import threading
import unittest

_HERE = os.path.dirname(os.path.abspath(__file__))
_spec = importlib.util.spec_from_file_location("xb_ota_push", os.path.join(_HERE, "xb-ota-push.py"))
ota = importlib.util.module_from_spec(_spec)
sys.modules["xb_ota_push"] = ota  # dataclasses look the module up while the file loads
_spec.loader.exec_module(ota)


def fake_image(size=50_000, chip=9):
    d = bytearray(os.urandom(size))
    d[0] = 0xE9
    struct.pack_into("<H", d, 12, chip)
    struct.pack_into("<I", d, 0x20, 0xABCD5432)
    d[0x30:0x50] = b"esp-idf: v4.4.6".ljust(32, b"\0")
    return bytes(d)


class FakeDevice(threading.Thread):
    """One ArduinoOTA window on 127.0.0.1 with the given code."""

    def __init__(self, code, require_auth=True, corrupt=False):
        super().__init__(daemon=True)
        self.passhash = hashlib.md5(code.encode()).hexdigest()  # setPasswordHash(MD5(code))
        self.require_auth, self.corrupt = require_auth, corrupt
        self.udp = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.udp.bind(("127.0.0.1", 0))
        self.udp.settimeout(10)
        self.port = self.udp.getsockname()[1]
        self.received = b""
        self.result = None

    def run(self):
        try:
            self._serve()
        except OSError:
            self.result = self.result or "client went away"

    def _serve(self):
        msg, peer = self.udp.recvfrom(256)
        cmd, tcp_port, size, md5 = msg.decode().split()
        assert cmd == "0"
        if self.require_auth:
            nonce = hashlib.md5(b"micros").hexdigest()
            self.udp.sendto(f"AUTH {nonce}".encode(), peer)
            msg, peer = self.udp.recvfrom(256)
            code, cnonce, response = msg.decode().split()
            assert code == "200" and len(cnonce) == 32 and len(response) == 32
            expect = hashlib.md5(f"{self.passhash}:{nonce}:{cnonce}".encode()).hexdigest()
            if response != expect:
                self.udp.sendto(b"Authentication Failed", peer)
                self.result = "auth failed"
                return
        self.udp.sendto(b"OK", peer)
        c = socket.create_connection(("127.0.0.1", int(tcp_port)))
        total = int(size)
        while len(self.received) < total:
            b = c.recv(1460)
            if not b:
                break
            self.received += b
            c.sendall(str(len(b)).encode())
        ok = hashlib.md5(self.received).hexdigest() == md5 and not self.corrupt
        c.sendall(b"OK" if ok else b"ERROR[9]: MD5 Check Failed")
        c.close()
        self.result = "ok" if ok else "md5"


class PureParts(unittest.TestCase):
    def test_normalize(self):
        self.assertEqual(ota.normalize_code("7kq2-m9xz"), "7KQ2M9XZ")
        self.assertEqual(ota.normalize_code(" 7KQ2 M9XZ "), "7KQ2M9XZ")
        for bad in ("", "7KQ2-M9X", "7KQ2-M9XZZ", "7KQ2-M9X0", "IOIOIOIO", None):
            with self.assertRaises(ValueError):
                ota.normalize_code(bad)
        self.assertEqual(ota.ALPHABET, "23456789ABCDEFGHJKLMNPQRSTUVWXYZ")

    def test_auth_response_matches_arduinoota(self):
        # ArduinoOTA: challenge = _password ":" nonce ":" cnonce, _password = MD5(code) (setPasswordHash)
        nonce, cnonce = "0" * 32, "f" * 32
        ph = hashlib.md5(b"7KQ2M9XZ").hexdigest()
        want = hashlib.md5(f"{ph}:{nonce}:{cnonce}".encode()).hexdigest()
        self.assertEqual(ota.auth_response("7kq2-m9xz", nonce, cnonce), want)
        self.assertNotEqual(ota.auth_response("7KQ2M9XY", nonce, cnonce), want)

    def test_invitation(self):
        self.assertEqual(ota.invitation(40000, 123, "a" * 32), b"0 40000 123 " + b"a" * 32 + b"\n")

    def test_args(self):
        a = ota.parse_args(["fw.bin", "--host", "192.0.2.42", "--dry-run"])
        self.assertEqual((a.firmware, a.host, a.dry_run, a.discover), ("fw.bin", "192.0.2.42", True, False))
        self.assertTrue(ota.parse_args(["--discover"]).discover)
        with self.assertRaises(SystemExit):
            ota.parse_args([])

    def test_inspect_image(self):
        img = ota.inspect_image(fake_image())
        self.assertEqual(img.size, 50_000)
        with self.assertRaises(ValueError):
            ota.inspect_image(b"\x00" * 4096)
        with self.assertRaises(ValueError):
            ota.inspect_image(fake_image(chip=0))  # ESP32, not S3
        with self.assertRaises(ValueError):
            ota.inspect_image(fake_image(size=ota.APP_SLOT_BYTES + 1))

    def test_real_firmware_if_built(self):
        p = os.path.join(_HERE, "..", ".pio", "build", "t_rgb_21", "firmware.bin")
        if not os.path.exists(p):
            self.skipTest("firmware not built")
        img = ota.inspect_image(open(p, "rb").read())
        self.assertEqual(len(img.elf), 16)
        self.assertNotEqual(img.elf, "0" * 16)


class EndToEnd(unittest.TestCase):
    def test_upload_with_the_right_code(self):
        dev = FakeDevice("7KQ2M9XZ")
        dev.start()
        data = fake_image(200_000)
        ota.push("127.0.0.1", data, "7KQ2M9XZ", timeout=5, port=dev.port, progress=None)
        dev.join(5)
        self.assertEqual(dev.result, "ok")
        self.assertEqual(dev.received, data)

    def test_wrong_code_sends_nothing(self):
        dev = FakeDevice("7KQ2M9XZ")
        dev.start()
        with self.assertRaisesRegex(RuntimeError, "wrong code"):
            ota.push("127.0.0.1", fake_image(), "7KQ2M9XY", timeout=5, port=dev.port, progress=None)
        dev.join(5)
        self.assertEqual(dev.result, "auth failed")
        self.assertEqual(dev.received, b"")

    def test_refuses_an_unauthenticated_device(self):
        dev = FakeDevice("7KQ2M9XZ", require_auth=False)
        dev.start()
        with self.assertRaisesRegex(RuntimeError, "unauthenticated"):
            ota.push("127.0.0.1", fake_image(), "7KQ2M9XZ", timeout=5, port=dev.port, progress=None)

    def test_device_rejecting_the_image_is_an_error(self):
        dev = FakeDevice("7KQ2M9XZ", corrupt=True)
        dev.start()
        with self.assertRaisesRegex(RuntimeError, "unchanged"):
            ota.push("127.0.0.1", fake_image(), "7KQ2M9XZ", timeout=5, port=dev.port, progress=None)


if __name__ == "__main__":
    unittest.main()
