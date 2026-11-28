# xbloom-xscreen

Unofficial firmware for a round LilyGO ESP32-S3 display paired with an xBloom Studio. It shows recipes, machine status and brew progress. Sending a recipe arms the machine. Start brewing using the physical control on the Studio.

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

The build sets `XB_FW_VERSION` from `XB_VERSION` (a release tag such as `v0.1.0` becomes `0.1.0`), then falls back to Git describe and finally `dev` for source archives. The version appears in the boot log, Settings → About and the post-update OTA announcement.

## Releases and wireless updates

A stable `vX.Y.Z` tag triggers history and tree scans, native and tool tests, and a board build before the release can publish. Each [GitHub release](https://github.com/ahndwon/xbloom-xscreen/releases/latest) includes `firmware.bin`, `firmware.bin.sha256`, `manifest.json` and the identical `xbloom-xscreen-<version>-t_rgb_21.bin` app image.

On a `t_rgb_21` board running firmware with GitHub self-update support, open **Settings → Wireless Update → Check for update** (**설정 → 무선 업데이트 → 업데이트 확인**), review the release and tap **Update**. The board downloads the app over HTTPS and verifies the size and SHA-256 before switching slots. See [GitHub release updates](docs/SELF_UPDATE.md).

For a local upload, verify the downloaded image with `sha256sum -c firmware.bin.sha256`, open **Settings → Wireless Update → Open Update Window** and follow the tool prompts.

```sh
python3 -m pip install zeroconf
python3 tools/xb-ota-push.py firmware.bin
```

Run from the same network using the one-time code shown on the display.

## Security and contributions

Keep credentials, device identifiers, private network details, serial captures and personal screenshots out of commits. Use dummy values in tests. Install gitleaks and enable the local pre-push hook with `tools/install-hooks.sh`. It checks the commit range and tree for each pushed ref. CI also checks the full reachable history.

The firmware is [MIT-licensed](LICENSE). Dependencies and their notices are listed in [THIRD_PARTY.md](THIRD_PARTY.md).
