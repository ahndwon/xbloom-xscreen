# tls_repro

Host replay of the firmware's certificate check: mbedTLS 2.28.4 (the version in Arduino-ESP32
2.0.14), `data/x509_crt_bundle.bin`, a port of the Arduino-ESP32 bundle callback, and
`src/net/tls_anchor.h` (the exact code the device runs). `./run.sh` checks the captured
`client-api.xbloom.com` chain (2026-11-23: leaf ← Encryption Everywhere DV TLS CA - G2 ←
DigiCert Global Root G2 cross-signed by DigiCert Global Root CA) and some forged chains.

Root cause of "Login: Secure connection failed" (2026-11): the server's top certificate is
issued by DigiCert Global Root CA, which is no longer in the Mozilla-derived bundle. The old
callback required the top certificate's issuer to be a bundle entry and rejected the chain. The
fix also accepts a top certificate whose subject and public key match a bundle entry: it is the
same trust anchor, re-issued.

Refresh the chain with
`openssl s_client -connect client-api.xbloom.com:443 -servername client-api.xbloom.com -showcerts </dev/null`.
