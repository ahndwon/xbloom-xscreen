# GitHub release updates for xbloom-xscreen

Proposed board-side update for the LilyGO T-RGB 2.1-inch release target (`t_rgb_21`). The current firmware supports local wireless upload from a computer. GitHub updates would start only when the user opens Settings → Wireless Update → Check for GitHub Update and confirms the version shown on the round display.

## Release discovery

- Request `https://api.github.com/repos/ahndwon/xbloom-xscreen/releases/latest` over HTTPS with a versioned `User-Agent: xbloom-xscreen/<version>` and `Accept: application/vnd.github+json`. The public API needs no token. Budget for 60 unauthenticated requests per hour per source IP and respect rate-limit and retry headers. Check only on demand and use conditional requests when an ETag is available.
- Bound the response size, JSON nesting, asset count and string lengths. Parse `tag_name` and `assets`. Resolve exactly one `manifest.json` and one `firmware.bin` from the same release at [ahndwon/xbloom-xscreen](https://github.com/ahndwon/xbloom-xscreen). Validate the manifest's project, tag, version, board, image type, size and SHA-256. Refuse malformed or incompatible releases and images larger than the inactive slot.
- Compare stable `vX.Y.Z` tags numerically with the stable `XB_FW_VERSION` value. Show “Up to date” for equal or older releases. A hash, dirty build or `dev` has unknown ordering. Show that explicitly and require a separate confirmation before replacing it with a stable build. Disable automatic downgrades.

## Transport and installation

1. Acquire the existing update/radio guard before starting. Refuse while brewing, armed, sending, or when safe machine state is unknown. Hold the guard across download, validation and reboot. Recheck eligibility after the confirmation and cancel while a new unsafe state can still be handled.
2. Use certificate and hostname verification against an updatable CA bundle and a valid clock. Follow a small number of HTTPS redirects to explicitly permitted GitHub release hosts, including `objects.githubusercontent.com` and `release-assets.githubusercontent.com`. Reject cross-scheme redirects, unexpected hosts, unrelated release paths on github.com and malformed URLs. Close the API and manifest connections before opening the image connection. Treat leaf pins as a separate design decision because GitHub rotates certificates.
3. Stream the app image into the inactive OTA slot through the existing Update/esp_ota path. Use a bounded buffer and incremental SHA-256. Require the exact manifest size and digest, verify the ESP32-S3 app image, then finalize and select the slot. With Arduino Update, perform the digest check before the call that commits the boot partition. Abort and leave the current app selected on every earlier failure.
4. Reboot into the pending image. Use the existing rollback support and 20-second validation window. Confirm only if the app reaches healthy operation and stays up through validation. A failed validation leaves the prior app available through rollback.
5. Use a calm round progress screen with the target version and clear stages for checking, downloading, verifying and restarting. Show byte-based progress during the download. On failure, return to Settings with a short reason and allow a fresh manual attempt.

Measure free internal heap and the largest free block with BLE, LVGL and the xBloom cloud TLS client active. Serialize those TLS sessions using the radio guard. Set connection and stream timeouts and verify that display updates and the watchdog keep running during flash writes.

SHA-256 from the same GitHub release protects against corruption. A compromised release publisher can replace both the image and hash. A future Ed25519-signed manifest verified with an embedded public key would add independent authenticity. Plan key rotation and recovery before making signatures mandatory.

Open questions include the measured TLS heap budget and buffer size, GitHub redirect host changes, recovery if a trusted root expires, experimental board or panel distribution, and the health checks required before confirming a candidate.
