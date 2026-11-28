#!/bin/sh
# Builds mbedTLS 2.28.4 (the firmware's version) and replays the captured xBloom chain plus forged
# chains through the legacy and fixed verify logic. Needs gcc/g++, curl, openssl.
set -e
here=$(cd "$(dirname "$0")" && pwd); root="$here/../.."
w=${TLS_REPRO_WORK:-/tmp/xb-tls-repro}; mkdir -p "$w"; cd "$w"
if [ ! -f mb/libmb.a ]; then
  curl -sSL https://github.com/Mbed-TLS/mbedtls/archive/refs/tags/v2.28.4.tar.gz | tar xz
  mv mbedtls-2.28.4 mb; mkdir -p mb/obj
  for f in mb/library/*.c; do gcc -O1 -c -Imb/include "$f" -o mb/obj/$(basename "$f" .c).o; done
  ar rcs mb/libmb.a mb/obj/*.o
fi
g++ -std=gnu++17 -O1 -I mb/include -I "$root/lib/xbloom_cloud/src" -I "$root/lib/xbloom_proto/src" -I "$root/.pio/libdeps/native/ArduinoJson/src" \
  "$here/repro.cpp" "$root/lib/xbloom_cloud/src/xc_ca_bundle.cpp" mb/libmb.a -o repro
B="$w/x509_crt_bundle.bin"; C="$here/chain_client-api.xbloom.com.pem"; H=client-api.xbloom.com
python3 -m base64 -d "$root/data/x509_crt_bundle.b64" > "$B"
# Forged chain: copies of the real names, attacker keys.
csplit -s -z -f real "$C" '/BEGIN CERTIFICATE/' '{*}'
subj() { openssl x509 -in "$1" -noout -subject -nameopt RFC2253 | sed 's/^subject=//' | awk -F, '{for(i=NF;i>0;i--) printf "/%s",$i}'; }
openssl req -x509 -newkey rsa:2048 -nodes -keyout fr.key -subj "$(subj real02)" -days 30 -out fr.pem 2>/dev/null
openssl req -newkey rsa:2048 -nodes -keyout fi.key -subj "$(subj real01)" -out fi.csr 2>/dev/null
printf 'basicConstraints=critical,CA:TRUE\nkeyUsage=critical,keyCertSign,cRLSign\n' > ca.ext
openssl x509 -req -in fi.csr -CA fr.pem -CAkey fr.key -CAcreateserial -days 30 -extfile ca.ext -out fi.pem 2>/dev/null
openssl req -newkey rsa:2048 -nodes -keyout fl.key -subj "/CN=*.xbloom.com" -out fl.csr 2>/dev/null
printf 'subjectAltName=DNS:*.xbloom.com\n' > leaf.ext
openssl x509 -req -in fl.csr -CA fi.pem -CAkey fi.key -CAcreateserial -days 30 -extfile leaf.ext -out fl.pem 2>/dev/null
cat fl.pem fi.pem fr.pem > forged.pem
# Real leaf + intermediate with a forged "Global Root G2" on top (key differs from the pinned one).
cat real00 real01 fr.pem > mixed.pem
rc=0
echo "== real chain, legacy logic (expected: REJECTED)"; ./repro "$B" "$C" $H legacy && rc=1 || true
echo "== real chain, fixed logic (expected: TRUSTED)"; ./repro "$B" "$C" $H || rc=1
echo "== real chain, wrong host (expected: REJECTED)"; ./repro "$B" "$C" evil.example.com && rc=1 || true
echo "== forged chain (expected: REJECTED)"; ./repro "$B" forged.pem $H && rc=1 || true
echo "== real leaf+int, forged root copy (expected: REJECTED)"; ./repro "$B" mixed.pem $H && rc=1 || true
echo "== real leaf+int only (expected: TRUSTED)"; cat real00 real01 > short.pem; ./repro "$B" short.pem $H || rc=1
[ $rc = 0 ] && echo "ALL EXPECTATIONS MET" || echo "EXPECTATION FAILED"
exit $rc
