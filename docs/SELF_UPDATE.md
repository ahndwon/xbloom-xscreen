# GitHub release updates

On the LilyGO T-RGB 2.1-inch release target (`t_rgb_21`), open **Settings → Updates → Check for update** (**설정 → 업데이트 → 업데이트 확인**). The board checks GitHub on demand and shows the running version, release version and image size. Tap **Update** to install. The quiet **Cancel** action, back chevron and right swipe cancel the check or download. After an error, **Try again** starts a fresh check and asks for confirmation again.

| Checking | Confirming a release |
| --- | --- |
| ![Korean checking screen](github_update_check.png) | ![Korean confirmation screen with synthetic versions](github_update_confirm.png) |

These screenshots use the native LVGL harness with synthetic versions and metadata.

## Eligibility and radio use

The update uses the same radio guard as the local wireless update window. It requires saved Wi-Fi and refuses while brewing or paused mid-brew, while staging a recipe or waiting for the machine button, when a known machine state is outside the idle, standby, finished and fault states, or while Wi-Fi setup, scanning, or the upload window is active. A connected or connecting machine with unknown status must report a safe state first. A disconnected machine is allowed, including a user-initiated BLE pause for the phone app. The machine link drops while the guard is held. Closing the screen releases it and requests the usual system reconnect, which respects a user-initiated pause. The radio guard persists through confirmation and installation, and eligibility is checked again at both confirmation and boot selection.

The Net task serializes the check and download with xBloom cloud work and refuses other queued network operations while the updater owns the radio. The app reads saved Wi-Fi settings. During updater-initiated Wi-Fi bring-up, the Arduino driver starts with NVS disabled and keeps STA configuration in RAM. The normal radio stack must have initialized the PHY first, since first-time PHY calibration can write to NVS. Firmware writes target the inactive application slot and OTA boot metadata.

## Discovery and version ordering

- The board fetches [the latest manifest](https://github.com/ahndwon/xbloom-xscreen/releases/latest/download/manifest.json) over HTTPS. It checks the manifest's tag against the tagged URL when GitHub redirects through one, then builds an explicit tagged firmware URL so a new release cannot switch the image during confirmation. Release tags must be stable three-component versions prefixed with `v`.
- The manifest is limited to 2 KiB and must declare the project, matching tag and version, an ESP32-S3 `t_rgb_21` app-only image, byte count and 64-hex SHA-256. Accepted sizes range from 256 bytes to the inactive slot's actual size.
- Numeric major, minor and patch components and SemVer prereleases determine running-build ordering. An equal release shows **Up to date**, an older release shows **Already on a newer version**, and unrecognized builds show **Unversioned build** and require an explicit **Update** tap.
- Requests follow up to four 301, 302, 307 or 308 redirects. Allowed targets use HTTPS and the repository's GitHub release URLs or the `objects.githubusercontent.com` and `release-assets.githubusercontent.com` CDNs. The GitHub alias can resolve to an explicit manifest URL. On the CDNs, root-relative, same-directory and query-relative locations are supported. Each hop logs the HTTP status. Redirects also log the destination hostname, status and Location length. Signed queries and full URLs stay out of the logs.

## T-RGB scanout during OTA (XS-16)

Flash erase and program operations can stall access to the ST7701 RGB framebuffer in PSRAM. When GDMA underruns, later lines can shift horizontally. T-RGB keeps LCD_CAM timing running at 10 MHz and uses an IRAM VSYNC handler to rearm the GDMA descriptor ring at each frame boundary, preserving the pixels already queued in the LCD FIFO.

GitHub self-update and ArduinoOTA wait for a fresh VSYNC before each flash program of up to 1,024 bytes and before each SDK erase request. The GitHub reader batches short TLS reads in its existing 4 KiB buffer. A flash operation that outlasts vertical blank can still disturb the current frame. The next VSYNC rearms DMA again. The planned 16 KiB RGB bounce allocation remains unused because a PSRAM-fed refill ISR would lose access to its source during cache-off writes on the pinned Arduino SDK.

On a physical T-RGB, run a complete GitHub release download and watch the update ring and text through the 0–100% interval. Confirm steady horizontal alignment, look for transient artifacts at erase boundaries, and record download time and the existing serial heap reports. Repeat with an ArduinoOTA upload to exercise its block erases.

## Host reproduction (2026-11-28)

The d54c726 firmware used this request:

```sh
curl --http1.0 -fsS -D api.headers -o api.json \
  -A xbloom-xscreen/0.1.0 -H 'Accept: application/vnd.github+json' \
  -H 'Accept-Encoding: identity' -H 'Connection: close' \
  https://api.github.com/repos/ahndwon/xbloom-xscreen/releases/latest
```

HTTP/1.0 and HTTP/1.1 requests both came back with status 200, `Content-Length: 8734` and no transfer or content encoding. Both bodies passed d54c726's unmodified native `parseRelease`, as did the separately fetched v0.1.0 tag response. The v0.1.1 body is preserved in the test fixtures. Replaying the captured headers through the old `Response::get` with a fake TLS transport also passed.

In d54c726, the consecutive lines `[upd] HTTP 200` and `[upd] Invalid release response` identify header rejection before any body read. A JSON parser or metadata limit failure would have logged `Invalid release metadata`. Replaying a 200 with chunked transfer encoding or without Content-Length produces the exact recorded error in the old reader. It also rejected malformed headers, duplicate or invalid lengths, and non-identity content encoding. The original on-device headers were unavailable, so the exact offending header could not be identified from the log or reproduced with the live response.

```sh
base=https://github.com/ahndwon/xbloom-xscreen/releases
curl --http1.1 -fsSL -A xbloom-xscreen/0.1.1 -H 'Accept-Encoding: identity' \
  "$base/latest/download/manifest.json" -o manifest.json
tag=$(jq -r .tag manifest.json)
printf '%s\n' "$tag" | grep -Eq '^v[0-9]+\.[0-9]+\.[0-9]+$' &&
  curl --http1.1 -fsSL -A xbloom-xscreen/0.1.1 -H 'Accept-Encoding: identity' \
    "$base/download/$tag/firmware.bin" -o firmware.bin &&
  test "$(wc -c < firmware.bin)" -eq "$(jq -r .size manifest.json)" &&
  printf '%s  firmware.bin\n' "$(jq -r .sha256 manifest.json)" | sha256sum -c -
```

The manifest returned 341 bytes after two 302s, through the v0.1.1 GitHub manifest URL and then `release-assets.githubusercontent.com`. The tagged image followed one 302 to the same CDN. The 4,594,448-byte image passed SHA-256 verification with `d7b13ea7406b97fc6aa9ecb9790f46c8d65414c2c64ce3b6f8848f72248ae524`.

## GitHub 302 header handling

The v0.1.2-era updater read the first 302 and found its 80-byte Location, then failed on GitHub's 4,203-byte Content-Security-Policy line. The old reader stopped when its 2,080-byte buffer filled and surfaced a network error before following the redirect. The next hop's roughly 915-byte signed Location fits within the existing 2,048-byte URL cap.

The reader keeps a bounded line prefix and drains oversized unused headers through CRLF under the HTTP exchange deadline. It skips those headers silently and keeps parsing. A truncated status line or required header fails explicitly. An oversized Location reports its length and cap. The header scratch space and redirect buffers prefer PSRAM and fall back to heap.

## TLS trust and maintenance

The release client uses the cloud client's nonblocking TLS transport with a separate, strict GitHub trust configuration in [update_roots.h](../src/net/update_roots.h). The clock comes from SNTP or the board RTC. The client verifies the hostname, signature chain and certificate dates, including the selected trust anchor. The SDK's built-in date checks are disabled, so the release client checks dates in its verification callback.

Verified from the build host on 2026-11-28 with OpenSSL forced to TLS 1.2 using only the embedded roots:

| Hostnames | Chain to the embedded trust anchor |
| --- | --- |
| `github.com` | Sectigo Public Server Authentication CA DV E36 → Sectigo Public Server Authentication Root E46 |
| `objects.githubusercontent.com`, `release-assets.githubusercontent.com` | Let's Encrypt YR1 → ISRG Root YR (cross-signed) → ISRG Root X1 |

For a CA rotation, identify the live issuer chains with SNI and obtain the replacement roots from the CA or the Mozilla trust store. Compare their SHA-256 fingerprints to the published CA fingerprints. Replace the PEMs in the header and verify each live hostname against just that root set:

```sh
sed -n '/-----BEGIN CERTIFICATE-----/,/-----END CERTIFICATE-----/p' src/net/update_roots.h > /tmp/xscreen-roots.pem
for host in github.com objects.githubusercontent.com release-assets.githubusercontent.com; do
  openssl s_client -tls1_2 -connect "$host:443" -servername "$host" -verify_hostname "$host" \
    -verify_return_error -no-CApath -no-CAstore -CAfile /tmp/xscreen-roots.pem </dev/null
done
```

The checked roots were Mozilla's Sectigo Public Server Authentication Root E46, SHA-256 `C90F26F0FB1B4018B22227519B5CA2B53E2CA5B3BE5CF18EFE1BEF47380C5383`, and ISRG Root X1, SHA-256 `96BCEC06264976F37460779ACF28C5A7CFE8A3C0AAE11A8FFCEE05C0BDDF08C6`. Ship a refreshed firmware over USB or the local update window if the old trust set can no longer validate GitHub.

## Transfer, validation and recovery

One TLS session is open at a time, including across redirects. The updater reads identity responses with bounded header scratch space and Content-Length, chunked, or clean-close framing. DNS and TCP connection each have a 5-second budget. Wi-Fi association, clock sync, the TLS handshake, HTTP headers and idle reads each have a 15-second budget. The complete check and install including confirmation must finish within 10 minutes. The UI reports progress without waiting for the Net task, and cancellation interrupts network waits and is checked again before boot selection.

The download uses a 4 KiB internal-memory buffer, sequential inactive-slot erases and incremental SHA-256. Metadata and redirect buffers prefer PSRAM. The boot partition is selected only after the byte count and digest match and the ESP image passes `esp_ota_end`. A cancelled or failed update leaves boot selection intact. The existing bootloader rollback and 20-second validation still apply. The device shows **Updated · restarting** before reboot.

The `[upd]` log includes heap before and after TLS, HTTP statuses and redirect hostnames with Location lengths, release and slot sizes, progress at 10% intervals, the SHA-256 result and `[upd] reboot`. Failures distinguish HTTP status, oversized or truncated bodies, invalid JSON, missing manifest fields, wrong board and invalid SHA-256. Serial includes the HTTP status, oversized byte count and cap, or the missing field name where applicable. Measure the internal heap and largest free block on hardware while checking and downloading. The device also needs an on-board test of cable-free reboot, BLE reconnection after cancel, and rollback.

The SHA-256 digest protects the transfer against corruption. The manifest and firmware both come from the same GitHub release, so a publisher with release access can replace both. Signed manifests and signing key rotation are future work.
