# Test fixtures

All fixtures are committed so CI never needs the gitignored `refs/` tree.

| Label | Meaning |
|---|---|
| **CAPTURED** | Bytes recorded from a real machine or the official app, as quoted by a reference. The only kind that validates a protocol claim. |
| **DERIVED** | Produced by running a reference implementation (xbloom-ble `protocol.py`). Proves we match that implementation only; never used to validate a point where we deliberately deviate (ceiling ratio, independent pattern/vibration bytes). |
| **SYNTHESIZED** | Written by us from the documented format (all cloud JSON, the info blob, brew timelines, CRC-recomputed telemetry). |

Reference revisions the DERIVED / CAPTURED vectors were taken from (checkouts under `refs/`):

| Ref | Commit |
|---|---|
| `refs/xbloom-ble` (MIT, © 2026 Janczykkkko) | `cfa29daa771fdd147de78c1844d2251ca81ea583` |
| `refs/XBRW` (docs used as behaviour reference only) | `35197514eadf70a71a32beec2f4e116c1e6844e2` |
| `refs/lilygo-amoled` | `87aabe888eea6a7c0f95ce1991ca75fa98c2a172` |

Files:

* `vectors.h` — BLE frames, each `#define` labelled.
* `cloud_json.h` — SYNTHESIZED cloud responses (`recipeVo` rows, list pages, public detail, login). No real
  account data: ids, names, tokens and emails are invented.
* `test_util.h` — hex helpers; `rxFrame()` builds CRC-valid SYNTHESIZED notifications.
* `rsa_test_key.h` — a throwaway 1024-bit RSA key pair generated for the round-trip test only.
