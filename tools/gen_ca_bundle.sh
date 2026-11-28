#!/usr/bin/env bash
# Regenerate the text-encoded Mozilla bundle from curl.se.
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
curl -fsSL https://curl.se/ca/cacert.pem -o "$tmp/cacert.pem"
python3 "$root/tools/gen_ca_bundle.py" "$tmp/cacert.pem" "$tmp/bundle"
python3 -m base64 "$tmp/bundle" > "$root/data/x509_crt_bundle.b64"
