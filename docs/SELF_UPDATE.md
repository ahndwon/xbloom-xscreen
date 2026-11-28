# GitHub release updates

On the LilyGO T-RGB 2.1-inch release target (`t_rgb_21`), open **Settings → Wireless Update → Check for update** (**설정 → 무선 업데이트 → 업데이트 확인**). The board checks GitHub on demand and shows the running version, release version and image size. Tap **Update** to install. The quiet **Cancel** action, back chevron and right swipe cancel the check or download. After an error, **Try again** starts a fresh check and asks for confirmation again.

| Checking | Confirming a release |
| --- | --- |
| ![Korean checking screen](github_update_check.png) | ![Korean confirmation screen with synthetic versions](github_update_confirm.png) |

These screenshots use the native LVGL harness with synthetic versions and metadata.

## Eligibility and radio use

The update uses the same radio guard as the local wireless update window. It requires saved Wi-Fi and refuses while brewing or paused mid-brew, while staging a recipe or waiting for the machine button, when a known machine state is outside the idle, standby, finished and fault states, or while Wi-Fi setup, scanning, or the upload window is active. A connected or connecting machine with unknown status must report a safe state first. A disconnected machine is allowed, including a user-initiated BLE pause for the phone app. The machine link drops while the guard is held. Closing the screen releases it and requests the usual system reconnect, which respects a user-initiated pause. The radio guard persists through confirmation and installation, and eligibility is checked again at both confirmation and boot selection.

The Net task serializes the check and download with xBloom cloud work and refuses other queued network operations while the updater owns the radio. The app reads saved Wi-Fi settings. During updater-initiated Wi-Fi bring-up, the Arduino driver starts with NVS disabled and keeps STA configuration in RAM. The normal radio stack must have initialized the PHY first, since first-time PHY calibration can write to NVS. Firmware writes target the inactive application slot and OTA boot metadata.

## Discovery and version ordering

- The board makes an unauthenticated HTTPS GET to `https://api.github.com/repos/ahndwon/xbloom-xscreen/releases/latest` with `User-Agent: xbloom-xscreen/<version>` and `Accept: application/vnd.github+json`.
- The public API budget is 60 unauthenticated requests per hour per source IP. An in-memory ETag permits conditional checks. The updater observes GitHub rate-limit reset and numeric retry headers and waits for another manual check.
- The API body is limited to 24 KiB, JSON depth to 12, raw string lengths to 8 KiB and the asset list to 32 entries. The two required assets must be unique and match the exact repository, tag and filenames. The manifest is limited to 2 KiB and must declare the matching project, release tag and version, an ESP32-S3 `t_rgb_21` app-only firmware image, its byte count and a 64-hex SHA-256 digest. The accepted size is 256 bytes through the inactive slot's actual size.
- Numeric major, minor and patch components and SemVer prereleases determine ordering. A leading `v` is optional for the running build. An equal release shows **Up to date**. An older release shows **Already on a newer version**. Development, dirty, Git-describe and unrecognized build strings show **Unversioned build** and require an explicit **Update** tap to replace.
- Asset requests follow up to four 301, 302, 307 or 308 redirects. Allowed targets use HTTPS and the GitHub release path or the `objects.githubusercontent.com` and `release-assets.githubusercontent.com` CDNs. Root-relative, same-directory and query-relative locations are supported within that allowlist. Loops, URL credentials, alternate ports, dot-segment paths, fragments and unrelated hosts are refused. Logs show redirect hostnames only.

## TLS trust and maintenance

The release client uses the cloud client's nonblocking TLS transport with a separate, strict GitHub trust configuration in [update_roots.h](../src/net/update_roots.h). The clock comes from SNTP or the board RTC. The client verifies the hostname, signature chain and certificate dates, including the selected trust anchor. The SDK's built-in date checks are disabled, so the release client checks dates in its verification callback.

Verified from the build host on 2026-11-28 with OpenSSL using only the embedded roots:

| Hostnames | Chain to the embedded trust anchor |
| --- | --- |
| `api.github.com`, `github.com` | Sectigo Public Server Authentication CA DV E36 → Sectigo Public Server Authentication Root E46 |
| `objects.githubusercontent.com`, `release-assets.githubusercontent.com` | Let's Encrypt YR1 → ISRG Root YR (cross-signed) → ISRG Root X1 |

For a CA rotation, identify the live issuer chains with SNI and obtain the replacement roots from the CA or the Mozilla trust store. Compare their SHA-256 fingerprints to the published CA fingerprints. Replace the PEMs in the header and verify each live hostname against just that root set:

```sh
sed -n '/-----BEGIN CERTIFICATE-----/,/-----END CERTIFICATE-----/p' src/net/update_roots.h > /tmp/xscreen-roots.pem
for host in api.github.com github.com objects.githubusercontent.com release-assets.githubusercontent.com; do
  openssl s_client -connect "$host:443" -servername "$host" -verify_hostname "$host" \
    -verify_return_error -no-CApath -no-CAstore -CAfile /tmp/xscreen-roots.pem </dev/null
done
```

The checked roots were Mozilla's Sectigo Public Server Authentication Root E46, SHA-256 `C90F26F0FB1B4018B22227519B5CA2B53E2CA5B3BE5CF18EFE1BEF47380C5383`, and ISRG Root X1, SHA-256 `96BCEC06264976F37460779ACF28C5A7CFE8A3C0AAE11A8FFCEE05C0BDDF08C6`. Ship a refreshed firmware over USB or the local update window if the old trust set can no longer validate GitHub.

## Transfer, validation and recovery

One TLS session is open at a time, including across redirects. The updater reads identity responses with a bounded header and explicit Content-Length. DNS and TCP connection each have a 5-second budget. Wi-Fi association, clock sync, the TLS handshake, HTTP headers and idle reads each have a 15-second budget. The complete check and install including confirmation must finish within 10 minutes. The UI reports progress without waiting for the Net task, and cancellation interrupts network waits and is checked again before boot selection.

The download uses a 4 KiB internal-memory buffer, sequential inactive-slot erases and incremental SHA-256. Metadata and redirect buffers prefer PSRAM. The boot partition is selected only after the byte count and digest match and the ESP image passes `esp_ota_end`. A cancelled or failed update leaves boot selection intact. The existing bootloader rollback and 20-second validation still apply. The device shows **Updated · restarting** before reboot.

The `[upd]` log includes heap before and after TLS, redirect hostnames, release and slot sizes, progress at 10% intervals, the SHA-256 result and `[upd] reboot`. Measure the internal heap and largest free block on hardware while checking and downloading. The device also needs an on-board test of cable-free reboot, BLE reconnection after cancel, and rollback.

The SHA-256 digest protects the transfer against corruption. The manifest and firmware both come from the same GitHub release, so a publisher with release access can replace both. Signed manifests and signing key rotation are future work.
