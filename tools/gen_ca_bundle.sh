#!/bin/sh
# Regenerates data/x509_crt_bundle.bin from the current Mozilla bundle published by curl.se.
# Record the printed date and SHA-256 in data/README.md when you commit a new bundle.
set -e
tmp=$(mktemp -d)
curl -sS -o "$tmp/cacert.pem" https://curl.se/ca/cacert.pem
grep -m1 "as of" "$tmp/cacert.pem"
python3 "$(dirname "$0")/gen_ca_bundle.py" "$tmp/cacert.pem" "$(dirname "$0")/../data/x509_crt_bundle.bin"
rm -rf "$tmp"
