#!/usr/bin/env python3
"""Host-side second implementation for the RSA round-trip (PLAN.md §5.2).

Decrypts the Base64 printed by test_embedded_rsa ("RSA_ROUNDTRIP_B64 ...") with the throwaway
private key from test/fixtures/rsa_test_key.h, block by block (PKCS#1 v1.5), and prints the
reassembled plaintext. Usage: python3 tools/rsa_roundtrip.py <base64>   (needs `cryptography`)
"""
import base64
import os
import re
import sys

from cryptography.hazmat.primitives import serialization
from cryptography.hazmat.primitives.asymmetric import padding

HERE = os.path.dirname(os.path.abspath(__file__))
hdr = open(os.path.join(HERE, "..", "test", "fixtures", "rsa_test_key.h")).read()
m = re.search(r"kTestRsaPrivatePem\[\] =\s*((?:\s*\".*\"\s*)+);", hdr)
pem = "\n".join(re.findall(r"\"(.*?)\\n\"", m.group(1))) + "\n"
key = serialization.load_pem_private_key(pem.encode(), password=None)
raw = base64.b64decode(sys.argv[1])
assert len(raw) % 128 == 0, "not a whole number of 128-byte blocks"
out = b"".join(key.decrypt(raw[i:i + 128], padding.PKCS1v15()) for i in range(0, len(raw), 128))
sys.stdout.write(out.decode("utf-8") + "\n")
