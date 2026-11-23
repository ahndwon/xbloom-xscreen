# Build lock (PlatformIO has no lock file)

Recorded 2026-11-23 from `pio pkg list -e tdisplay_amoled_175` and `pio run`, PlatformIO Core 6.2.0.

```
Platform espressif32 @ 6.5.0 (required: platformio/espressif32 @ 6.5.0)
├── framework-arduinoespressif32 @ 3.20014.231204 (required: platformio/framework-arduinoespressif32 @ ~3.20014.0)
├── tool-esptoolpy @ 1.40501.0 (required: platformio/tool-esptoolpy @ ~1.40501.0)
├── toolchain-riscv32-esp @ 8.4.0+2021r2-patch5
└── toolchain-xtensa-esp32s3 @ 8.4.0+2021r2-patch5

Libraries
├── ArduinoJson @ 7.2.1 (required: bblanchon/ArduinoJson @ 7.2.1)
├── NimBLE-Arduino @ 1.4.3 (required: h2zero/NimBLE-Arduino @ 1.4.3)
└── lvgl @ 8.3.11 (required: lvgl/lvgl @ 8.3.11)
Vendored: lib/SensorLib (snapshot 20240907, reports 0.2.0)
Test framework: Unity 2.6.1 (installed by PlatformIO, ^2.6.1 — not pinned by us)
```

| Item | Value |
|---|---|
| Image (`env:tdisplay_amoled_175`) | 1,592,045 B of the 6,553,600 B app slot (24.3 %) |
| Static RAM (.data + .bss) | 62,264 B of 327,680 B (19.0 %) |
| Partition table | Arduino `default_16MB.csv`: nvs 20 KB, otadata 8 KB, app0 6.25 MB, app1 6.25 MB, spiffs (LittleFS) ~3.4 MB, coredump 64 KB |
| Native host compiler used here | the build machine had no system `g++`; tests ran with `zig c++` 0.17.1 (clang) behind a `g++` wrapper on `PATH`. Any GCC/Clang with C++17 works. |

M0 build-gate status: (1) bare `pio run` builds the board image — **done**; (2) delete `.pio`, rebuild,
same versions — **done** (clean rebuild, same resolution); (3) offline rebuild with a warm cache —
**not verified** (no way to cut the network in this environment); (4) one image links LVGL + NimBLE
central + Wi-Fi + `WiFiClientSecure` with the embedded CA bundle + `mbedtls_pk_encrypt` + LittleFS —
**done**; (5) `pio test -e native` separately — **green, 102 cases**; (6) this file — **done**.
