# data/

The committed `x509_crt_bundle.b64` is the public Mozilla trust store in base64. PlatformIO decodes it before embedding.

`x509_crt_bundle.bin` is the HTTPS trust store embedded by `board_build.embed_files`. Its prefix
contains the subjects and public keys for Arduino-ESP32's bundle verifier. A date record for each
entry follows the prefix in the same order. The TLS client checks the record for the entry that
verified the chain before it sends an HTTP request.

| Field | Value |
|---|---|
| Input | Mozilla CA certificates from certifi 2026.10.23 |
| Input SHA-256 | `2ef52ad56b4803e264045c915e55c236cbfa045b84b81efefc218a19eb44bd2b` |
| Certificates | 118 |
| Generator | `tools/gen_ca_bundle.py` |

The 118 trust entries in the prefix match the previous curl.se Mozilla bundle byte for byte.
Regenerate with `tools/gen_ca_bundle.sh` and update the table. The Mozilla data is under MPL-2.0.
