#!/usr/bin/env python3
"""Generate data/x509_crt_bundle.bin from a Mozilla cacert.pem (PLAN.md §2).

Output format (as read by the Arduino-ESP32 2.0.14 esp_crt_bundle.c):
  u16 BE  number of certificates
  per certificate, sorted by DER subject:  u16 BE subject_len | u16 BE pubkey_len | subject DER | SubjectPublicKeyInfo DER

Usage: python3 tools/gen_ca_bundle.py cacert.pem data/x509_crt_bundle.bin
Requires: cryptography (pip install cryptography).
"""
import hashlib
import struct
import sys

from cryptography import x509
from cryptography.hazmat.primitives import serialization


def main(src, dst):
    pem = open(src, "rb").read()
    certs = x509.load_pem_x509_certificates(pem)
    entries = []
    for c in certs:
        name = c.subject.public_bytes()
        key = c.public_key().public_bytes(serialization.Encoding.DER,
                                          serialization.PublicFormat.SubjectPublicKeyInfo)
        entries.append((name, key))
    entries.sort(key=lambda e: e[0])
    out = bytearray(struct.pack(">H", len(entries)))
    for name, key in entries:
        out += struct.pack(">HH", len(name), len(key)) + name + key
    open(dst, "wb").write(out)
    print(f"{len(entries)} certificates, {len(out)} bytes; input sha256 {hashlib.sha256(pem).hexdigest()}")


if __name__ == "__main__":
    main(sys.argv[1], sys.argv[2])
