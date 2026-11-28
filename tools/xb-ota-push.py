#!/usr/bin/env python3
"""xb-ota-push - send a firmware.bin to xbloom-screen over Wi-Fi, no USB (XS-10).

Copy to the Mac as ~/.xb-tools/xb-ota-push.py and run it with the tools venv:

    /Users/example/.xb-tools/venv/bin/pip install zeroconf        # once (esptool/pyserial already there)
    # on the device: Settings > WIRELESS UPDATE > OPEN UPDATE WINDOW, read the code on the screen
    XB_OTA_CODE=7KQ2-M9XZ ~/.xb-tools/venv/bin/python ~/.xb-tools/xb-ota-push.py firmware.bin
    ~/.xb-tools/venv/bin/python ~/.xb-tools/xb-ota-push.py --discover
    ~/.xb-tools/venv/bin/python ~/.xb-tools/xb-ota-push.py --dry-run firmware.bin

Protocol: the ArduinoOTA / espota exchange the device runs while its update window is open
(UDP 3232): invitation "0 <tcp port> <size> <md5>", the device answers "AUTH <nonce>", we answer
"200 <cnonce> MD5(MD5(code):nonce:cnonce)", the device says "OK" and connects back to our TCP
port, we stream the image and it acknowledges every chunk, then "OK" after it verified the MD5
and the image. The code itself never goes over the air, and it is never stored by this script:
it comes from $XB_OTA_CODE, --code or a hidden prompt.

After the upload the device restarts; the new app confirms itself after 20 s of running (else
the bootloader rolls back) and then advertises _xbloom._tcp with TXT elf=<first 8 bytes of its
ELF SHA-256>. This script waits for that to say the NEW build is running.
"""
from __future__ import annotations

import argparse
import getpass
import hashlib
import os
import secrets
import socket
import struct
import sys
import time
from dataclasses import dataclass

HOST_NAME = "xbloom-screen"
OTA_PORT = 3232
ALPHABET = "23456789ABCDEFGHJKLMNPQRSTUVWXYZ"  # = src/app/ota_secret.h kAlphabet
CODE_LEN = 8
APP_SLOT_BYTES = 0x640000  # default_16MB.csv app0 / app1 (6400 KB)
CHIP_ESP32S3 = 9
CHUNK = 1460  # the device reads at most 1460 bytes per step


# ----------------------------------------------------------------------------- pure parts
def normalize_code(text: str) -> str:
    """'7kq2-m9xz' -> '7KQ2M9XZ'; ValueError if it is not a device code."""
    code = "".join(ch for ch in (text or "") if ch not in "- ").upper()
    if len(code) != CODE_LEN or any(ch not in ALPHABET for ch in code):
        raise ValueError("the code is 8 symbols like 7KQ2-M9XZ (shown on the device screen)")
    return code


def password_hash(code: str) -> str:
    return hashlib.md5(normalize_code(code).encode()).hexdigest()


def auth_response(code: str, nonce: str, cnonce: str) -> str:
    """What ArduinoOTA checks: MD5(MD5(password) + ':' + nonce + ':' + cnonce), lowercase hex."""
    return hashlib.md5(f"{password_hash(code)}:{nonce}:{cnonce}".encode()).hexdigest()


def invitation(tcp_port: int, size: int, md5hex: str) -> bytes:
    return f"0 {tcp_port} {size} {md5hex}\n".encode()  # 0 = U_FLASH


@dataclass
class Image:
    size: int
    md5: str
    elf: str        # first 8 bytes of the app ELF SHA-256 (what the device announces)
    idf: str


def inspect_image(data: bytes) -> Image:
    """Sanity checks before anything is sent: an ESP32-S3 app image that fits the app slot."""
    if len(data) < 0x100 or data[0] != 0xE9:
        raise ValueError("not an ESP32 app image (no 0xE9 header) - use .pio/build/t_rgb_21/firmware.bin")
    chip = struct.unpack_from("<H", data, 12)[0]
    if chip != CHIP_ESP32S3:
        raise ValueError(f"image is for chip id {chip}, not the ESP32-S3 ({CHIP_ESP32S3})")
    if struct.unpack_from("<I", data, 0x20)[0] != 0xABCD5432:
        raise ValueError("no app description in the image (not an application binary)")
    if len(data) > APP_SLOT_BYTES:
        raise ValueError(f"image is {len(data)} bytes, the app slot holds {APP_SLOT_BYTES}")
    idf = data[0x30:0x50].split(b"\0")[0].decode(errors="replace")
    return Image(len(data), hashlib.md5(data).hexdigest(), data[0xB0:0xB8].hex(), idf)


def parse_args(argv: list[str] | None = None) -> argparse.Namespace:
    p = argparse.ArgumentParser(description="Send firmware.bin to xbloom-screen over Wi-Fi (no USB).")
    p.add_argument("firmware", nargs="?", help="path to firmware.bin (.pio/build/t_rgb_21/firmware.bin)")
    p.add_argument("--host", help="IP or name (default: find xbloom-screen.local by mDNS)")
    p.add_argument("--code", help="the code on the device screen (prefer $XB_OTA_CODE or the prompt)")
    p.add_argument("--discover", action="store_true", help="only list xbloom-screen devices on the LAN")
    p.add_argument("--dry-run", action="store_true", help="check the image and find the device; send nothing")
    p.add_argument("--no-wait", action="store_true", help="do not wait for the new build to come back")
    p.add_argument("--timeout", type=float, default=10.0, help="discovery / reply timeout in seconds")
    a = p.parse_args(argv)
    if not a.discover and not a.firmware:
        p.error("firmware.bin is required (or use --discover)")
    return a


# ----------------------------------------------------------------------------- network parts
def discover(timeout: float, services=("_arduino._tcp.local.", "_xbloom._tcp.local.")) -> list[dict]:
    """xbloom-screen devices via mDNS: {name, ip, port, txt, service}. Falls back to the OS resolver."""
    found: list[dict] = []
    try:
        from zeroconf import ServiceBrowser, Zeroconf  # pip install zeroconf
    except ImportError:
        zc = None
    else:
        zc = Zeroconf()
        names: list[tuple[str, str]] = []

        class _L:
            def add_service(self, z, t, n):
                names.append((t, n))

            def update_service(self, z, t, n):
                pass

            def remove_service(self, z, t, n):
                pass

        browsers = [ServiceBrowser(zc, s, _L()) for s in services]
        time.sleep(min(timeout, 3.0))
        for t, n in names:
            info = zc.get_service_info(t, n, timeout=int(timeout * 1000))
            if not info or not n.lower().startswith(HOST_NAME):
                continue
            txt = {k.decode(): (v.decode() if v else "") for k, v in (info.properties or {}).items()}
            for ip in info.parsed_addresses():
                found.append({"name": n, "ip": ip, "port": info.port, "txt": txt, "service": t})
        for b in browsers:
            b.cancel()
        zc.close()
    if not found:
        try:
            ip = socket.gethostbyname(f"{HOST_NAME}.local")  # macOS resolves .local itself
            found.append({"name": f"{HOST_NAME}.local", "ip": ip, "port": OTA_PORT, "txt": {}, "service": "resolver"})
        except OSError:
            pass
    return found


def _progress(done: int, total: int) -> None:
    w = 30
    n = int(w * done / total) if total else w
    sys.stderr.write(f"\r  [{'#' * n}{'.' * (w - n)}] {100 * done // max(total, 1):3d}%  {done}/{total} B")
    sys.stderr.flush()


def push(host: str, data: bytes, code: str, timeout: float = 10.0, port: int = OTA_PORT, progress=_progress) -> None:
    img = inspect_image(data) if data[:1] == b"\xe9" else None
    md5hex = img.md5 if img else hashlib.md5(data).hexdigest()
    srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    srv.bind(("0.0.0.0", 0))
    srv.listen(1)
    tcp_port = srv.getsockname()[1]
    udp = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    udp.settimeout(timeout)
    try:
        udp.sendto(invitation(tcp_port, len(data), md5hex), (host, port))
        reply = udp.recv(64).decode(errors="replace").strip()
        if not reply.startswith("AUTH "):
            raise RuntimeError(f"device did not ask for the code (got {reply!r}) - refusing an unauthenticated upload")
        nonce = reply[5:].strip()
        cnonce = secrets.token_hex(16)
        udp.sendto(f"200 {cnonce} {auth_response(code, nonce, cnonce)}\n".encode(), (host, port))
        reply = udp.recv(64).decode(errors="replace").strip()
        if reply != "OK":
            raise RuntimeError("wrong code (the device counts failures and closes after 5)" if "Auth" in reply
                               else f"device refused: {reply!r}")
        srv.settimeout(15)
        conn, _ = srv.accept()
    finally:
        udp.close()
    seen = ""
    with conn:
        conn.settimeout(10)
        sent = 0
        while sent < len(data):
            chunk = data[sent:sent + CHUNK]
            conn.sendall(chunk)
            sent += len(chunk)
            seen = (seen + conn.recv(64).decode(errors="replace"))[-64:]  # per-chunk byte counts
            if progress:
                progress(sent, len(data))
        if progress:
            sys.stderr.write("\n")
        conn.settimeout(60)  # the device verifies MD5 + image before it answers
        deadline = time.time() + 60
        while "OK" not in seen and time.time() < deadline:
            more = conn.recv(64).decode(errors="replace")
            if not more:
                break
            seen = (seen + more)[-128:]
    srv.close()
    if "OK" not in seen:
        raise RuntimeError(f"no OK after the upload (device said {seen[-40:]!r}); the running app is unchanged")


def wait_back(elf: str, timeout: float = 150.0) -> bool:
    """The restarted device advertises _xbloom._tcp TXT elf=<elf> after it confirmed itself."""
    deadline = time.time() + timeout
    while time.time() < deadline:
        for d in discover(5.0, services=("_xbloom._tcp.local.",)):
            if d["txt"].get("elf") == elf:
                return True
        time.sleep(3)
    return False


def main(argv: list[str] | None = None) -> int:
    a = parse_args(argv)
    if a.discover:
        devs = discover(a.timeout)
        if not devs:
            print("no xbloom-screen found (open Settings > WIRELESS UPDATE on the device; same Wi-Fi as this Mac)")
            return 1
        for d in devs:
            print(f"{d['name']}  {d['ip']}:{d['port']}  {d['service']}  {d['txt']}")
        return 0
    with open(a.firmware, "rb") as f:
        data = f.read()
    try:
        img = inspect_image(data)
    except ValueError as e:
        print(f"error: {e}", file=sys.stderr)
        return 2
    print(f"image  {a.firmware}: {img.size} B, md5 {img.md5}, elf {img.elf}, {img.idf}")
    host = a.host
    if not host:
        devs = [d for d in discover(a.timeout) if d["service"] != "_xbloom._tcp.local."]
        if not devs:
            print("error: device not found - open the update window on the device, or pass --host <ip>", file=sys.stderr)
            return 3
        host = devs[0]["ip"]
    print(f"device {host}:{OTA_PORT}")
    if a.dry_run:
        print("dry run: nothing sent")
        return 0
    raw = a.code or os.environ.get("XB_OTA_CODE") or getpass.getpass("code on the device screen: ")
    try:
        code = normalize_code(raw)
    except ValueError as e:
        print(f"error: {e}", file=sys.stderr)
        return 2
    try:
        push(host, data, code, a.timeout)
    except (OSError, RuntimeError) as e:
        print(f"\nerror: {e}", file=sys.stderr)
        return 4
    print("uploaded and verified by the device - it restarts into the new build")
    if a.no_wait:
        return 0
    print("waiting for the new build to confirm itself (about 30 s)...")
    if wait_back(img.elf):
        print(f"back: running elf {img.elf}")
        return 0
    print("not seen yet (needs zeroconf, or Wi-Fi on the device was busy). Check Settings > ABOUT on the device.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
