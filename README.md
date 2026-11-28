# xbloom-xscreen

Unofficial firmware for a round LilyGO ESP32-S3 display paired with an xBloom Studio. It shows recipes, machine status and brew progress. Sending a recipe arms the machine. Start brewing using the physical control on the Studio.

## Home

Open **Settings → Machine → Machine info** (**설정 → 머신 → 정보**) for machine status. Swipe left on Home to open Recipes. A right swipe stays on Home.

Home shows **LOW WATER** (**물부족**) from the machine’s `0x0C` state, its `40522` low-water notification, or the tank level in byte 33 of its machine-info report. The indicator uses incoming reports only. A transition out of the fault or back to idle clears the previous warning, and a new machine-info report can clear the tank flag. [HomoLand telemetry](https://github.com/HomoLand/xbloom-studio-brew/blob/f5cfeb9c12c955575eb6e84ab071490c79c5d97a/packages/core/xbloom_ble/telemetry.py), [XBRW protocol](https://github.com/hessius/XBRW/blob/35197514eadf70a71a32beec2f4e116c1e6844e2/library/machine/protocol.ts).

## Hardware

| LilyGO board | PlatformIO environment |
| --- | --- |
| T-RGB 2.1-inch original panel | `t_rgb_21` |
| T-RGB 2.1-inch V2 panel | `t_rgb_21_rev2` |
| T-RGB 2.8-inch with working GT911 touch | `t_rgb_21` (panel selected by touch detection) |
| T-Display-S3 AMOLED 1.75-inch | `tdisplay_amoled_175` |

The build targets 16 MB flash and 8 MB PSRAM. GitHub Releases target the original T-RGB 2.1-inch panel. The cloud API and BLE protocol can change independently of this firmware.

## Build and test

Install Python 3, PlatformIO Core and a host C++ compiler.

```sh
python3 -m pip install 'platformio==6.1.18'
pio test -e native
pio run -e t_rgb_21
```

The ESP32 build runs the forbidden-opcode check and writes the app image to `.pio/build/t_rgb_21/firmware.bin`. For initial USB installation, run `pio run -e t_rgb_21 -t upload` with the environment for your panel. Enter Wi-Fi and optional xBloom account information at runtime from the setup portal.

The build sets `XB_FW_VERSION` from `XB_VERSION` (a release tag such as `v0.1.0` becomes `0.1.0`), then falls back to Git describe and finally `dev` for source archives. The version appears in the boot log, Settings → Updates and the post-update OTA announcement.

## Releases and wireless updates

A stable `vX.Y.Z` tag triggers history and tree scans, native and tool tests, and a board build before the release can publish. Each [GitHub release](https://github.com/ahndwon/xbloom-xscreen/releases/latest) includes `firmware.bin`, `firmware.bin.sha256`, `manifest.json` and the identical `xbloom-xscreen-<version>-t_rgb_21.bin` app image.

On a `t_rgb_21` board running firmware with GitHub self-update support, open **Settings → Updates → Check for update** (**설정 → 업데이트 → 업데이트 확인**), review the release and tap **Update**. The board downloads the app over HTTPS and verifies the size and SHA-256 before switching slots. See [GitHub release updates](docs/SELF_UPDATE.md).

For a local upload, verify the downloaded image with `sha256sum -c firmware.bin.sha256`, open **Settings → Updates → Open Update Window** and follow the tool prompts.

```sh
python3 -m pip install zeroconf
python3 tools/xb-ota-push.py firmware.bin
```

Run from the same network using the one-time code shown on the display.

## Security and contributions

Keep credentials, device identifiers, private network details, serial captures and personal screenshots out of commits. Use dummy values in tests. Install gitleaks and enable the local pre-push hook with `tools/install-hooks.sh`. It checks the commit range and tree for each pushed ref. CI also checks the full reachable history.

The firmware is [MIT-licensed](LICENSE). Dependencies and their notices are listed in [THIRD_PARTY.md](THIRD_PARTY.md).
