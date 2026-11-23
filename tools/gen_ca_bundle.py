#!/usr/bin/env python3
"""Generate data/x509_crt_bundle.bin from a Mozilla cacert.pem (PLAN.md §2).

Output format (as read by the Arduino-ESP32 2.0.14 esp_crt_bundle.c):
  u16 BE  number of certificates
  per certificate, sorted by DER subject:  u16 BE subject_len | u16 BE pubkey_len | subject DER | SubjectPublicKeyInfo DER
  trailing dates, in the same order: notBefore then notAfter, each u16 BE year followed by month, day, hour, minute, second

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
        entries.append((name, key, c.not_valid_before_utc, c.not_valid_after_utc))
    entries.sort(key=lambda e: e[0])
    if len({entry[0] for entry in entries}) != len(entries):
        raise ValueError("Duplicate DER subjects in CA bundle")
    out = bytearray(struct.pack(">H", len(entries)))
    for name, key, _, _ in entries:
        out += struct.pack(">HH", len(name), len(key)) + name + key
    for _, _, start, end in entries:
        for t in (start, end):
            out += struct.pack(">H5B", t.year, t.month, t.day, t.hour, t.minute, t.second)
    open(dst, "wb").write(out)
    print(f"{len(entries)} certificates, {len(out)} bytes; input sha256 {hashlib.sha256(pem).hexdigest()}")


if __name__ == "__main__":
    main(sys.argv[1], sys.argv[2])
