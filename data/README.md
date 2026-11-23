# data/

`x509_crt_bundle.bin` — trust store for HTTPS to the xBloom cloud, embedded into the firmware with
`board_build.embed_files` and passed to `WiFiClientSecure::setCACertBundle()` via the linker symbol
`_binary_data_x509_crt_bundle_bin_start`.

| Field | Value |
|---|---|
| Input | Mozilla CA certificate store, `https://curl.se/ca/cacert.pem` |
| Input date | "Certificate data from Mozilla as of: Thu Nov  5 04:12:01 2026 GMT" |
| Input SHA-256 | `427c064216761a1e72a8b30f0d954d08cb6e4435a82091fb865afd20c8497285` |
| Certificates | 118 |
| Generator | `tools/gen_ca_bundle.py` (format of the Arduino-ESP32 2.0.14 `esp_crt_bundle.c`) |

Regenerate with `tools/gen_ca_bundle.sh` and update this table. The Mozilla data is under MPL-2.0.
