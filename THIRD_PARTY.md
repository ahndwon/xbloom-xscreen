# Third-party components

Inventory of components linked into or embedded in the T-RGB and AMOLED firmware images,
checked against each package's own licence file in this build (2026-11-23). Licence texts are in
`docs/licenses/`. **No GPL code is linked** (the LilyGO `Arduino_GFX` CO5300 driver and
`Arduino_DriveBus` are GPL-3.0 and are *not* used; the display and charger drivers are our own).
This is an engineering inventory, not legal advice.

| Component | Version | Licence | How used | Text |
|---|---|---|---|---|
| xbloom-xscreen (`src/`, `lib/hal`, `lib/xbloom_proto`, `lib/xbloom_cloud`) | repository | MIT | our code | `LICENSE` |
| Arduino-ESP32 core (`framework-arduinoespressif32`) | 3.20014.231204 (2.0.14), ESP-IDF 4.4.6 | LGPL-2.1-or-later (core; per its `package.json`); IDF parts Apache-2.0 / BSD / MIT (mbedTLS Apache-2.0, lwIP BSD, FreeRTOS MIT) | framework, linked | upstream |
| Espressif RGB LCD driver | ESP-IDF [v4.4.6](https://github.com/espressif/esp-idf/blob/v4.4.6/components/esp_lcd/src/esp_lcd_rgb_panel.c), FIFO-preserving VSYNC restart from [v5.1.6](https://github.com/espressif/esp-idf/blob/v5.1.6/components/esp_lcd/src/esp_lcd_panel_rgb.c) | Apache-2.0 (© Espressif Systems (Shanghai) CO LTD) | adapted in `lib/hal/src/esp_lcd_rgb_panel_xb.c`, T-RGB only | `docs/licenses/ESP-IDF-Apache-2.0.txt` |
| LVGL | 8.3.11 | MIT (`LICENCE.txt`) | registry | `docs/licenses/LVGL-MIT.txt` |
| NimBLE-Arduino | 1.4.3 | Apache-2.0 (`LICENSE`; the package ships no NOTICE file) | registry | `docs/licenses/NimBLE-Arduino-Apache-2.0.txt` |
| ArduinoJson | 7.2.1 | MIT (`LICENSE.txt`) | registry | `docs/licenses/ArduinoJson-MIT.txt` |
| SensorLib snapshot 20240907 (reports 0.2.0) | vendored, unmodified | MIT (© 2022 lewis he) | `lib/SensorLib` (CST8xx, FT6X36 and GT911 touch on T-RGB, CST92xx touch and PCF8563 on AMOLED) | `lib/SensorLib/LICENSE` |
| `boards/esp32s3_flash_16MB.json`, pin numbers, panel register values | — | MIT (© 2025 Xinyuan-LilyGO) / facts | copied / observed | `docs/licenses/LilyGO-MIT.txt` |
| LilyGO T-RGB | `359c03f` (2025-06-26) | MIT (© 2024 Xinyuan-LilyGO, author Lewis He) | `src/RGBPanelInit.h` register tables for 2.1", 2.1" V2 and 2.8" reformatted in `lib/hal/src/st7701_init.h`. Board pin and power facts from `src/utilities.h` and `schematic/T-RGB.pdf`. RGB timing, bit order, bring-up sequence and backlight behaviour from `src/LilyGo_RGBPanel.cpp`. | `docs/licenses/LilyGO-T-RGB-MIT.txt` |
| xbloom-ble (protocol knowledge, translated builders, test vectors, RSA public key, sample recipes) | ref `cfa29da` | MIT (© 2026 Janczykkkko) | translated to C++ | `docs/licenses/xbloom-ble-MIT.txt` |
| XBRW++ design-system values (colour hex tokens, type scale ideas) | ref `3519751` | MIT for Jesper Hessius's contributions only | values re-implemented in `src/ui/theme.*`; **no `library/` source translated** | `docs/licenses/XBRW-design-system-MIT.txt` |
| Doto font subsets (20/32/72 px) | upstream via XBRW assets | SIL OFL 1.1 (© 2024 The Doto Project Authors) | converted with lv_font_conv 1.5.2, `src/ui/fonts/` | `docs/licenses/Doto-OFL.txt` |
| Pretendard Korean subsets (SemiBold 20 px: all 11,172 syllables; Bold 28 px: KS X 1001 2,350) | github.com/orioncactus/pretendard release | SIL OFL 1.1 (© 2021 Kil Hyung-jin, Reserved Font Name Pretendard) | converted with lv_font_conv 1.5.2 (`tools/gen_fonts.sh`), glyph pixels written in decimal, `src/ui/fonts/xb_font_kr_*.c` | `src/ui/fonts/Pretendard-OFL.txt`, `docs/licenses/Pretendard-OFL.txt` |
| Montserrat (LVGL built-in 14/20/28/48) | with LVGL | SIL OFL 1.1 (© 2011 The Montserrat Project Authors) | embedded | `docs/licenses/Montserrat-OFL.txt` |
| Mozilla CA certificate store | 2026-11-05 | MPL-2.0 | `data/x509_crt_bundle.b64` | see `data/README.md` |

The local reference checkouts under refs/ are excluded. The build and tests use committed sources and fixtures. The optional font and vector regeneration tools take upstream inputs.

Not used / not shipped: xBloom logos, wordmarks, app icon, machine images or app screenshots; the
XBRW++ name, icon and brand magenta; any XBRW `library/` code; the LilyGO examples' lvgl 8.3.5.
