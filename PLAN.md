# xbloom-screen — Implementation Plan

Firmware + UI for the LilyGO T-RGB 2.1" (round 480×480) and T-Display-S3 AMOLED 1.75" (466×466) that logs in to the
user's xBloom account, lists their recipes, loads one onto an xBloom Studio over BLE (the user
approves on the machine), and shows machine status and live brew progress.

> **Changelog**
>
> **Revision 2.2 — board port to T-RGB 2.1** (2026-11-23). The default env is `t_rgb_21`, with
> `t_rgb_21_rev2` for the V2 panel and `tdisplay_amoled_175` for the original target. The T-RGB HAL
> checks expander power enable, initializes ST7701S and streams RGB565 from PSRAM, with 46,080 B
> reserved for LVGL draw buffers in internal SRAM when available. Touch is detected at boot and the UI
> derives its round geometry from the panel size. T-RGB uses SNTP for cold-boot time. See README for the
> T-RGB pin map, bandwidth limits and hardware checklist. The original AMOLED design is detailed below.
>
> **Implementation notes, revision 2.1** (2026-11-23, implementing engineer) — what the code does where
> it differs from or settles revision 2. Owner's-proxy decisions: **Q5** bypass recipes are **blocked
> (view-only, "BYPASS: VIEW ONLY")** by default; the acknowledgement path exists behind
> `XB_ALLOW_BYPASS_ACK`, which is **0**. **Q8** personal use; the **MIT path was taken** — own CO5300
> driver (`lib/hal/src/co5300.*`, ESP-IDF `spi_master`) and own SY6970 code; no GPL file is linked
> (the GPL fallback was *not* needed at build level; the driver is still unqualified on hardware).
>
> - Fail-closed readings made explicit as compile-time switches: centre pours unsendable until R14 is
>   qualified - now sendable (`XB_CENTER_POUR_QUALIFIED=1`, R14 resolved in XS-4). The vessel gate (`XB_QUALIFIED_CUP_MASK`, R4) now admits
>   every coffee cup (0–3): cupType is not on the BLE wire and XBRW sends the same frames for all of
>   them (XBRW `library/Recipe.ts` CUP_TYPE, `Machine.ts` brewOnce).
> - §6 portal: Arduino-ESP32 2.0.14's `WebServer` has no raw-body handler, so credentials are posted as a
>   multipart blob and read through the upload callback into a fixed, wiped buffer (no `String` copy by
>   our code). The page is embedded uncompressed (no gzip / `embed_html.py`). The STA web-setup PIN is
>   sent per request (`X-PIN`), not as an IP-bound cookie.
> - §6 keyboard: SSID is typed, there is no scan roller. §7 list: a SYNC pill at the top of the list
>   instead of pull-past-top; at most 60 cards are built per visit.
> - §3: Machine task stack 8 KB (6 KB planned); display bounce buffer is 2 × 8 KB halves, pipelined.
>   QSPI clock 40 MHz by default (`XB_QSPI_HZ`), unqualified.
> - §9: `THIRD_PARTY.md` written from the packages' licence files, not generated from a link map; no CI
>   configuration — the forbidden-opcode / single-`writeValue` check runs as a PlatformIO pre-build
>   script on the board env. Unity is installed by PlatformIO (`^2.6.1`), not pinned by us.
> - Nothing here has run on hardware; see README "What is untested on hardware".
>
> **Revision 2** (2026-11-23) — response to `REVIEW.md` (18 findings: 15 accepted, 3 partially accepted,
> none rejected; per-finding table at the end of `REVIEW.md`). What changed:
>
> - **Remote start is gone.** The product never sends commit `8002` (`0x1F42`), nor pause/resume
>   (`40518`/`40524`). No builder, queue message, setting, screen or milestone for them; a single BLE
>   writer enforces a state-gated opcode allowlist (§0, §4.3, §4.5).
> - **Build made reproducible** and probe-compiled in the planning environment: board env is the default,
>   gnu++17 on the board env, LittleFS line fixed, exact pins, SensorLib vendored (the registry 0.2.0
>   lacks `TouchDrvCST92xx`), no Arduino_GFX / Arduino_DriveBus (§2).
> - **Display/power drivers are our own** (CO5300 over ESP-IDF `spi_master`, SY6970 by register), which
>   removes the two GPL-3.0 LilyGO files from the link (§2, "Licensing").
> - **Load is fail-closed:** starts only from observed idle, no automatic replay, ambiguous outcomes
>   reconcile passively (§4.5). RX path resized for the negotiated MTU with no dropped control frames (§3, §4.1).
> - **Recipe import corrected:** grinder-off semantics (missing flag, sentinel 81), unknown pour pattern,
>   pour-count/ratio overflow, Original-model recipes view-only, bypass never sent silently (§4.4, §5.4).
> - **Mode decode** (ASCII at 51–58), **cancel semantics** (requested vs confirmed), progress honesty
>   (grams, gaps, `0x0C` by phase) (§4.6–4.8).
> - **Credentials:** no password in any image, no credential routes over LAN HTTP, explicit wipe rules (§5.5, §6).
> - **Cloud:** no automatic envelope fallbacks, error taxonomy, per-partition rules, atomic cache (§5).
> - **Heap/coexistence:** budget table with acceptance thresholds, radio arbiter, soak moved to M2–M3 (§3, §10).
>
> Revision 1 — initial plan + design references.

Sources of truth (paths relative to `refs/`, which is gitignored):

| Tag | Path | Used for |
|---|---|---|
| **[BLE-py]** | `xbloom-ble/xbloom_ble/{protocol,client,recipe,telemetry,cloud}.py`, `README.md`, `docs/REVERSE-ENGINEERING.md`, `tests/` | Framing, load sequence, timings, telemetry, cloud client, test vectors |
| **[XBRW]** | `XBRW/docs/machine-integration/{ble-protocol,cloud-api}.md`, `library/machine/{protocol,commands,Machine}.ts`, `library/cloud/*.ts`, `library/XBloomRecipe.ts`, `constants/machine.ts` | Full command/event table, hardware-verified corrections, live-verified cloud behaviour, `recipeVo` mapping |
| **[LILYGO]** | `lilygo-amoled/libraries/Mylibrary/pin_config.h`, `platformio.ini`, `examples/{Original_Test,lvgl_benchmark}`, `libraries/*` | Pins, panel/touch drivers, toolchain versions |

Where [BLE-py] and [XBRW] disagree, this plan says which one wins and why (§4.9, §5.3–5.5).

**"Port of" has two meanings.** [BLE-py] is MIT (`xbloom-ble/LICENSE`): its code may be translated to C++
with the notice kept. [XBRW] `library/` is *not* reliably licensed (`XBRW/NOTICE`: code descending from the
upstream forks is "unlicensed … all rights reserved"), so every "[XBRW] `symbol`" reference below names a
**behaviour reference only**: we implement from the documented formats (`docs/machine-integration/*.md`),
wire captures and our own fixtures, and do not translate its source (see "Licensing").

---

## 0. Non-negotiable safety invariant

**The product never starts a brew. Brewing starts only when the user presses the control on the machine.**
This is stricter than `xbloom-ble/CLAUDE.md` (which allows an explicit opt-in `start()`): here the
capability does not exist at all.

- **Never sent, by any build of the product:** commit `8002` (`42 1F`) — on the traced machine it goes
  straight to grinding in both Easy and Pro ([XBRW] ble-protocol.md, "Observed on hardware 2026-09-01");
  `40518` (`46 9E`, which [BLE-py] calls "start" and hardware shows is Pause); resume `40524` (`4C 9E`,
  restarts water flow). Also never: FreeSolo `8019/8021/4506`, grinder `3500`, brewer-enter `8007`, slot/mode writes.
- **No code path exists for them.** `lib/xbloom_proto` has no builder for these codes; there is no
  `Commit`/`Pause`/`Resume` queue message, no setting, no UI gesture, no milestone. `Machine::commitBrew()`
  from revision 1 is deleted.
- **One writer, one allowlist.** Every outbound byte goes through `BleLink::write(const Frame&)` — the only
  call site of NimBLE `writeValue`. It rejects (and logs + counts) any frame whose 16-bit code is not in

  | Code | Allowed when (observed machine state / FSM) |
  |---|---|
  | `8100` handshake, `40521` info request | link up, FSM not in `Armed…Brewing` |
  | `8022` status / back-to-home | session start from idle; after a cancel. **Never** in `Armed…Brewing` |
  | `8102`, `8104`, `8001`/`8004` (staging) | load FSM only, entered from a **fresh observed idle** (`0x01`/`0x41`) |
  | `40519` cancel | `Armed`, `AwaitingConfirm`, brewing phases; user-initiated only |

  The table is a `constexpr` array; a `static_assert` and a native test prove `0x1F42`, `0x9E46`, `0x9E4C`
  are absent, and a CI grep fails the build if those literals (or decimal `8002/40518/40524`) appear under
  `src/` or `lib/` anywhere except the single header `lib/xbloom_proto/forbidden_codes.h` that the
  `static_assert` and the negative test include.
- **Loading only arms** (state `0x1F`). `buildLoadFrames()` emits exactly `A4, A6, A8, 41|44`
  (port of [BLE-py] `test_load_frames_are_load_only`, `test_load_frames_opcode_order`).
- After the blob is sent we **observe passively**; nothing is written until the user cancels or the brew ends.
- **M3 gate (hardware):** with an outbound-write log enabled, a staged recipe stays inert for 10 min
  unattended across UI navigation, sync attempt, BLE drop/reconnect and device reset; it then brews from a
  physical press. The log must contain no code outside the allowlist.

---

## 1. Board identification and pin map

**Board:** LilyGO *T-Display-S3-AMOLED-1.43-1.75 V1.0*, 1.75" variant, panel module
**H0175Y003AM** = **CO5300** QSPI AMOLED 466×466 + **CST9217** touch.
MCU ESP32-S3R8, 16 MB QIO flash, 8 MB octal PSRAM ([LILYGO] `README.md` "PurchaseLink", `platformio.ini`
`memory_type = qio_opi`, `boards/esp32s3_flash_16MB.json`).

Pin map — `libraries/Mylibrary/pin_config.h` (Arduino flavour, has `#define H0175Y003AM` active):

| Function | GPIO | Notes |
|---|---|---|
| LCD QSPI SDIO0/1/2/3 | 11 / 13 / 14 / 15 | example: `Arduino_ESP32QSPI(CS, SCK, D0..D3)`; ours: `spi_bus_config_t.data0..3_io_num` |
| LCD SCLK / CS / RST | 12 / 10 / 17 | |
| **LCD_EN** | **16** | Must be driven HIGH before `gfx->begin()` (`Original_Test.ino:1155`) |
| I2C SDA / SCL | 7 / 6 | Shared: CST9217 (0x5A), SY6970 charger, PCF8563 RTC |
| TP_INT | 9 | FALLING; shared with `PCF8563_INT` (also 9) |
| Battery ADC | 4 | |
| SD CS/MOSI/MISO/SCLK | 38 / 39 / 40 / 41 | not used |
| BOOT button | 0 | Not in `pin_config.h`; `Deep_Sleep_Wake_Up_H0175Y003AM.ino:14` uses `GPIO_NUM_0`. Only user button (+ hardware RST) |

Panel parameters (facts taken from `Original_Test.ino:61-64`, `Lvgl_benchmark.ino:29-31` and
`information/CO5300_V0.01.pdf`; the example's `Arduino_CO5300` class itself is **not** used — §2):
466×466, rotation 0, **column RAM offset 6**, row offset 0, RGB565 (`3A=55`), QSPI single-line command
prefix `0x02` / quad pixel prefix `0x32`, sleep-out `11` + 120 ms, `FE 00`, `C4 80` (SPI mode ctl),
`53 20`, display-on `29`, brightness = register `51` (0–255).

Touch (from `Original_Test.ino:1200-1216`, `Lvgl_benchmark.ino:55-70`): `TouchDrvCST92xx`
(SensorLib), `jumpCheck()`, `setPins(-1, TP_INT)`, `begin(Wire, 0x5A, 7, 6)`. The example flips both
axes as `466 - raw`, which maps raw 0 to **466 (off-panel)**. We use `465 - raw` and clamp to 0…465;
M0 confirms origin/range by drawing the reported point, and checks release events and wake on the
shared IRQ (GPIO 9 is also `PCF8563_INT`: the RTC alarm/timer interrupt stays disabled).

Ambiguities to resolve in M0 (hardware smoke test):

1. **1.43" vs 1.75"**: same PCB, three panel options in `pin_config.h` — `DO0143FAT01` (SH8601+FT3168),
   `DO0143FMST10` (CO5300+FT3168), `H0175Y003AM` (CO5300+CST9217). The repo README "Module"
   section still describes only the 1.43"/SH8601/FT3168. We build for H0175Y003AM only; panel
   choice is one `-D XB_PANEL_H0175Y003AM` flag so a 1.43" build is a small later addition.
2. LilyGO also sells a similarly named 1.75" board in the *LilyGo-AMOLED-Series* family whose
   pinout is not in refs. The user's stated SDA7/SCL6 matches this repo; confirm by silk/label.
3. `components/private_library/pin_config.h` (ESP-IDF flavour) says `LCD_WIDTH 473 / LCD_HEIGHT 467`; the Arduino
   flavour uses 466×466 + offset 6 — we follow the Arduino examples. (README lists SD CS = IO4 vs 38 in `pin_config.h`; SD unused.)
4. CO5300 needs even-aligned flush windows. The example's `my_rounder_cb` *shrinks* odd areas
   (can drop pixels); we use the expanding form `x1 &= ~1; y1 &= ~1; x2 |= 1; y2 |= 1` (466 is even, so
   this never leaves the panel). M0 tests single-pixel flushes at all four edges and the centre.
5. SY6970: without a battery the output is unstable unless the **battery channel (BATFET) is disabled**
   (README "Charging chip") — that is `REG09` bit 5 `BATFET_DIS` (the DriveBus header's commented-out
   `REG09 = 0b01100100` line), *not* "disable charging". Power init runs **before the radios start**:
   watchdog off, ADC on (as `Original_Test.ino:1158-1198`), and `BATFET_DIS` set when the "no battery"
   option is on (build default from Q1; also a setting). M0 reads the register back and cold-boots on USB
   without a battery 10×.

---

## 2. Toolchain

Platform/core match what the [LILYGO] examples are proven on. **Probe-built in the planning environment**
(PlatformIO Core 6.2.0, throwaway skeleton outside the repo: the ini below + a `main.cpp` touching LVGL,
NimBLE, `WiFiClientSecure`, `mbedtls_pk_encrypt`, ArduinoJson 7, `TouchDrvCST92xx`, `spi_master`, LittleFS and
C++17 `<optional>`): **`pio run` SUCCESS**, resolving `framework-arduinoespressif32 3.20014.231204 (2.0.14)`,
`toolchain-xtensa-esp32s3 8.4.0+2021r2-patch5`, `tool-esptoolpy 1.40501.0`, lvgl 8.3.11, NimBLE-Arduino
1.4.3, ArduinoJson 7.2.1; image 856,957 B of the 6,553,600 B app slot, static RAM 84,468 B. That proves the
pins resolve and link together — not the firmware, which does not exist yet. Two things the probe found:
the machine-wide platform is `espressif32 8.0.0` (so the `@ 6.5.0` pin is load-bearing), and **registry
`lewisxhe/SensorLib @ 0.2.0` has no `TouchDrvCST92xx.h`** — the LilyGO snapshot carries the same version
number with different contents, so it must be vendored.

| Item | Choice | Why |
|---|---|---|
| Build | PlatformIO, `framework = arduino` | requested |
| Platform | **`espressif32 @ 6.5.0`** (Arduino-ESP32 **2.0.14**, IDF 4.4.6) | Exactly [LILYGO] `platformio.ini` / README "espressif32-v6.5.0, esp32_v2.0.14" |
| Board | custom `boards/esp32s3_flash_16MB.json` copied from refs | qio flash + `memory_type = qio_opi` |
| Display | **Own driver `lib/hal/co5300`** (~250 lines) on ESP-IDF `driver/spi_master.h` (Apache-2.0, in the core). No Arduino_GFX | LVGL does all drawing; the panel needs only init, `2A/2B/2C` window + pixel push, brightness `51`, sleep `10/11`. LilyGO's `Arduino_CO5300.cpp` is marked **GPL 3.0** — see "Licensing". Written from the CO5300 datasheet; the example is consulted for register *values* only |
| Power | **Own `lib/hal/sy6970`** (raw `Wire` register writes: watchdog, ADC, `BATFET_DIS`, status read). No Arduino_DriveBus | DriveBus is GPL-3.0 (`libraries/Arduino_DriveBus/LICENSE`); we need six register writes (SY6970 datasheet in `information/AN_SY6970.pdf`) |
| Touch + RTC | **SensorLib snapshot `SensorLib-20240907` (reports 0.2.0, MIT), vendored** into `lib/SensorLib` with its `LICENSE`: `TouchDrvCST92xx`, `SensorPCF8563` | Registry 0.2.0 lacks the CST92xx driver (probe result). Unmodified copy; source path + date recorded in `lib/SensorLib/VENDORED.md` |
| UI | **LVGL 8.3.11** (registry, exact pin) | Examples use 8.3.5 (`lv_disp_drv_t` API); 8.3.11 is the last 8.3 bugfix. LVGL 9.2.2 is only used by the ESP-IDF example — rejected to keep the proven flush/indev shape |
| BLE | **NimBLE-Arduino 1.4.3** (registry, exact pin) | Central role, write-without-response, low RAM; compiles with core 2.0.14 (probe). 2.x API differs; do not float |
| JSON | **ArduinoJson 7.2.1** (registry, exact pin) | Stream + filter parsing of large `recipeVo` lists, PSRAM allocator |
| C++ dialect | **gnu++17 on the board env** (`build_unflags = -std=gnu++11`, `build_flags = -std=gnu++17`) and on native | Core 2.0.14 defaults to gnu++11; `lib/xbloom_proto` is C++17 and must compile identically on both. GCC 8.4 accepted it in the probe |
| HTTPS | `WiFiClientSecure` + `HTTPClient` (core) | CA bundle via `setCACertBundle(rootca_crt_bundle_start)`: `data/x509_crt_bundle.bin` is **committed**, generated by `tools/gen_ca_bundle.sh` (IDF `gen_crt_bundle.py` over a pinned Mozilla `cacert.pem`; input date + SHA-256 recorded in `data/README.md`), embedded with `board_build.embed_files`, declared as `extern const uint8_t rootca_crt_bundle_start[] asm("_binary_data_x509_crt_bundle_bin_start");` |
| RSA | mbedTLS from the core: `mbedtls_pk_parse_public_key` + **`mbedtls_pk_encrypt`** | `pk_encrypt` signature is identical in mbedTLS 2.x and 3.x (unlike `mbedtls_rsa_pkcs1_encrypt`), so a later core bump does not break it |
| Config / storage | `Preferences` (NVS); LittleFS on the data partition of `default_16MB.csv` | Wi-Fi, token, machine MAC, settings; recipe cache |
| Portal / tests | core `WebServer` + `DNSServer` + `ESPmDNS`; `[env:native]` + Unity | No extra dependencies; protocol/mapping tests on the host |

`platformio.ini` (the lines marked ✔ are exactly what the probe built):

```ini
[platformio]
default_envs = tdisplay_amoled_175            ; bare `pio run` builds the board, never native
boards_dir = boards

[env:tdisplay_amoled_175]
platform = platformio/espressif32 @ 6.5.0     ; ✔ exact
board = esp32s3_flash_16MB                    ; ✔ boards/esp32s3_flash_16MB.json, copied from refs
framework = arduino
board_build.arduino.memory_type = qio_opi     ; ✔
board_build.partitions = default_16MB.csv     ; ✔ 2 × 6.25 MB app + ~3.4 MB data
board_build.filesystem = littlefs             ; ✔ on its own line
board_build.embed_files = data/x509_crt_bundle.bin
build_unflags = -std=gnu++11                  ; ✔
build_flags =
  -std=gnu++17                                ; ✔
  -D BOARD_HAS_PSRAM -D ARDUINO_USB_MODE=1 -D ARDUINO_USB_CDC_ON_BOOT=1   ; ✔
  -D CORE_DEBUG_LEVEL=0                       ; release: no core/HTTP debug logging (§6)
  -D XB_PANEL_H0175Y003AM
  -D LV_CONF_INCLUDE_SIMPLE -I include        ; include/lv_conf.h
  -D CONFIG_BT_NIMBLE_ROLE_PERIPHERAL_DISABLED -D CONFIG_BT_NIMBLE_ROLE_BROADCASTER_DISABLED
  -D CONFIG_BT_NIMBLE_MAX_CONNECTIONS=1
lib_deps =
  lvgl/lvgl @ 8.3.11                          ; ✔ exact (no ^ or ~ anywhere)
  h2zero/NimBLE-Arduino @ 1.4.3               ; ✔
  bblanchon/ArduinoJson @ 7.2.1               ; ✔
lib_ldf_mode = chain                          ; lib/SensorLib, lib/hal, lib/xbloom_* found in lib/
test_ignore = test_native_*

[env:native]                                  ; only via `pio test -e native`
platform = native
build_flags = -std=gnu++17 -D XB_NATIVE
lib_deps = bblanchon/ArduinoJson @ 7.2.1
lib_ignore = SensorLib, hal
test_filter = test_native_*
```

**Vendored vs registry (decision).** Vendored in `lib/`: SensorLib snapshot (not obtainable from the
registry) and our own code. Registry with exact pins: LVGL, NimBLE-Arduino, ArduinoJson — large,
unmodified, immutable per version. Not used at all: Arduino_GFX, Arduino_DriveBus, the examples' lvgl-8.3.5.
PlatformIO has no lock file, so `docs/build-lock.md` records the output of `pio pkg list` (platform,
framework, toolchain, libs), image size and the partition table for each tagged build; CI diffs it.

**M0 build gate** (replaces "toolchain check"): (1) clean clone → `pio run` with no `-e` builds the board
image; (2) delete `.pio`, repeat → identical resolved versions; (3) with the network disabled and the
package cache warm, `pio run` still builds; (4) the M0 image links LVGL 8.3.11 + NimBLE (central) +
Wi-Fi + `WiFiClientSecure` with the embedded CA bundle + `mbedtls_pk_encrypt` + LittleFS in one binary;
(5) `pio test -e native` is a separate invocation and is green; (6) `docs/build-lock.md` committed.
Still unverified until M0: the NimBLE role-disable flags, the CA-bundle symbol, `LV_CONF_INCLUDE_SIMPLE`
with our `lv_conf.h` (the probe used `LV_CONF_SKIP`), and anything on real hardware.

`include/lv_conf.h` (start from `refs/lilygo-amoled/libraries/lvgl-8.3.5/lv_conf.h`): depth 16,
`LV_COLOR_16_SWAP 1` (LVGL renders big-endian RGB565, so our flush sends bytes as-is — no per-pixel
repack; verify colour order in M0), `LV_MEM_CUSTOM 1` → `ps_malloc/free`,
`LV_TICK_CUSTOM 1` (`millis()`), enable `LV_USE_ARC, ROLLER, KEYBOARD, TEXTAREA, QRCODE, MSGBOX, SPINNER`,
fonts Montserrat 20/28/48 built-in + converted Doto 20/32/72 subsets (see "Design references")
(+ a subset CJK font later for Korean recipe names, §11 Q7).

---

## 3. Architecture and concurrency

Tasks: **UI** (core 1, prio 2, 12 k stack; LVGL + touch), **Machine** (core 1, prio 3, 6 k; session FSM, pacing,
brew tracker), **Net** (core 0, prio 1, 16 k for TLS; Wi-Fi, portal, cloud, recipe store), plus the NimBLE host task (core 0).

- **LVGL thread-safety rule:** only the UI task touches LVGL. No LVGL mutex. Everything else
  communicates by value through FreeRTOS queues:
  - `machineCmdQ` (UI→Machine): `Connect, Disconnect, LoadRecipe{RecipeId}, Cancel, RefreshInfo, Forget`.
    There is no start/commit/pause/resume message (§0).
  - `netCmdQ` (UI/portal→Net): `WifiConnect, StartPortal, StopPortal, Login, SyncRecipes, AbortSync, ImportShare{id}, Logout`.
    `Login` carries **no credentials**: they sit in the single `CredentialSlot` (§6), never in a queue item.
  - `appEventQ` (→UI): discrete events (`LoadArmed, LoadFailed{reason}, BrewStage{i}, BrewDone, SyncDone{n}, LoginFailed{kind}, …`).
  - `machineSnapshotQ` (length 1, `xQueueOverwrite`): POD `MachineSnapshot` ≤10 Hz (link state,
    machine state, water g, cup g, pour index, elapsed ms, info fields). UI polls it in an `lv_timer` (100 ms).
- **NimBLE callbacks** (notify, disconnect) run in the NimBLE host task: they only copy the notification
  into `bleRx`, a FreeRTOS **message buffer** (variable-length records, one writer / one reader), 4096 B
  — no parsing, no LVGL, no blocking (`xMessageBufferSend(…, 0)`).
  - A record is one notification value, length `≤ negotiated MTU − 3` (max 514 at MTU 517); the copy is
    bounded by that, and the Machine task's reassembly buffer is 517 B. Revision 1's fixed 256-byte slot
    could not hold a full-MTU notification.
  - Sizing: observed traffic is ≤ ~30 notifications/s of 16–32 B plus rare 75 B info frames, i.e. < 1.5 KB/s
    including the 4-byte record headers → ≥ 2.5 s of Machine-task stall before overflow. The Machine task
    (prio 3) blocks on the buffer, so normal backlog is one or two records.
  - **Nothing is dropped selectively.** There is no drop-oldest: a control frame (state, pour start, done)
    must never be evicted to make room for a weight. If a send fails the *new* record is lost, `rxOverflow`
    is incremented, and the Machine task marks machine state **Unknown** and the tracker "gap" (§4.7) until
    fresh state arrives. Weights are coalesced only *after* decoding, when the ≤10 Hz snapshot is published.
  - Exercised natively and on the bench: MTU 23, packed frames, corrupt `LEN`, saturated buffer (§9).
- **Recipes** are owned by `RecipeStore` (Net task writes on sync; UI/Machine read). Access via a
  mutex-guarded copy-out API (`bool get(id, Recipe&)`, `list(page)`); `Recipe` is a fixed-size POD
  (≤12 pours; a longer recipe is rejected, never truncated — §4.4) so copies are cheap and no pointers cross tasks.
- **Memory budget.** Numbers are planning estimates until measured; the *thresholds* are the acceptance criteria.

  | Consumer | Where | Size | Note |
  |---|---|---|---|
  | LVGL draw buffers, 2 × 466×116 RGB565 | PSRAM | 2 × 108,112 = **216,224 B** | partial refresh (`full_refresh = 0`, unlike the example) |
  | LVGL heap (`LV_MEM_CUSTOM`) | PSRAM | ≤ 1 MB expected | fonts are in flash |
  | ArduinoJson docs, HTTP body, recipe cache image | PSRAM | ≤ 512 KB | one page (100 rows) at a time, filtered |
  | Display bounce buffer (DMA) | **internal**, `MALLOC_CAP_DMA` | **16,384 B**, allocated once at boot | our driver copies PSRAM→bounce in 8 KB-pixel chunks; the LilyGO bus instead holds three static buffers (`_buffer[8192]`, `_buffer16`, `_buffer32`, `Arduino_ESP32QSPI.h:60-62`) |
  | Task stacks UI 12 k + Machine 6 k + Net 16 k | internal | 34 KB | high-water marks logged |
  | `bleRx` + queues | internal | ~6 KB | |
  | NimBLE host + controller, 1 connection | internal | ~35–60 KB (estimate) | |
  | Wi-Fi STA + lwIP | internal | ~50–70 KB (estimate) | AP+STA more |
  | TLS session (mbedTLS) | internal and/or PSRAM | ~35–45 KB peak (estimate) | whether the core's mbedTLS allocates from PSRAM is **measured, not assumed** |

  Fallback if PSRAM-sourced flushes are too slow: two internal 466×40 buffers (74,560 B total, the
  benchmark's configuration, `Lvgl_benchmark.ino:101-102`) — only if the thresholds below still hold.

  **Acceptance thresholds** (logged every 5 s in bench builds; gate M2, M3, M6 and the soak):
  internal free heap never below **40 KB**; largest free internal block never below **16 KB**
  (`heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)`), DMA-capable largest block ≥ 8 KB;
  every task stack high-water ≥ 25 % free; `rxOverflow == 0`; no BLE disconnect attributable to Wi-Fi;
  list-scroll frame time ≤ 33 ms with BLE connected. Measured in the worst combination: BLE connected with
  10 Hz notifications + TLS handshake + paged list parse + full-screen redraw, and SoftAP portal + BLE.
  **Allocation failure policy:** every `heap_caps_malloc` is checked; a failed TLS/JSON allocation aborts the
  sync with "out of memory", keeps the cache, turns Wi-Fi off; a failed allocation never touches the Machine task.
- **Radio arbiter** (single 2.4 GHz radio, software TDM on ESP32-S3). One owner object, `RadioArbiter`,
  with states `Idle | NetBusy | MachineBusy`, taken by *both* sides before they start:
  - Wi-Fi is **on only when needed** (sync, login, portal); afterwards `WiFi.disconnect(true); WiFi.mode(WIFI_OFF)`.
  - **Load vs network, both directions.** `LoadRecipe` while `NetBusy` is not started: the UI offers
    "stop sync and send"; the Net task closes the socket, turns Wi-Fi off, releases the arbiter, *then* the
    load begins from a fresh idle observation. `SyncRecipes`/`Login`/`ImportShare` while `MachineBusy`
    (`Loading…Brewing`) are refused with "busy brewing".
  - **Machine-side start during a sync** (a brew started from the dial): on the first non-idle state the Machine task posts
    `AbortSync`; Net aborts at once, discards the partial walk (previous cache stays), Wi-Fi off.
  - BLE scan is not started during a TLS handshake. STA uses modem sleep (`WiFi.setSleep(true)`).
    SoftAP portal + BLE connection is allowed only while the machine is idle; loads are disabled while the portal is up.
  - **Recovery:** BLE drop → reconnect with backoff, state Unknown until re-read; Wi-Fi failure → cache;
    either failing three times in a row → radio stack restart (`WiFi.mode(WIFI_OFF)` / `NimBLEDevice::deinit`), never a silent reboot mid-brew.
  - The combined soak that proves this is in **M2 (link + Wi-Fi) and M3**, not M7.
- **Power/burn-in:** dark theme, dim to 30% after 30 s idle, display off after 5 min (wake on
  touch INT/BOOT), never sleep during a brew. Light-sleep deferred (see `Light_Sleep_Wake_Up_H0175Y003AM`).

---

## 4. BLE protocol port (C++ `lib/xbloom_proto`, no Arduino dependencies)

### 4.1 GATT and link rules

| Item | Value | Source |
|---|---|---|
| Service | `0000e0ff-3c17-d293-8e48-14fe2e4da212` | `client.py SERVICE_UUID` |
| Command char | `0000ffe1-0000-1000-8000-00805f9b34fb` — **write-without-response only** (Write Request is rejected) | `client.py CHAR_COMMAND`, README "GATT" |
| Status char | `0000ffe2-…` notify | `CHAR_STATUS` |
| Aux char | `0000ffe3-…` read/write/notify, content unknown — subscribe only in debug builds | `CHAR_AUX`, [XBRW] ble-protocol §C |
| Discovery | adv name starts with `XBLOOM` **or** advertises the service UUID | `client.py scan()` |
| Bonding | none. One central at a time — the phone app must be closed | [XBRW] §D |
| Keepalive | none; but the **session goes stale** (commands silently ignored minutes after `A4`) → re-send `A4` before every operation. `A4` makes the machine beep, so never on a timer | [XBRW] §C "session goes stale" |

NimBLE specifics: `NimBLEDevice::setMTU(517)` before connect; the **negotiated** MTU is logged and
drives every size check. `writeValue(data, len, /*response=*/false)` only inside `BleLink::write` (§0).

| Direction | Largest frame | Rule |
|---|---|---|
| Out | handshake 20 B, `A6` 24 B, 3-pour blob frame ~39 B, worst-case blob frame 270 B (255 segment bytes + 3 + 12) | A frame longer than MTU−3 is **never sent and never fragmented** (unverified behaviour): the load fails before the first staging frame with "recipe too long for this link" |
| In | info frame 75 B (`4B 00 00 00` in the captured header, 59+ payload bytes); packed notifications up to MTU−3 | A notification is truncated by ATT at MTU−3, so a frame whose `LEN` exceeds the bytes received is **dropped and counted**, never parsed short |

**Minimum usable MTU is 78** (75-byte info frame + 3). Below that the link is reported as unsupported and
no load is offered: checking only the outbound recipe size would let a truncated info frame through
preflight. At the default MTU 23 only the handshake fits.

### 4.2 Framing — port of `protocol.py: xbloom_frame`, `crc16_kermit`; [XBRW] `buildType1Bytes/buildType2`

Unified view (verified numerically against both refs' pinned frames):

```
host→machine:  58 01 FN | CODE(u16 LE) | LEN(u32 LE, whole frame incl. CRC) | 01 | BODY | CRC16(LE)
machine→host:  58 02 07 | CODE(u16 LE) | LEN(u32 LE)                         | C1 | BODY | CRC16(LE)
```

- `FN` = `01` (type 1) or `02` (type 2: slot write `0x2CF6`, mode `0x2CF7`).
- [BLE-py] describes `CODE` as `CMD(u8) | SEQ(u8)` and `LEN` as `u16 + 00 00`; same bytes
  (`0xA4, seq 0x1F` ≡ code `0x1FA4` = 8100). We use the 16-bit code everywhere.
- CRC-16/KERMIT: poly 0x1021 reflected (0x8408), init 0, no xorout, over all bytes before the CRC.
  Check value `crc("123456789") == 0x2189`. Implement table-less bitwise (frames are tiny).
- **RX must (a) split multiple frames per notification by `LEN`** ([XBRW] ble-protocol.md "more than one
  frame"; observed on hardware), (b) validate **every** frame before use — header `58 02 07`,
  `12 ≤ LEN ≤ remaining bytes`, status byte `C1`, CRC — and stop walking the notification at the first
  frame that fails (the rest is counted as garbage, not guessed at), (c) dispatch on the **16-bit code**,
  not the low byte ([BLE-py] `parse_notification` keys on `data[3]` only, which conflates `0x9E4B` water
  with `0x1F4B` "machine awake").

API: `size_t buildFrame(uint16_t code, uint8_t fn, const uint8_t* body, size_t n, uint8_t* out, size_t cap)`,
`bool nextFrame(Span& in, Frame& out)`, `Notification parse(const Frame&)`.

### 4.3 Commands we send

| Code | Hex (lo hi) | Name | Body after `01` | Port of |
|---|---|---|---|---|
| 8100 | `A4 1F` | Session handshake | `B9 00 00 00 01 00 00 00` | `build_a4`, `build_session_start` |
| 8022 | `56 1F` | Status query / back-to-home | — | `build_status_query` |
| 40521 | `49 9E` | Read machine info | — | [XBRW] `commands.ts` 40521 |
| 8102 | `A6 1F` | Bypass + dose | `f32 bypassVol, f32 bypassTemp, u32 dose_g` | `build_a6` (zeros + dose at offset 9), [XBRW] `buildBypassDose` |
| 8104 | `A8 1F` | Set cup / "stage temps" | `f32 a, f32 b` | `build_a8` (110, 90) |
| 8001 / 8004 | `41 1F` / `44 1F` | Pours blob (grind / no-grind) | recipe blob §4.4 | `build_41`, `build_load_frames`, [XBRW] blob format |
| 40519 | `47 9E` | Cancel (§4.5) | — (12-byte frame, app-captured) | `build_cancel` |

**This table is the complete product command set** and equals the allowlist in §0. Deliberately absent:
commit `8002`, pause `40518`, resume `40524` (never — §0); slot writes (`build_save_slot`, `build_set_mode`),
tea (4512/4513), FreeSolo, grinder/scale standalone, calibration writes (not in v1).

### 4.4 Recipe blob — port of `protocol.py: _pour_segments, _grind_byte, build_41, _ratio_byte`

```
blob    = LEN(u8 = #segment bytes) | segments… | grind(u8) | ratio(u8)
segment = [ml, tempC, pattern, vib, negPause, 00, rpm, flow×10]     (8 bytes, ml ≤ 127)
lead    = [127, tempC, pattern, vib]                                (4 bytes, repeated while ml > 127)
```

- `pattern`: 0 center, 1 ring/circular, 2 spiral. `vib`: bit0 = agitate before, bit1 = after
  (0 none, 1 before, 2 after, 3 both) — pattern and vibration are **independent bytes** per [XBRW]
  "Recipe Blob Format". [BLE-py] `PATTERN_CODES` hard-wires four pairs and encodes "center, no agitation"
  as `00 01`, which under the independent reading is center + agitate-before. The two refs therefore
  disagree for a plain center pour: we send `00 00` and qualify it on a water-only run in M3 (R14).
- `negPause = (256 − pause_s) & 0xFF` (0 → 0).
- `rpm` = **grinder speed**, only in the *first* pour's 8-byte segment, 0 in all later ones
  (`build_41` zeroes it for `i > 0`).
- `flow×10`: 3.0 ml/s → `0x1E`.
- `grind`: 1–80, or **`0xFE`** when the grinder is off (never `0x00` = finest). Opcode 8001 with grinder, 8004 without.
- `ratio` = brew ratio ×10, **ceiling**: `(10·Σml + dose − 1) / dose` (integer math). [BLE-py] uses
  Python `round()`; [XBRW] uses `ceil` after a field report that an undershoot (138 for 18 g/250 ml,
  i.e. truncation) silently skipped grinding. **A result above 255 is rejected, not saturated** — [XBRW]
  clamps with `min(…, 255)`, but a clamped byte is an undershoot, exactly the recorded failure.
  Σml here is pours only (both refs); bypass is not part of it.
- Segment bytes ≤ 255 (`MAX_BLOB_SEGMENT_BYTES`) → reject longer recipes before sending.

**Validation happens before any narrowing, splitting or copying**, on the wide (double / int32) values
as parsed, in this order; the first failure makes the recipe **unsendable** (listed greyed-out with the
reason). Nothing is truncated and nothing is silently altered.

| Field | Rule | On violation |
|---|---|---|
| every numeric | finite (no NaN/Inf), parses as a number | unsendable |
| pour count | 1…12 (the `Recipe` POD) | unsendable "too many pours" — never truncated |
| each pour `ml` | integer after rounding, **1…1016** (≤ 7 lead chunks + remainder); zero/negative stages are not skipped | unsendable |
| each pour temp | whole °C after rounding, **39…99** (XBRW `cardLimits.ts` TEMPERATURE / `units.ts` CELSIUS_RANGE); the official app's boiling setting (cloud "BP" 99.4, or 100) → 99 is the only remap (XBRW `clampCelsius(round)`), shown as a `BP AS 99°` note on the detail screen; the app's **RT** (room temperature) setting is the cloud value exactly 20 and is sent unchanged as the temperature byte 20 = 0x14 (official app `TemperatureConstant.RT = 20.0`, decoded from the APK by HomoLand/xbloom-studio-brew `protocol.py` `ROOM_TEMPERATURE_C`; shown as `RT` / `상온`) | other values unsendable (never silently heated or cooled; 19.6 or 25 is not RT) |
| flow | 3.0…3.5 ml/s, converted to tenths **once** (`lround(flow·10)`), stored as u8 | unsendable |
| pause | 0…255 s | unsendable |
| pattern | 0/1/2 after mapping (§5.4) | unknown cloud value → unsendable |
| dose | **1…31 g** integer after rounding (XBRW `cardLimits.ts` DOSE, coffee) | unsendable |
| grinder | normalised first (§5.4): off, or 1…80 | unsendable |
| rpm | 60…120 (only meaningful with grinder on) | *missing* with grinder on → 120 with a visible `RPM 120 (default)` chip ([XBRW] default); present but out of range → unsendable; sent as 0 with grinder off |
| ratio byte | ≤ 255 | unsendable |
| segment bytes / frame | ≤ 255, frame ≤ MTU−3 | unsendable / fails at load |

Revision 1 clamped rpm and summed only Σml; both are replaced by the table. Any remap that *is* applied
(BP→99) is visible before the user sends. Product gates after the table: tea stays view-only (XBRW brews
it with 4513/4512, not implemented here); original-model (adaptedModel 2) recipes are sendable as XBRW
sends them (their grind number is on the original's scale; the detail screen notes ORIGINAL). **Tea (XS-4 phase 2)** is sent as an *upload only*: A4, A6 (no bypass, dose), then `4513` with the
tea blob; no cup frame (XBRW `brewOnce`), and never the tea execute code (`4512`, in
`forbidden_codes.h`, the TX gate and the build scanner). The blob is XBRW's `encodeTeaBlob`
(steep bytes `[(-s % 60) & 0xFF, min × 32]`, first steep byte 6 = 120, grind `0xFE`) and matches
byte-for-byte the 2026-10-16 three-steep capture that brewed on hardware. The load is complete on the
`4513` acknowledgement (HomoLand `load_tea_recipe`); the machine holds the tea on its pre-start
screen. **Unverified:** whether the machine's own control starts a loaded tea - every source starts it
from the app with `4512`. Tea limits (XBRW): 1-3 steeps, ≤ 90 ml each, dose ≤ 10 g.
**Ratio byte:** coffee keeps `ceil(10 × water / dose)` (unchanged); above 25.5 it saturates at 255
only with the grinder off (XBRW `Math.min`), with the grinder on it stays unsendable (XBRW: a ratio
byte below the real ratio made the machine skip grinding). Tea sends the cloud ratio `grandWater × 10`
(HomoLand tea suffix), saturated at 255 (the capture carried 255 for 1:54 and brewed).

**Replace an armed recipe (XS-6).** While the machine is armed (0x1F) with a recipe that has not
started (no brew event, no pause: 0x1F is also a paused brew), SEND reads REPLACE and, after a
confirm, cancels it with our existing user cancel - 40519 (12 bytes, byte-exact with the app capture
quoted in HomoLand `build_cancel`), then 8022, the 16-byte 40519 retry at 5 s - exactly XBRW
`cancelBrew` / `sendHome`; XBRW only loads from IDLE / COMPLETE / READY (`STARTABLE`) and HomoLand's
`device-safety.md` says not to replace an armed recipe without the cancel. The new recipe is loaded
by the unchanged path only after an observed idle (<= 15 s, else "COULD NOT REPLACE THE LOADED
RECIPE"); leaving the screen abandons it. `MachineFsm::canOverride` refuses every other state.

### 4.5 Load flow ("send recipe → approve on machine") — port of `client.py: XBloomClient.load_recipe`

**Session start (once per connection, not per load):** subscribe `ffe2` → `A4` → wait ≤ 1 s for a state
frame. If a **non-idle** state is seen (someone is brewing from the dial) we send nothing more and track
passively. Otherwise → `8022` (the official app sends it on connect; it means *back to home*, so it is never
sent into a non-idle machine) → `40521` info. M2 checks that the machine reports state spontaneously after `A4`.

**Load (user pressed SEND):**

```
0. preconditions: link Ready · RadioArbiter Idle → MachineBusy · recipe valid · frames ≤ MTU−3
1. → A4 handshake                        wait 500 ms          (client.py: sleep 0.5)
2. → 56 status query (t_q)               settle 2000 ms       (client.py: settle=2.0)
3. require a state frame 0x01/0x41 received AFTER t_q  ("fresh observed idle"); else abort, nothing staged
4. → 40521 info request, wait ≤2 s → preflight (§4.8); stale/malformed info = abort
5. → A6 (dose, bypass = 0)               pace: ACK echo (0x1FA6) with 400 ms floor, 2 s ceiling
6. → A8 (110.0, 90.0)                    same
7. → 41/44 pours blob (t_blob)           same
8. arming evidence within 10 s: blob ACK echo AND state 0x1F, both received after t_blob → LoadArmed
9. UI shows "Approve on the machine". We write nothing further (§0).
10. user presses the machine → states/events of §4.7 drive the Brew screen.
```

- **One ordered consumer.** The Machine task is the only reader of `bleRx`; while it paces it keeps
  consuming and timestamping every frame (ACKs, state transitions, events) into the FSM. There is no
  second "wait for ACK" reader that could swallow a state change ([BLE-py] `load_recipe` avoids the same
  race by not consuming ACKs at all, `client.py:273-281`).
- Pacing is mandatory: write-without-response has no flow control and bursts are dropped ([XBRW]
  ble-protocol.md §D.5; [BLE-py] uses 0.4 s gaps, [XBRW] 2 s). An ACK echo proves receipt, not acceptance.
- **No automatic replay — the load fails closed.** Revision 1 retried the whole sequence once; that could
  send `8022` (back to home) and staging frames into a machine that had armed after a lost ACK and that
  the user had meanwhile approved. Now:

  | Situation | What we do |
  |---|---|
  | No fresh idle at step 3, or preflight fails | Abort before any staging frame. `LoadFailed{NotIdle / Preflight}` |
  | ACK for `A6`/`A8` missing (blob not yet sent) | Stop writing. `LoadFailed{stage}`. Nothing was armed by us |
  | Blob written, but ACK or `0x1F` missing after 10 s; or link drops after step 5 | **Ambiguous.** Stop writing. Screen: "CHECK THE MACHINE — it may be showing this recipe". Keep listening: a later `0x1F` is adopted as Armed, `0x1E/0x22/40502/40510` as a running brew, `0x01/0x41` as not loaded |
  | Any non-idle state or brew event during steps 5–8 that is not `0x1D/0x1F` | Treat as a machine-side brew: stop writing, hand over to the tracker |

  A new transmission needs **a new user SEND and a new fresh-idle observation** (steps 1–3). The only
  thing offered in an ambiguous state is Cancel (below) — never a re-send.
  Native test: lost final ACK followed immediately by a physical press (`0x22`, `40502`) → zero further writes.
- If M3 shows loads failing to arm at ACK pacing, the remedy is a fixed 2 s gap ([XBRW]) as a compile-time
  constant — not a retry.
- Failure signals after the user starts the brew: status `0x0F` no beans, `0x0C` no water (by phase, §4.7),
  events 8203 gear, 8204 dose/water, link drop. Each maps to a specific error screen.
- `0x1F` also means "paused" — it counts as *armed* only as step-8 evidence inside the load FSM.

**Cancel** (own function `Machine::cancel()`, never reachable from the load path; user-initiated from the
Approve/Brew/ambiguous screens behind a hold):

- The refs disagree on the wire form. [BLE-py] `build_cancel` is the 12-byte frame
  `580101479e0c00000001553e` ("byte-exact vs the app's capture", no body). [XBRW] `Machine.ts sendHome`
  sends `40519` with a 4-byte integer `1` (16-byte frame) followed by `8022`. Decision: send the
  app-captured 12-byte frame, then `8022` after its ACK echo (or 1 s) — the "after cancel" use both refs describe.
- **Requested ≠ confirmed.** The screen shows `CANCEL REQUESTED` (warn) until a state `0x01/0x41` is received
  *after* the request → `CANCELLED`. No confirmation in 5 s → one retry with the 16-byte form + `8022`.
  Still none after 5 s → `NOT CONFIRMED — USE THE MACHINE'S CONTROLS` (danger), live telemetry stays on screen.
  Link lost at any point → `LINK LOST — OUTCOME UNKNOWN, CHECK THE MACHINE`. We never display "cancelled" on the
  strength of having asked ([XBRW] `cancelBrew` does set its phase optimistically; we do not).
- M3 qualifies both forms in `Armed` and during a water-only pour; the one that does not work is deleted.

### 4.6 Notifications we decode — port of `telemetry.py: parse_notification, _decode_scale_grams, STATE_NAMES` + [XBRW] `EVENT`, `MACHINE_STATE`, `readInfo`

| Code | Hex (lo hi) | Meaning | Body |
|---|---|---|---|
| = sent code | — | ACK echo of our command | — |
| 8023 | `57 1F` | **Machine state** | u8 state (table below) |
| 40523 | `4B 9E` | **Water dispensed** stream ~10 Hz | f32 LE **milligrams** (÷1000) |
| 20501 | `15 50` | **Cup/scale weight** stream ~10 Hz | f32 LE grams |
| 40521 | `49 9E` | Machine info blob (on request only) | ≥59 payload bytes, §4.8 |
| 11518 | `FE 2C` | Mode event (seen packed with a water frame) | 4 **binary** bytes, `91 32 78 56` = Easy. Not the info blob's encoding (§4.8) |
| 40502 | `36 9E` | Brew starting / grinder start | |
| 40505 | `39 9E` | Grinder gear position (changes before grinding) | position |
| 40506 / 40507 | `3A 9E` / `3B 9E` | Heater start / **grinder stop** | |
| 40510 | `3E 9E` | **Pour start** | pour index, **zero-based** |
| 40520 | `48 9E` | Bypass firing (no pour-start for it) | |
| 40511 | `3F 9E` | Brewer stop (all water delivered + drawdown) | |
| 40512 / 40513 | `40 9E` / `41 9E` | "Enjoy" — brew done | |
| 40515 / 40516 | `43 9E` / `44 9E` | Paused / resumed (only if paused at the machine or by another client) | 40515 carries a float read as "volume so far" — **tentative**, unconfirmed against the scale; shown nowhere. 40516 has no established payload |
| 40522 | `4A 9E` | **Water low warning** — a level warning, never a stop or failure ([XBRW] `Machine.ts` NO_WATER note) | |
| 40517, 8203, 8204 | | Errors: idling, gear position, dose/water mismatch | |
| 8009 / 8011 | `49 1F` / `4B 1F` | Machine sleeping / awake | |

State byte (8023): `01` idle (Pro home) · `41` idle (Easy/Auto home) *or* complete · `1D` loading ·
`1F` armed (or paused) · `1E` awaiting confirm · `20` pre-brew · `22` starting/grinding ·
`10`,`23`,`3B` brewing · `24` ready (coffee done, cup still on scale) · `0C` water level low (a *level*, not a fault — §4.7) · `0F` no beans ·
`43`/`25` slot saving/saved · others → `unknown_0xNN` (shown raw in the debug screen).
Scale decode keeps `_decode_scale_grams` sanity filter (NaN, <0, >2000 g → ignore).

### 4.7 What live brew data actually exists (honest answer to feature 4)

| Wanted | Available? | How | Shown as |
|---|---|---|---|
| Machine state | **Observed** | 8023 state byte | state word; `UNKNOWN` after a gap |
| Current pour stage | **Observed** | 40510 index (0-based); bypass via 40520 (no pour-start for it) | `POURS 2/5`; `POURS –/5` until re-established after a gap |
| Water dispensed | **Observed**, ~10 Hz | 40523, a **mass in milligrams** | **grams** (`WATER 182 g`). Not labelled ml: it is a mass stream, and the recipe's ml targets are compared with it as "≈" |
| Cup weight | **Observed**, ~10 Hz | 20501 grams. Caveats: firmware auto-tares 2–3× in the first ~4 s of bloom; ~15–19 g thermal offset on hot brews ([XBRW] §C) | grams, secondary |
| Progress | **Derived** | `water_g / Σ recipe ml` (pours only; a bypass has its own segment), clamped | rim arc; drawn dashed when derived from an estimate |
| Elapsed time | **Derived locally** | timer from the first 40510 (or 40502) *that we saw* | `TIME 1:22`; `TIME –:––` if the start was missed (reconnect mid-brew) — we do not invent a start time |
| Remaining time | **Estimate** | Σ(ml/flow + pause) from the recipe | prefixed `~`, never presented as machine data |
| Grinding phase | **Partly observed** | 40502/40505/40507; **~20 s of silence** on 8023 while grinding — do not time out | `GRINDING` |
| Water temperature | **Not available** | Not in any decoded frame | recipe set-point of the active pour, labelled `TARGET` |
| Tank level | low/ok flag only | info blob `waterEnough`, event 40522, state `0x0C` | warning chip |

`BrewTracker` (pure C++, native-tested): phases `Idle → Armed → AwaitingConfirm → Grinding → Pouring(i) →
Bypass → Drawdown → Done | Failed(reason) | Cancelled`, plus an orthogonal `gap` flag.

- Transitions are keyed on events first, state byte second. Silence budget 8 s after the machine leaves
  `Armed`, renewed by changing 40505 positions ([XBRW] "Grinder positioning before brew start"); no silence
  timeout during grinding.
- **`0x0C` by phase.** Before water runs (`Armed`, `AwaitingConfirm`, preflight) it blocks: "NO WATER". During
  `Pouring`/`Bypass`/`Drawdown` it is a transient level dip that can accompany a successful brew
  ([XBRW] `Machine.ts:1644-1665`): show a `warn` chip, do **not** fail the brew. 40522 is always only a warning.
- **Terminal events once, corroborated.** `Done` needs 40512/40513, or state `0x24`, or (`40511` followed by
  idle); duplicates (40512 then 40513 then `0x24`) produce one `BrewDone`. `0x41` alone is not "done" — it is
  also the Easy-mode idle screen.
- **Gaps.** After `rxOverflow`, a link drop, or a reconnect mid-brew the tracker sets `gap`: stage, elapsed
  time and phase are shown as unknown until re-established by a new 40510 / state frame; cumulative water
  and cup weight resume immediately (they are absolute). If the brew ended while we were away (state idle
  on reconnect, no terminal event seen) the screen says `BREW ENDED — NOT OBSERVED`, not `ENJOY`.
- A brew we did not load (started from the dial) is tracked with no recipe totals: weights, stage count and
  time only.
- Native timelines (§9): missed start, missed done, dial start, early auto-tare, bypass, completion during
  a disconnect, transient `0x0C` mid-pour, duplicate terminal events.

### 4.8 Machine status (feature 3) — info blob 40521, port of [XBRW] `readInfo` / "Machine Info Blob"

Offsets in body after `C1`: 0–12 serial (ASCII) · 13–18 model · 19–28 firmware string · 33 `waterEnough`
(0 low/1 ok; ignore when `waterFeed==1`) · 36 `waterFeed` (0 tank/1 tap) · 37 grinder dial (raw−30, min 1) ·
40 temp unit · 41 weight unit · **51–58 mode: eight ASCII characters, `"91327856"` → Easy/Auto** (as [XBRW]
`readInfo`, `protocol.ts:301-314`). Revision 1 described four binary bytes at 51–54: that is the encoding of the
separate mode *event* 11518 (`91 32 78 56`), which must not be used as an info fixture — the two get separate
fixtures and separate decoders. **The info payload must be ≥ 59 bytes**; a shorter, CRC-failed or >20 s-old
info frame yields `mode = Unknown`, `water = Unknown` (never "Pro" by default) and fails preflight closed.
Any other ASCII value at 51–58 → Pro; non-printable bytes there → Unknown.
Requested at connect, before each load (preflight: block on water low with tank feed), and when the
Status screen opens — each needs a fresh `A4` if >20 s old (`HANDSHAKE_FRESH_MS`), which beeps;
so Status screen refresh is manual ("Refresh" button), not periodic. The serial is masked **at decode time** (`J15…456`): the
`MachineInfo` struct, the snapshot, logs and the raw-frame debug view only ever hold the masked form — raw info
frames are stored in the debug ring with payload bytes 0–12 overwritten.

### 4.9 Reference disagreements and our decision

| # | Topic | [BLE-py] | [XBRW] | Decision |
|---|---|---|---|---|
| C4 | `0x9E46` | "start" (`build_start`, sent if stalled in `0x1E`) | **Pause**, hardware 2026-10-08 | Never sent. Pause/resume are not product features (§0) |
| C8 | ratio byte | `round` | `ceil` | ceil |
| C3 | `A8` values | (110, 90) "stage temps" | "set cup" (110, 90) for coffee per one source; (200, 80) and (80–90, 40) per others | (110, 90) as a **compile-time constant**, no runtime override in product builds (bench builds only, `-D XB_BENCH`). It was captured with an xDripper; M3 qualifies it per vessel (xPod / Omni / other) and records what overflow protection does. A vessel type that misbehaves is made unsendable until it has its own qualified values |
| — | frame gap | 0.4 s (+0.5/2.0 settle) | 2.0 s every frame | ACK-paced, 0.4–2 s, **no retry** (§4.5) |
| — | commit `8002` | may wait in `0x1E` | auto-proceeds to grinding in Easy and Pro | **Never sent** (§0). After the physical press we only observe |
| — | cancel frame | 12 bytes, no body (app capture) | 16 bytes (int 1) then `8022` | 12-byte form + `8022`; 16-byte form as the single retry; outcome confirmed by observed idle (§4.5) |
| — | center pour, no agitation | `00 01` | `00 00` (independent bytes) | `00 00`, qualified in M3 (R14) |
| — | mode in info blob vs event 11518 | n/a | ASCII ×8 at 51–58 vs 4 binary bytes | Separate decoders (§4.8) |
| — | bypass in `A6` | always zero | float vol + float temp ×10 | **Sent** (XS-4): `[f32 ml][f32 °C×10][u32 dose]`. XBRW's hardware frame log (2026-09-10) decoded `5.0` ml / `850` → 85 °C and the machine fired the bypass (`40520`); HomoLand's APK-decoded `build_a6` has the same layout. No bypass = both zero (unchanged). Volume 1–500 ml, temperature by the pour rules (RT 20, 39–99, BP → 99), else "BYPASS VALUE" (R5) |
| — | Pro-mode switch before load | n/a | not required | Do not switch modes |

All protocol knowledge is from firmware **V12.0D.500** only; show the firmware string on the
Status screen and a one-time warning if it differs.

### 4.10 The machine's scale step on send (XS-9 research, 2026-11-28) — nothing implemented

User report: after our SEND the machine skips its scale / weighing step and goes straight to the
start-grind prompt; a recipe sent by the official app offers the scale step first.

**Our load frames are the app's load frames.** The coffee load in every source is
`8100 → 8022 → 8102 → 8104 → 8001/8004`, then state `0x1F` (HomoLand xbloom-studio-brew @f5cfeb9
`docs/XBLOOM-REVERSE-AUDIT.md:30`, `packages/core/xbloom_ble/protocol.py:36-47`; xbloom-ble @cfa29da
`README.md:530-545`). Byte for byte (`test/fixtures/vectors.h`):
- `8100` `580101a41f14…01b900000001000000bdd1` — identical (XBRW `ble-protocol.md:603-605`).
- `8102` `01 | f32 bypass ml | f32 bypass °C×10 | u32 dose` — identical layout to HomoLand's
  APK-decoded `build_a6` (`protocol.py:729-747`); no-bypass = both floats zero (ours: `V_A6_DOSE16`).
  No scale / weigh field exists in it.
- `8104` `01 0000dc42 0000b442` (110 / 90) — the captured coffee values (HomoLand
  `protocol.py:186-190, 750-762`, "APP_SET_CUP … opaque compatibility profile"). No scale field.
- `8001` / `8004` pours + grind + ratio byte — same encoder (xbloom-ble `protocol.py:227-243`,
  verified "byte-for-byte against the vendor app's captures"). Only known divergence: HomoLand's
  newer builder writes the pour's second byte as a four-state vibration timing (`protocol.py:198-201`);
  it is a pour field, not a scale flag.
None of the four frames has a scale / weigh / cup-detect bit in any source.

**What the app does that we do not: `8002` commit.** When the user taps Brew, the app sends
`8002` (`580101421f0c000000017fcf`), and the machine goes to `0x1E` awaiting-confirm "with its ~99 s
add-beans countdown — the same frame the vendor app sends when you tap Brew" (HomoLand
`protocol.py:908-919`; xbloom-ble `README.md:547`, `protocol.py:296-305`; XBRW `ble-protocol.md:87,
235-240, 276`). That pre-brew screen is the best-supported candidate for the "scale step". But XBRW
saw `8002` on V12.0D.500 go **straight to grinding** without `0x1E` (`ble-protocol.md:330`): it is a
brew start. `8002` stays forbidden (§0, `forbidden_codes.h` COMMIT) — this is not a path for us.

**The only documented "scale on" flag is per Easy-mode slot.** `11510` slot writes carry a flags
byte whose bit `0x10` is "scale ON" (`0x12` vs `0x02`): XBRW `ble-protocol.md:650-663, 681`;
xbloom-ble `protocol.py:368-393`, `README.md:606-609`; HomoLand audit `:68` ("scale 1/2 in Easy
metadata"). It applies to a preset started from the dial, overwrites the user's A/B/C presets, needs
a three-slot batch (`0x43` saving) and is not qualified for scale-on behaviour (XBRW `:652-663`).
`11510` is forbidden here (`forbidden_codes.h` SLOT_WRITE) and stays so.

**Scale commands exist only as the stand-alone FreeSolo scale** — `8003` enter, `8500` tare, `8014`
exit (XBRW `ble-protocol.md:106-108`; HomoLand audit `:53`). No source sends them in a recipe flow
or says what they do to an armed recipe. Not added.

**Decision:** no firmware change. There is no documented, non-start opcode or recipe-frame field
that enables the machine's scale step for a loaded recipe; the documented routes are `8002`
(a brew start, forbidden) and slot writes (forbidden, rewrites presets). Adding a guess would
violate §0.

**Smallest supervised experiment** (user at the machine, nothing sent by us beyond today's SEND):
1. Official app: load a recipe and stop before pressing Brew in the app (if the app allows), or
   watch the machine at the moment the app shows "sent": does the scale step appear before the app's
   Brew tap? If it only appears after Brew, the step is the `8002` / `0x1E` screen — out of scope.
2. On the machine after our SEND (state `0x1F`): look for a scale / weigh option or a machine
   setting (e.g. under the settings menu) that the app may have toggled; note its name.
3. Optional evidence: an Android "Bluetooth HCI snoop log" of the official app sending one recipe
   (no account data needed). We diff it against `vectors.h`; any extra frame between `8001` and the
   user's Brew tap is the answer.

#### 4.10.1 Follow-up (2026-11-28): the machine's OWN flow — still nothing implemented

Clarified question: picking a recipe **on the machine** runs SCALE (weigh beans) → Next →
grind / ratio → Start. After our SEND the machine sits at `0x1F` on the grind / start prompt.
Wanted: our SEND lands on that SCALE screen, the user still presses Start on the machine.

Re-checked with that framing — HomoLand xbloom-studio-brew @f5cfeb9 (APK 2.2.2 decode),
matthewnitschke/xbloom-api-doc @82fe6d8 (new), XBRW @3519751, xbloom-ble @cfa29da:

- **No select / show / preview / "stop at scale" command exists in the decoded app.** HomoLand's
  full Studio outbound inventory (`references/apk-capability-matrix.md:96-129`) lists for coffee
  only `8100 8022 8102 8104 8001/8004 8002 40518 40524 40519 8017 11510 11511`. NFC / xPod cards are
  read on the phone and turned into a cloud recipe (`:84`) — there is no "card present" frame.
- **No flags byte in the direct load.** `8102` = 3 × u32 (bypass ml, °C×10, dose) (api-doc
  `doc/recipe-setup.md:102-116`), `8001/8004` = `01 | LEN | segments | grind | ratio`
  (api-doc `doc/load-sequence.md:49-56`). The leading `01` is the generic type-1 marker
  (api-doc `doc/load-sequence.md:92`). The only per-recipe "scale" bit anywhere is the **11510 slot
  flags byte** (`0x10` = scale ON, XBRW `ble-protocol.md:650-655`, xbloom-ble `protocol.py:368-393`):
  a property of stored A/B/C presets, which is consistent with the scale step being part of the
  machine's own stored-recipe flow and absent from the BLE direct load. 11510 stays forbidden.
- **`0x1E` is only documented after `8002`.** api-doc `doc/machine-states.md:57-58, 75` (commit →
  `0x1E` with the ~99 s add-beans countdown), `doc/brew-control.md:115-118`; XBRW `Machine.ts:1619-1632`
  handles an *uncommitted* `0x1E` defensively but no source shows one. The bean step of the app
  path is the post-commit screen; `8002` auto-proceeds to grinding on V12.0D.500 (XBRW
  `ble-protocol.md:330`). Forbidden.
- **`8003 / 8500 / 8014` are the stand-alone FreeSolo scale** ("Navigate to scale screen
  (HomeActivity.onClickOperator3)", XBRW `ble-protocol.md:106-108`; HomoLand matrix `:117`,
  `client.py:1085-1110`: enter auto-zeros the load). No source sends them in sequence with a load,
  or says what they do to an armed recipe. XBRW found `8019`, another FreeSolo command, "abandons
  the recipe for a water pour" (`ble-protocol.md:1171`): sending `8003` into `0x1F` may likewise drop
  the recipe. Not added.
- **`8017` "exit recipe pre-start screen"** (HomoLand matrix `:108`, `protocol.py:716-718`) confirms
  the armed recipe has its own pre-start screen; it leaves it, it does not move it to the scale step.
- **One real difference, no proof it matters: `8104`.** We send `110 / 90` (upstream capture). The
  decoded APK selects `80 / 40` for xPod and `90 / 40` for Omni / Other (HomoLand matrix `:164-168`;
  api-doc `doc/recipe-setup.md:118-134` "weight bounds for cup detection"; XBRW C3 `:394-399`:
  brAzzi64 also saw `200 / 80`). It is a cup-detection bound, not a documented "scale first" switch.

**Decision unchanged:** no firmware change — there is no documented frame that lands a loaded
recipe on the machine's scale screen without a start.

**Supervised experiments, smallest first** (user at the machine, cup and beans ready to cancel):
1. *Which recipes show SCALE on the machine?* Pick an Easy A/B/C preset and a PRO-mode recipe on
   the machine; note which show SCALE first, and whether the official app shows a per-preset
   "scale" switch. If only scale-ON presets show it, the step is the 11510 flag — not reachable
   from a direct load.
2. *Official app, one capture:* Android Developer options → "Enable Bluetooth HCI snoop log", send
   one recipe from the app to the moment SCALE appears, stop, share the btsnoop file. Any frame
   besides `8100 8022 8102 8104 8001/8004` before SCALE is the answer; `8002` there confirms §4.10.
3. *Only if 2 shows no extra frame:* a bench build (never shipped) with `8104 = 90 / 40` for an Omni
   recipe, SEND, observe the screen, cancel on the machine. Same allowlisted opcode, different
   values; the user watches; nothing else changes.

---

## 5. Cloud API port (`lib/xbloom_cloud` pure mapping + `src/net/CloudClient` I/O)

**Everything here is unofficial and reverse-engineered** (`cloud.py` header; [XBRW] `cloud-api.md`).
A static `skey`, a hard-coded RSA key and `interfaceVersion` can be rotated at will; token expiry and rate limits are
unknown; it may be against xBloom's ToS; it uses the user's own account. **BLE brewing never depends on the cloud at brew time.**
The UI says so on the login screen. The device makes read-only calls (login, list, public detail) — no
add/update/delete endpoints are ported.

### 5.1 Transport — port of `cloud.py: _post, _base_form` and [XBRW] `transport.ts: post, authFields`

- Base `https://client-api.xbloom.com/`, always `POST`, `Content-Type: application/json`.
- Headers (as [XBRW], reported load-bearing): `Referer: https://share-h5.xbloom.com/`, a mobile-Safari `User-Agent`.
- Success ⇔ HTTP 2xx **and** parseable JSON **and** `result == "success"`; else `info` holds the message.
- **Errors are classified, never lumped** (`CloudErr`): `Time` (no valid clock → TLS not attempted),
  `Network` (DNS/connect/timeout), `Tls` (handshake / certificate), `Http{status}`, `Format` (2xx but not
  JSON, or JSON without `result` — captive portal, proxy page), `Rejected{info}` (`result != success`),
  `Shape` (success but required fields missing). Only `Rejected` on login means "wrong credentials"; only
  `Rejected` on an authenticated call marks the session suspect (§5.5). Response bodies are never logged.
- Auth fields in every authenticated body: `interfaceVersion: 20240918, skey: "testskey",
  phoneType: "Android", clientType: 2, languageType: 1, memberId, token`. There is no auth header.
- The token contains literal `%2F`-style sequences — store and send **verbatim**, never URL-decode.
- TLS: validate against an embedded CA bundle (`setCACertBundle`); requires wall-clock time →
  SNTP after Wi-Fi connect, PCF8563 as fallback/holdover. `setInsecure()` exists only under
  `-D XB_TLS_INSECURE` for bench debugging and prints a banner; never in release (the password crosses this link).

### 5.2 Encryption — port of `cloud.py: rsa_encrypt, encrypt_form`; [XBRW] `rsa.ts: encryptChunks`

- RSA-1024 **public** key (SPKI DER, base64) — constant `RSA_PUBLIC_KEY_B64` in `cloud.py` / `key.ts` (public, safe to embed).
- Plaintext = compact UTF-8 JSON; split into **117-byte** chunks; each PKCS#1 v1.5-encrypted to a
  128-byte block; concatenate; Base64.
- Body on the wire: [XBRW] sends the Base64 as a **JSON string** (`"…"`, quoted; `transport.ts:102-104`);
  [BLE-py] sends it raw. [XBRW]'s form is live-verified → it is **the** form. There is no automatic second
  attempt (§5.5): the raw form is a compile-time `XB_CLOUD_WIRE_VARIANT` tried by hand in M6 only if the
  default is diagnosed as a format problem.
- Implementation: `mbedtls_pk_parse_public_key` once; per chunk `mbedtls_pk_encrypt` with
  `mbedtls_ctr_drbg` seeded from `esp_random` entropy. The chunk/concat/Base64 logic lives in
  pure C++ taking a `BlockEncryptFn` so native tests cover it with a fake block cipher
  (lengths, multiples of 128, chunk boundaries at 117/118/234 bytes, a multibyte UTF-8 character
  straddling byte 117 — chunks are cut on **bytes**, as [XBRW] `rsa.ts`).
- Length tests cannot catch wrong padding, block order, double Base64 or a quoted/raw mismatch, so there
  is also an **interoperability round-trip** (`test_embedded_rsa`): a throwaway 1024-bit test key pair
  (generated for the test, committed, used nowhere else); the device encrypts a 300-byte compact JSON with
  the production code path, then each 128-byte block is decrypted with `mbedtls_pk_decrypt` and the
  reassembled bytes must equal the input; the body is checked to be exactly one Base64 layer inside one
  pair of JSON quotes. `tools/rsa_roundtrip.py` (Python `cryptography`) decrypts the same device output on
  the host as a second, independent implementation.

### 5.3 Endpoints used

| Call | Endpoint | Body | Encrypted | Port of |
|---|---|---|---|---|
| Login | `tMemberLogin.thtml` | `email, password, jpushId:"", interfaceVersion, skey, phoneType, clientType, languageType` | **No** — plain JSON, live-verified by [XBRW] (`session.ts:47-61`). `cloud.py: login` encrypts; that variant is not tried automatically | `session.ts: signIn`, `cloud.py: XBloomCloud.login` |
| List my recipes | `tuMyTeaRecipeCreated.tuhtml` | auth fields (in the body) + `pageNumber, countPerPage, adaptedModel` | Yes — quoted Base64 | `cloudLibrary.ts: fetchPartition`, `cloud.py: list_recipes` |
| Public recipe by share id | `RecipeDetail.html` | `tableIdOfRSA, interfaceVersion: 19700101, skey` | No | `cloud.py: fetch_public, parse_share_id`; `XBloomRecipe.fetchRecipeDetail` |

- **Two response envelopes — two fixtures, two entry points:**
  - *List*: `{result, list: [ recipeVo, … ]}` — each row **is a bare `recipeVo`** object.
  - *Public detail*: `{result, recipeVo: {…}, shareMemberName, …}` — the recipe is **wrapped**; attribution
    fields sit beside it ([XBRW] `XBloomRecipe.ts:98-104`).
  `mapRecipeVo()` takes the bare object in both cases; `parseListPage()` and `parseDetail()` do the unwrapping.
- Login response: `token` (string), `member.tableId` (int → `memberId`); success without both is `Shape`.
- List paging: `countPerPage = 100`, max 20 pages — the values [XBRW] verified live (`cloudLibrary.ts:18,24`);
  revision 1's 20/50 was an untested page size. RAM stays bounded because each page is stream-parsed with a
  filter and mapped row by row. A page shorter than 100 ends the walk; an exactly full final page is followed
  by an empty `list` (`[]`), which also ends it. A missing `list` on page 1 = empty partition; a missing
  `list` after rows were collected, or reaching the page cap, = `Shape` error for that walk.
- `adaptedModel` partitions the library: **1 = Studio, 2 = original xBloom** ([XBRW] live spike;
  note `cloud.py`'s docstring says the opposite). Fetch **both** partitions; tag each recipe; default
  filter shows Studio, Settings can show all. Each partition has its own accumulator (an account with rows
  under 1 and none under 2 is normal). **The cache is replaced only if both walks complete**; if either
  fails, the previous complete cache stays and the error names the partition.
- **Original-model recipes are view-only.** The two grind scales do not convert ([XBRW]
  `machineModel.ts`: best linear fit R² = 0.444 over 918 pairs), so an extra confirm is not enough. They are
  listed with an `ORIGINAL` chip and cannot be staged in v1; a later version may let the user pick a Studio
  grind explicitly and store it as a local override.
- The list contains only recipes the account **created** — not ones merely opened from share links.
  Hence the share-id import path below.

### 5.4 Mapping `recipeVo` → `Recipe` — port of `cloud.py: recipe_from_cloud`; behaviour reference [XBRW] `XBloomRecipe.getRecipe` (not translated, see "Licensing")

| Cloud field | → | Notes |
|---|---|---|
| `tableId`, `theName` | id, name | UTF-8; truncate to 48 bytes on a code-point boundary |
| `dose` | `dose_g` | arrives as `18.00`; round |
| `grinderSize`, `isSetGrinderSize` | grind / grinderOff | Normalised **before** any range check, as [XBRW] `XBloomRecipe.ts:80-86`: grinder is **on only if `isSetGrinderSize == 1` and `1 ≤ grinderSize ≤ 80`**. Off if the flag is `2` **or missing** (default 2, even with a positive size), or the size is missing, or the size is the displayed off sentinel **81** (`GRINDER_OFF_VALUE` = 40 + 41). Any other combination (flag 1 with size 0, 81 < size, non-integer) → unsendable. Off → opcode 8004, tail `FE`. Cloud booleans: **1 = on, 2 = off** |
| `rpm` | grinder rpm | 60–120; missing → 120 with a visible chip; out of range → unsendable (§4.4) |
| `grandWater` | ratio (display only) | is the **ratio**, not total water; wire ratio byte is recomputed from pours |
| `cupType` | 1 xPod, 2 xDripper/Omni, 3 other, 4 **tea** | tea → listed but "not supported in v1" |
| `isEnableBypassWater`, `bypassVolume`, `bypassTemp` | bypass (stored, **never sent** in product builds) | present if flag==1 and 1 ≤ vol ≤ 500. Card and detail show a `BYPASS 40 ml` chip. SEND opens an acknowledgement: "This recipe adds 40 ml bypass water. xbloom-screen cannot send bypass yet — the machine will brew **without** it (about 40 g less in the cup)." Only after the user accepts is the recipe staged with `A6` bypass = 0. Flag==1 with an implausible volume → unsendable |
| `pourList[]` (list rows) or `pourDataJSONStr` (string) | pours | accept either; `pourCount` if present bounds the loop |
| pour `volume`, `temperature`, `flowRate`, `pausing` | ml, °C (round+clamp), flow, pause_s | |
| pour `pattern` | 1→center(0), 2→spiral(2), 3→ring(1); **anything else → unsendable** | [XBRW] reads 3 = circular and falls back to circular for unknown values (`XBloomRecipe.ts:224-226`); `cloud.py` treats everything ≠1 as spiral. The refs' fallbacks disagree, so we do not guess |
| pour `isEnableVibrationBefore/After` | vib bit0 / bit1 | 1 = on |
| `theColor` | accent colour of the list item | optional |
| `adaptedModel`, `shareRecipeLink` | model tag, share id | |

Parsing: ArduinoJson `deserializeJson(doc, stream, DeserializationOption::Filter(filter))`
keeping only the fields above (rows carry large `podsVo` objects), `http.useHTTP10(true)` so the
body can be streamed, document in PSRAM. Pure function `bool mapRecipeVo(JsonObjectConst, Recipe&, MapIssues&)`
lives in `lib/xbloom_cloud` and is native-tested with fixture JSON.

### 5.5 Persistence, token caching, failure modes

NVS namespace `xb`: `wifi_ssid`, `wifi_pass`, `cloud_email`, `cloud_member` (u32), `cloud_token`,
`ble_mac`, `ble_addr_type`, UI/settings keys. The **xBloom password is never stored and never compiled in**
(§6). The token is stored and sent **verbatim** (it contains literal `%2F`-style sequences). Token lifetime
is unknown ("appears durable", no refresh endpoint) — reuse until an authenticated call is `Rejected`.
[XBRW] keeps its session in platform secure storage (`session.ts:74`); our equivalent is NVS, which is
**plaintext unless flash encryption is enabled** — stated on the login screen and in the README, with flash
encryption + NVS encryption documented as the hardening option (R12). `WiFi.persistent(false)`: the core
never keeps its own copy of the STA credentials; ours in NVS is the only one.

Recipe cache: `/recipes.json` on LittleFS in our own compact schema
(`{v, member, synced_at, complete: true, items:[…]}`), written atomically (tmp + rename), loaded at boot.
The cache is **bound to `member`**: on load, a cache whose `member` differs from `cloud_member` is ignored and deleted.

| Action | Wipes |
|---|---|
| Logout | `cloud_token`, `cloud_member`, `cloud_email`, account recipe cache (share-imported and manual recipes are kept, tagged local) |
| Login as a different account | as Logout first, then login |
| Forget Wi-Fi | `wifi_ssid`, `wifi_pass`, `WiFi.disconnect(true, true)` |
| Forget everything | all of the above + `ble_mac`, settings, all recipes; `nvs_flash_erase` of the namespace + LittleFS format |

Each row is a test (`test_embedded_wipe`): after the action the keys are absent and the cache file is gone.

**No automatic fallbacks between wire variants.** Revision 1 retried a failed call with another encoding;
after an arbitrary failure that repeats a bad login (lock-out risk) or discards a usable session.

| Failure (`CloudErr`) | Behaviour |
|---|---|
| `Time` | "Clock not set" — SNTP retried; RTC used if valid. No TLS attempt |
| `Network` | Use cached recipes, banner "offline — last sync <date>". Token untouched |
| `Tls` | "Secure connection failed" (distinct from offline). Token untouched. Never downgraded |
| `Http{status}` | "xBloom replied <status>". Token untouched |
| `Format` | "xBloom sent a reply we could not read" (captive portal etc.). Token untouched |
| `Rejected` on login | Show server `info`, stay on login; nothing stored; **no second attempt of any kind** |
| `Rejected` on list | Session marked *suspect*, cache kept, one prompt to re-login. The stored token is deleted only after a later successful login replaces it, or on Logout |
| `Shape` (missing `list` mid-walk, page cap, missing token) | Discard that walk, keep the previous complete cache, name the partition |
| Unmappable row | Row listed as unsendable with the reason where it has a name, otherwise counted: "N recipes could not be read" |

Trying the other wire variant (encrypted login, raw Base64) is a bench action in M6, taken only when the
default has been diagnosed as a format incompatibility (e.g. `Rejected` with a parameter/format `info` while
the same credentials work in the official app). The variant that works is then the compiled default; the
product never probes at run time.

Fallbacks when cloud login is impossible (all end in the same `RecipeStore`):
1. **Cached list** from the last successful sync (works with no network at all).
2. **Share-link import** via the web page: paste `https://share-h5.xbloom.com/?id=…` or the bare id →
   `RecipeDetail.html` (public, no login). The id is an opaque server token; keep it verbatim (URL-decoded once).
3. **Manual recipe JSON** pasted/uploaded on the web page (our compact schema; also the dev path
   to convert `refs/xbloom-ble/recipes/*.yaml`).
4. **Built-in samples**: the three example recipes from `refs/xbloom-ble/recipes/` compiled in, so
   BLE can be exercised before any cloud work exists.

---

## 6. Wi-Fi and credential provisioning

No secrets in the repo **and none in any firmware image**. The xBloom password may enter the device by
exactly two routes, both local:

1. **SoftAP captive portal (primary).** First boot (or Settings → Setup): AP `xbloom-screen-XXXX` with a
   random WPA2 passphrase generated per session; the screen shows SSID, passphrase and a Wi-Fi QR code
   (`lv_qrcode`), then the URL `http://192.168.4.1`. `DNSServer` answers everything (captive). Single page
   (embedded gzip HTML in flash): Wi-Fi scan list + password; xBloom email + password; share-link import
   box; recipe JSON box; status. Routes `POST /api/wifi`, `/api/login`, `/api/import`, `/api/recipe`,
   `GET /api/state`. The credential routes (`/api/wifi`, `/api/login`) are **registered only on the SoftAP
   interface** and check that the request arrived on 192.168.4.1 from the AP subnet. The link is WPA2 with a
   one-session passphrase; inside it the page is plain HTTP, which the page says. The portal closes after
   10 min idle or on success; the passphrase is never reused. Limits: one station, the portal is not
   available while the machine is non-idle (§3).
2. **On-screen keyboard (no phone at all).** Paged keyboard (see "Adaptation" → Touch): SSID picker
   (scan roller) → Wi-Fi password → email → password. Slow but fully stand-alone.

**STA-mode page (`http://xbloom-screen.local`) carries no credentials.** It exists only while "Web setup" is
toggled on in Settings (auto-off after 10 min) and offers share-link import, recipe JSON upload and status.
`/api/wifi` and `/api/login` return 404 there: a PIN over plain LAN HTTP gives no confidentiality, so
revision 1's "login over LAN with a 6-digit PIN" is removed. The PIN shown on the display remains as a
guard against other LAN users pushing recipes; it is a session cookie bound to the client IP, expiring with
the toggle. To change the account or Wi-Fi later, the user re-opens the SoftAP portal or uses the keyboard.

**Password lifetime (what "used once and discarded" means concretely):**

- One owner: a static `CredentialSlot { char email[96]; char password[128]; }` guarded by a mutex. The
  portal handler and the keyboard screen write into it directly; the `Login` queue message carries no data.
- The Net task builds the login JSON in one fixed buffer, sends it, then `mbedtls_platform_zeroize`s the
  slot's password, the JSON buffer and the HTTP body buffer — on success, failure and every early return.
- The `lv_textarea` is in password mode and its buffer is overwritten before the object is deleted. The
  portal reads the POST body through a raw-body handler into a fixed buffer, not via `server.arg()`, so no
  `String` copy is made by our code.
- **Honest limit:** copies made inside the core's `WebServer`/lwIP/mbedTLS buffers are outside our control;
  freed heap may hold residue until reused. We wipe everything we own and say so in the README.
- Logging: release builds use `CORE_DEBUG_LEVEL=0`; our own log macros never take request or response
  bodies, tokens, emails or passwords (enforced by a lint grep in CI); the raw-frame debug view is BLE only.
- Tests: wrong-password path, success path and abort path each leave the slot and buffers zero
  (`test_embedded_creds`); a search of the built `firmware.bin` for the test password string finds nothing.

**Dev convenience** is limited to Wi-Fi: optional gitignored `include/secrets.h` with `XB_WIFI_SSID` /
`XB_WIFI_PASS` only, compiled in solely by the separate `[env:dev]` (which extends the board env and adds
`-D XB_DEV_SEED`), seeding NVS when empty. An `[env:dev]` image contains the Wi-Fi password and must not be
distributed; the default env ignores `secrets.h` entirely. Revision 1's `XB_EMAIL` / `XB_PASSWORD` are
removed: a compiled-in password is recoverable from the image. `include/secrets.example.h` is committed.

---

## Design references

The UI borrows its **visual language** from two sources; nothing is copied pixel-for-pixel.

- **[XBRW-UI]** `refs/XBRW` (XBRW++ app): `constants/colors.ts`, `constants/dotIcons.ts`, `constants/motion.ts`,
  `tamagui.config.ts`, `components/{RecipeCard,PourGlyph,MachineDot,DotBloom,BrewFigures,BrewStageRung,BrewTrace,BrewNowCard}.tsx`,
  `app/{index,brew}.tsx`, `public/landing/{tokens.css,site.css}`, `public/landing/screenshots/{home,brew,stages}.jpg`.
- **[XB-APP]** official *xBloom Coffee* app, TBDx Inc. — App Store id **6473127142**, bundle / Google Play
  package **`com.xbloom.tbdx`**, v2.2.6 (2026-10-21), Lifestyle. Source: the 8 App Store listing screenshots
  (`itunes.apple.com/lookup?id=6473127142`) + listing text. The Play details page and the appllama
  library had no usable data for this app (appllama: 0 hits for "xBloom"), so **[XB-APP] colours below
  are eyeballed from JPEG screenshots — approximate, not official tokens.** These are external observations made
  while planning: nothing under `refs/` records the app version or its colours, so [XB-APP] is inspiration only
  and no [XB-APP] value is used in `theme.h`.

### Taken from [XBRW-UI] (primary: palette, type, instrument look)

| Token | Hex | Use here | Source |
|---|---|---|---|
| `base` | `#000000` | every screen background (true black = AMOLED pixels off) | `colors.ts palette.base`, `tokens.css --base` |
| `surface` / `raised` | `#101010` / `#161616` | sheets, cards, pills | `palette.surface/raised` |
| `line` / `control` | `#262626` / `#2E2E2E` | hairlines, unfilled arc track / tappable small controls | `palette.line/control` |
| `text` / `dim` / `muted` | `#FFFFFF` / `#A3A3A3` / `#6E6E6E` | primary / secondary text / disabled + decorative only (`muted` fails AA as text) | `palette.*` |
| `success` / `warn` / `danger` / `info` | `#5DDC8A` / `#F0C24A` / `#FF6B5E` / `#7FB4FF` | link ready, armed-OK / connecting, paused, low water / errors, Cancel / informational | `palette.*`, `MachineDot.tsx:65-76`, `brew.tsx:764-779` |
| `dangerFaint` | `#8A625E` | "machine not there" (not an error) | `palette.dangerFaint` |
| accents (coffee) | `#9FC3F0 #F0B98E #F0A0AB #B4D6A8 #97D8C4 #BDB2E8 #A6D6E8 #E7A9C9` | per-recipe accent | `colors.ts accents.coffee` |
| accents (tea) | `#CFD6A3 #DCC194 #D9CF9A #E0AEA6` | tea recipes (listed, unsendable in v1) | `accents.tea` |
| on-accent ink | `#0C0C0C`, labels black @ 65 % | text on an accent-filled card/button | `colors.ts onAccent` |

- **Accent rule:** one accent per recipe, used for that recipe's card fill, progress arc, active pour and primary
  button. Cloud `theColor` is snapped to the nearest palette accent (as `library/cloud/accentMatch.ts`); missing →
  `accents.coffee[tableId % 8]`. Amber (`warn`) is reserved for "machine stopped/paused" and never used as an accent.
  The cup-weight series uses the accent's complement (`colors.ts cupLineFor`, ported). XBRW's brand magenta
  `#FF007F` is *its* identity and is not used.
- **Typography:** two voices, as XBRW — a **dot-matrix face (Doto Bold/ExtraBold)** for numerals, units and
  UPPERCASE micro-labels with wide tracking (`DotMatrixText.tsx`; 11 pt labels / 18 pt values in `RecipeCard.tsx:62-75`),
  and a **sans (Inter 700)** for recipe names (`tamagui.config.ts createInterFont`, `RecipeCard.tsx:382`).
- **Iconography:** hand-drawn **9×9 dot-matrix bitmaps** (`dotIcons.ts`; e.g. brew, back, close, refresh, settings as
  two faders, success, error) and 9-unit pour glyphs: centred = bullseye, circular = ring, spiral = 2-turn spiral,
  agitation mark (`PourGlyph.tsx`). Link state is a dot glyph coloured success/warn/dangerFaint (`MachineDot.tsx`).
- **Recipe card:** accent-filled rounded card; sans-bold name in dark ink; row of `DOSE · RATIO · GRIND` micro-label
  over dot-matrix value; cumulative-volume "staircase" pour profile as a watermark (`RecipeCard.tsx`, `PourProfile.tsx`, `home.jpg`).
- **Brew visuals:** three big figures `WATER` (accent) `CUP` `TIME`; numbered stage rungs `01 ◎ 91° ▮▮▯ 74/110 ml`
  with hatched pause segments; status line `POURING · SPIRAL · 91°`; outlined danger `CANCEL`; dotted progress ring
  that lights dots with **floor** rounding (`DotBloom.tsx litCount`) (`brew.tsx`, `BrewFigures.tsx`, `BrewStageRung.tsx`, `brew.jpg`).
- **Motion:** 120 ms feedback, 240 ms transitions, 400 ms only for ceremonies (send/armed) (`motion.ts DURATION`).

### Taken from [XB-APP] (secondary: recipe tile idiom, live-view idiom, machine mirroring)

- **Look:** dark UI — near-black background (~`#0B0B0B`), charcoal cards (~`#1C1C1E`), white sans text, grey
  secondary (~`#8E8E93`); the only colour is the pastel recipe tile. White-filled pill = selected segment.
- **Recipe tile:** pastel square (blue ~`#A9BEE8`, peach ~`#E8C4A0`, pink ~`#E8A9AE`, olive ~`#D9D6A0`, sage ~`#C9D6A8`,
  lilac ~`#B5A9E0`) with brewer type top-left (`XPOD / OMNI / OTHER`) and the **pour count as a huge tone-on-tone
  numeral**; beside it name + one meta line `1:16 · 240 ml | 15 g | 5 Pours`. Detail: `Dose / Grind Size / RPM` triple
  and a "Pours" bar strip (ml above, pattern glyph + temp below, `Bloom, Pour 2…`). These pastels are close to XBRW's
  accents, so we use the XBRW hex values only.
- **Live view:** title = recipe name; dot-matrix `time` + `weight` readouts mimicking the machine's own LED display;
  3-step phase track (grind → brew → done) with dot glyph knobs; `POURS 2/5` + `01'03"`; chart legend Water = blue
  (~`#6F8FE8`), Coffee = orange (~`#D9906A`).
- **Machine mirroring:** the Studio's front panel itself is dot-matrix — which is why Doto is the right numeral face
  and why the Approve screen can depict "press the knob" with dot glyphs.

### Adaptation to the 466×466 round AMOLED

- **Geometry:** centre (233,233), R = 233. Safe **inscribed square 329×329** (x,y ∈ 68…397) for text blocks; rows
  nearer the centre may be wider (chord = 2·√(233² − dy²): 400 px at dy = ±120, 329 px at ±165). Nothing interactive
  outside R = 205. Rim band R 205…229 is reserved for arcs (4 px inset from the glass edge).
- **Circular progress replaces linear widgets:** XBRW's stage rungs / [XB-APP]'s phase track and bar strip become one
  **segmented rim arc** (`lv_arc`/`lv_meter`, 16 px wide, start 135°, sweep 270°, 3° gaps between pours; arc length ∝ ml;
  track `line`, done + active fill = accent, pause = hatched/dim accent, bypass = separate `info` segment). Boot/connect
  use the dotted ring (24 dots, floor rounding). XBRW's line trace is dropped on-device (too small to read).
- **True black:** background always `#000000`; cards use `raised` only where a boundary is needed; accent fills are
  limited to the focused card and the primary button (burn-in + power), no full-screen accent washes.
- **Fonts in LVGL** (8.3, `lv_font_conv`, 4 bpp, compiled into `src/ui/fonts/`):

  | Role | Face | px | Glyph set | Fallback |
  |---|---|---|---|---|
  | Hero numeral (water g, timer) | Doto ExtraBold | 72 | `0-9 : . ' " - /` | built-in `lv_font_montserrat_48` |
  | Values | Doto ExtraBold | 32 | digits, `A-Z`, `° . : / %` | `montserrat_28` |
  | Micro-labels / status line | Doto Bold | 20, UPPERCASE, letter-space 2 px | ASCII 0x20-0x7E + `° ·` | `montserrat_20` |
  | Recipe names, body, errors | Montserrat SemiBold (LVGL built-in, stands in for Inter) | 28 / 20 | built-in Latin; Korean subset per §11 Q7 as `fallback` font | — |

  Doto is not shipped with LVGL: convert `refs/XBRW/assets/fonts/Doto-{Bold,ExtraBold}.ttf` (or the upstream release)
  with `tools/gen_fonts.sh`. No text below 20 px (XBRW's own floor is 11 pt, `library/dotoMetrics.ts`; our panel is
  viewed from further away). If Doto's dots smear at 20 px on the panel (check in M0), micro-labels fall back to Montserrat 20 caps.
- **Icons:** XBRW-style 9×9 bitmaps drawn at 4 px pitch (36 px icon) / 6 px pitch (54 px) as `lv_canvas`/A1 images,
  recolourable; pour glyphs redrawn at 28 px. Our own set is drawn in `src/ui/icons.h`.
- **Touch:** targets ≥ 64 px (XBRW/HIG 44 pt minimum scaled up); primary button = accent pill ≥ 220×72 px inside the
  lower chord; destructive = outlined `danger` pill with hold-to-confirm (the hold **aborts** if the finger slides
  off the pill or lifts early; it fires on completion, not on release); one primary action per screen.
- **Keyboard — documented exception to the 64 px rule.** A 10-key QWERTY row in the 329 px square would give
  ≤ 33 px keys. We use a custom paged `lv_btnmatrix` instead of the stock `lv_keyboard` map: **at most 6 keys per
  row, 3 rows per page** (keys ≈ 52×58 px on the 329–400 px chords around the centre), pages `abc` / `ABC` / `123`
  / symbols via a page key, with space / delete / done on a fixed bottom chord and the text field on the top
  chord. 52 px is below our own minimum, so this is an exception to be **qualified on the panel in M5**
  (a 20-character password entered with ≤ 2 corrections) — and the keyboard stays the secondary path; the portal is primary.
- **Qualified on hardware, not assumed from phone screenshots or tokens** (M0/M5 checklist): legibility of Doto 20
  and `dim` text at arm's length, contrast of `dim`/`muted` on the panel, long and non-Latin recipe names (missing
  glyph → fallback font, never a row of boxes), QR scanability incl. a 4-module quiet zone inside the round mask,
  swipe-back vs list-scroll vs hold conflicts.

### Licensing and trademark rules

**Decision: the firmware links no GPL code, and the project is released under MIT.** Inventory of what is
linked or embedded (to be re-generated from the linker map as `THIRD_PARTY.md` before each release):

| Component | Licence | How it is used | Obligation |
|---|---|---|---|
| Our code (`src/`, `lib/hal`, `lib/xbloom_*`) | MIT | — | — |
| Arduino-ESP32 core 2.0.14 / ESP-IDF 4.4 (incl. mbedTLS, lwIP, FreeRTOS, `spi_master`) | LGPL-2.1 (core) / Apache-2.0, BSD, MIT (IDF parts) | framework | notices; the core's LGPL is satisfied by publishing our source and build recipe |
| LVGL 8.3.11 | MIT | registry | notice |
| NimBLE-Arduino 1.4.3 | Apache-2.0 | registry | notice + NOTICE file |
| ArduinoJson 7.2.1 | MIT | registry | notice |
| SensorLib snapshot | MIT (© 2022 lewis he) | vendored, unmodified | keep `LICENSE` |
| `boards/esp32s3_flash_16MB.json`, pin numbers | MIT (LilyGO repo `LICENSE`) / facts | copied | notice |
| Doto font subsets | SIL OFL 1.1 (© 2024 The Doto Project Authors) | converted, embedded | ship the OFL text |
| Montserrat (LVGL built-in) | SIL OFL 1.1 | embedded | ship the OFL text |
| xbloom-ble (protocol knowledge, translated builders, test vectors) | MIT (© 2026 Janczykkkko) | translated to C++ | notice |

The licences in the registry rows come from general knowledge of those projects, not from re-reading the
downloaded packages; `THIRD_PARTY.md` generation in M0 reads each package's own licence file and corrects this table if needed.

**Not linked, and why:**

- **LilyGO `Arduino_GFX-1.3.7/src/display/Arduino_CO5300.cpp` and `Arduino_DriveBus`** carry `@License: GPL 3.0`
  headers (DriveBus also ships the GPL-3.0 text). Revision 1 vendored the first and would have needed the second
  for the SY6970. Linking either would make the **whole firmware image a GPL-3.0 work**: every binary given to
  anyone would need complete corresponding source under GPL-3.0 including build scripts, an MIT release of
  the firmware would be impossible, and nothing GPL-incompatible could be linked in. We avoid that by writing
  the ~250-line CO5300 driver and the SY6970 register code ourselves (§2). Register addresses, init values and
  pin numbers are facts taken from the datasheets in `refs/lilygo-amoled/information/` and observed in the
  examples; no code from the GPL files is copied or translated, and they are not committed to this repo.
  *Fallback if our driver cannot be made to work in M0:* link the LilyGO driver **and relicense the firmware as
  GPL-3.0-or-later** — an explicit, recorded decision, not a silent one. Newer upstream Arduino_GFX releases also
  have a CO5300 class; their licence and compatibility with core 2.0.14 were not checked here and would be a
  third option to evaluate at that point.
- **XBRW:** `refs/XBRW/LICENSE` is **MIT but scoped to Jesper Hessius's contributions** (UI, design system,
  navigation, tests); `NOTICE` states that everything descending from the two upstream forks — "chiefly the card
  format handling in `library/`" — is **unlicensed, all rights reserved**, and that the app as a whole cannot be
  redistributed. The files do not say which parts of `library/` (`XBloomRecipe.ts`, `library/cloud/`,
  `library/machine/`) are inherited. Therefore: **no source file under `refs/XBRW/library/` is translated or
  copied.** Behaviour described in this plan with an [XBRW] symbol name is implemented independently from
  (a) the documented wire formats and cloud API notes in `docs/machine-integration/*.md`, (b) MIT-licensed
  [BLE-py], and (c) our own fixtures and bench captures. Fixture JSON is synthetic, written by us.
  The design system (colour values, type scale, layout ideas) is re-implemented in C/LVGL; if any design-system
  text is copied verbatim (e.g. `dotIcons.ts` bitmaps, `cupLineFor`), the MIT notice goes in `THIRD_PARTY.md` —
  default is to draw our own icon bitmaps. Do not use the XBRW++ name, wordmark, app icon or brand magenta.
- **Official xBloom:** take visual language only. **No xBloom logo (the serif "xb" mark / wordmark), app icon, machine
  photos/renders, marketing imagery or app screenshots in firmware or repo**; no claim of affiliation. "xBloom" appears
  only as plain text to name the compatible machine; the Boot/About screen says "unofficial — not affiliated with xBloom".

Release checklist: `LICENSE` (MIT), `THIRD_PARTY.md` generated from the link map and font list, licence texts
reachable from the About screen, a source tag matching each published binary. This is an engineering
inventory, not legal advice; the LGPL/GPL reading should be confirmed before distribution beyond personal use.

---

## 6a. Wireless update (XS-10)

- **Partitions: unchanged.** `default_16MB.csv` (flashed `partitions.bin` = build output):
  nvs 0x9000 (20 KB) · otadata 0xE000 (8 KB) · app0/ota_0 0x10000 (6400 KB) · app1/ota_1 0x650000
  (6400 KB) · spiffs 0xC90000 (3456 KB) · coredump 0xFF0000 (64 KB), 16 MB flash. The app is ~4.55 MB
  (69.5 % of a slot), so OTA alternates app0 / app1; NVS is never touched.
- **Window, not a listener.** Settings › WIRELESS UPDATE › OPEN UPDATE WINDOW opens `Scr::Ota`; the
  Net task (`src/net/ota.*`) joins the saved Wi-Fi and runs ArduinoOTA (espota, UDP 3232) +
  mDNS `xbloom-screen.local` (`_arduino._tcp`) for 10 min, until the screen is left, after 5 wrong
  codes, or after a successful upload. Refused (`app/ota_gate.h` in the UI, `radio::tryStartPortal`
  in the Net task) while brewing / paused, while our SEND stages or sits armed, while the machine
  holds the radio, without Wi-Fi, or with Wi-Fi / web setup open. While open, loads are refused and
  the machine link is dropped (the web-setup radio rule); it reconnects when the window closes.
- **Auth.** An 8-symbol code (32-symbol alphabet, 40 bits) from `esp_random`, stored in its own NVS
  namespace `xbota` / key `code` (`app/ota_secret.*`), shown on the screen as `ABCD-EFGH`, NEW CODE
  regenerates it. ArduinoOTA challenge-response over MD5(code): the code never crosses the air.
- **Safety.** `Update` checks the MD5 and the image before switching the boot slot; a failed or cut
  upload leaves the running app. The bootloader has rollback (`CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE`);
  `verifyRollbackLater()` keeps Arduino from confirming a fresh app at once — the UI task confirms
  it after 20 s of running (`ota::markValidIfPending`), a crash before that boots the previous app.
  The confirmed new build then advertises `_xbloom._tcp` (TXT `elf` = first 8 bytes of its ELF
  SHA-256) for 90 s so `tools/xb-ota-push.py` can tell it came back.
- **USB after OTA:** the device may be running app1. A USB flash must include `0xe000 boot_app0.bin`
  (resets otadata to app0) with the app at 0x10000, or the older OTA app in app1 keeps booting.

## 6b. Disconnect for the phone app (XS-11)

The machine takes one BLE central at a time, so the official xBloom app cannot connect while this
device holds the link. Settings › MACHINE › DISCONNECT MACHINE (머신 연결 해제) pauses us
(`xb::UserPause`, `lib/xbloom_proto/src/xb_userpause.h`; applied in `src/machine/machine_task.cpp`):

- **Pause:** the link is dropped and scanning / auto-reconnect stop (`LinkUi::Paused`; Home,
  Status, Settings show DISCONNECTED / 연결 해제됨). Refused only while our own SEND is staging.
- **Armed recipe:** just disconnected — no 40519 / 8022 / any frame; the recipe stays on the
  machine for the phone or the machine's button.
- **RAM only:** a restart / power cycle starts unpaused and reconnects as before. No NVS key.
- **Resume (user only):** Settings RECONNECT (다시 연결), Detail's RECONNECT pill, the Home
  pull-down (a pull while paused *is* the reconnect) and the Home long-press, FORGET / RE-PAIR.
- **SEND / REPLACE while paused:** refused with "Reconnect first" (먼저 다시 연결해 주세요) — no
  auto-reconnect, no XS-5/XS-7 pre-send recovery. Detail's primary pill reads RECONNECT; one tap
  resumes the link, then the user taps SEND. Leave-cancel while paused: nothing sent, no scan.
- **With the OTA window / Wi-Fi setup:** their temporary radio drop is separate. Their "closed"
  system reconnect (`MachineCmdType::Connect`) never clears a user pause and never sets one: paused
  stays paused, unpaused reconnects as before.

## 6c. Board-side GitHub release update (XS-13 phase 2)

Settings › Wireless Update › Check for update checks GitHub on demand and asks for confirmation
before installing on `t_rgb_21`. The Net task holds the update radio guard from the check through
confirmation, streams to the inactive slot, then selects it only after validating the manifest
size, SHA-256 and ESP image. The local upload, rollback and 20-second health check use their
existing paths. See [deployment and trust details](docs/SELF_UPDATE.md).

## 7. UI (LVGL 8.3, 466×466 round)

Visual system: see **Design references** above (tokens, fonts, icons, geometry). Summary of the rules every
screen follows: background `#000000`; text `#FFFFFF` / `#A3A3A3`; content inside the inscribed 329 px square or as
arcs in the rim band; min touch target 64 px; exactly one accent (the selected recipe's, else neutral white) used
for the rim arc, the focused card and the primary pill; `success/warn/danger` only for state. Dot-matrix (Doto) for
numerals + UPPERCASE micro-labels, sans for names. One `lv_obj` screen per view, built lazily, deleted on leave
(except Home/Recipes). All colours/fonts come from `ui/theme.{h,cpp}` — no literals in screens.

Navigation: tap = select; **swipe right = back**; swipe up/down scrolls lists; long-press = secondary
action; BOOT button short = back/wake, long (3 s) = Settings. During a brew, back is disabled
(only the explicit Cancel control).

| Screen | Content | Key interactions |
|---|---|---|
| **Boot** | Black screen; our own dot-matrix mark (a 9×9 "bloom" glyph — **not** the xBloom logo) + Doto wordmark `XBLOOM-SCREEN`; 24-dot rim ring lighting up per step ([XBRW-UI] `DotBloom`); Doto 20 step label `DISPLAY → STORAGE → WI-FI → BLE`; "unofficial" footnote in `dim` | — |
| **Setup: Wi-Fi/Login** | White QR on a `raised` rounded square (≤ 230 px, centred); Doto micro-labels `SSID` / `PASS` above sans values; white pill "Use keyboard instead" ([XB-APP] white selected-pill idiom); the keyboard is the paged 6-per-row layout (see "Adaptation"); progress dots on rim; server error in `danger` | choose path; notes in `dim`: "unofficial API", "token stored on this device" |
| **Home** | Centre: 54 px dot-glyph link icon coloured `success` (ready) / `warn` (connecting) / `dangerFaint` (not found) as [XBRW-UI] `MachineDot`; below it the machine state word in Doto 32 caps (`READY`, `BREWING`, `NO WATER`) and model/mode in sans `dim`. Rim: thin full ring in the same state colour (`line` when idle). Top chord: Wi-Fi · account · battery as 36 px dot icons. Bottom chord: accent-less white pill **RECIPES** (primary) + 64 px dot-icon button **status** | tap Recipes; long-press centre = reconnect |
| **Recipe list** | Vertical snap-scroll carousel of **accent-filled cards** (card ≈ 330×150, radius 28; neighbours scale to 0.8, fade and follow the circle — `lv_example_scroll_6` technique). Card = [XBRW-UI] `RecipeCard` + [XB-APP] tile: sans-bold 28 name in ink `#0C0C0C` (2 lines max); row `DOSE 15g · RATIO 1:16 · GRIND 53` as Doto micro-label over Doto 32 value; brewer tag `XPOD/OMNI/OTHER` top-left in Doto 20; **pour count as a large tone-on-tone numeral** (black @ 15 %) on the right, replacing XBRW's staircase watermark. Badges (grinder off, bypass (not sent), tea, Original (view-only), unsendable + reason) = small `key`-style dark chips; unsendable cards are `raised` grey instead of accent. Pull past top = Sync | tap centre card → Detail; rim arc (accent of the centred card) shows list position |
| **Recipe detail** | Rim: **pour ring** — one segment per pour (length ∝ ml, 3° gaps, accent fill; bypass segment in `info`), i.e. [XB-APP] "Pours" bar strip bent round the bezel. Centre top: name (sans 28, white) + brewer tag. Middle: three figures `DOSE` / `GRIND` / `RPM` ([XB-APP] detail triple) and a second row `RATIO` / `WATER` / `TIME`, Doto micro-label + Doto 32. Swipe up → pour table rows `01 ◎ 45 ml 91° ⏸30` with [XBRW-UI] pour glyphs (bullseye / ring / spiral, agitation mark); tapping a ring segment highlights its row | Bottom: accent pill **SEND TO MACHINE** (ink text); swipe right back |
| **Send / Approve** | Sending: recipe name small on top; 24-dot rim ring advancing through Connecting → Handshake → 1/3…3/3 with Doto step label (400 ms "ceremony" easing). **Armed:** rim ring pulses in accent (1.2 s breath, floor 35 % as `DotBloom`); centre dot-matrix pictogram of the machine's knob row with the one to press lit; Doto 32 `APPROVE ON MACHINE`; under it the meta line `15g · 1:16 · 240ml` in `dim`, plus `GRINDER OFF` / `NO BYPASS` chips when they apply. **No control on this screen starts the brew** — the only start is the machine's own button. **Ambiguous load:** `warn` ring, `CHECK THE MACHINE` (§4.5) | outlined `danger` pill CANCEL (hold) → cancel flow of §4.5: `CANCEL REQUESTED` → `CANCELLED` / `NOT CONFIRMED`; auto-advance to Brew on `0x1E/0x22`/40502 |
| **Brew progress** | Rim: segmented **water arc** (270°, 16 px) = water dispensed / total; completed pours solid accent, active pour filling, pauses hatched/dim, future `line`, bypass in `info`; a small complement-coloured tick ([XBRW-UI] `cupLineFor`) marks cup weight on the same scale. Centre: Doto micro-label `WATER` + **Doto 72 numeral** in accent with `g` unit — the stream is a mass, §4.7 (tap toggles to `CUP` g in white) — the [XB-APP] live view's LED readout. Above: recipe name (sans 20, `dim`, 1 line). Below: `TIME 1:22` and `POURS 2/5` side by side (Doto 32, as [XB-APP] `POURS 2/5 · 01'03"`); status line in accent Doto 20 `POURING · SPIRAL · 92° TARGET` / `GRINDING` / `PAUSED` (warn, only when the machine reports it) / `DRAWDOWN` ([XBRW-UI] `BrewNowCard`). Estimates carry `~`; after a gap, stage and time show `–` until re-observed; no temperature claimed beyond the set-point (§4.7) | bottom outlined `danger` CANCEL (hold 1.5 s, ring fills; slide-off or early lift aborts) → requested/confirmed states of §4.5. No pause/resume controls |
| **Done** | Shown only for an observed terminal event (otherwise `BREW ENDED — NOT OBSERVED`, neutral). Rim ring fully lit in accent, then settles to `success`; dot `success` glyph; Doto 32 `ENJOY`; three figures `WATER` / `CUP` / `TIME`; `dim` hint "lift the cup" | tap → Home (auto when state → idle) |
| **Machine status** | Scrollable list of rows inside the square, [XBRW-UI] settings-row style: Doto micro-label left in `dim`, value right in white (Doto for numbers, sans for text), `line` hairlines. Rows: link + RSSI, state, firmware, model, mode (Pro/Auto, drawn as the [XB-APP] two-segment pill, read-only), water ok/low (`warn`) + source, grinder dial, units, last error (`danger`); last raw frames (debug) | pill REFRESH with "beeps" caption |
| **Settings** | Same row style; toggles as [XB-APP] white-selected segmented pills; sections titled with Doto micro-labels: Wi-Fi, account (email, logout), sync now, web setup toggle + PIN, machine (forget/re-pair), no-battery mode, brightness, sleep timeout, show Original recipes (view-only), forget everything, about/versions/licences (MIT/OFL notices, "not affiliated with xBloom") | |
| **Error overlay** | Scrim `rgba(0,0,0,0.62)` + `surface` disc; 54 px dot `error` glyph; headline in `warn` (blocked/recoverable: no water, no beans, phone app holding the link) or `danger` (failed: gear error, dose/water mismatch, load not armed, cloud errors) per [XBRW-UI] `brew.tsx:384`; sans 20 cause text; BLE drop mid-brew is a non-modal `warn` rim + "machine continues; reconnecting…" | white pill RETRY / text DISMISS |

App-level state machine: `Boot → (no recipes & no Wi-Fi ? Setup : Home)`; BLE auto-connect runs in
the background from Home; `LoadRecipe` is enabled only when link = Ready, MTU ≥ 78, the radio arbiter is idle and
the last observed machine state ∈ {`01`,`41`} (re-verified fresh inside the load, §4.5). No screen, gesture, button
mapping or setting anywhere in the UI starts a brew.

---

## 8. Project layout

```
platformio.ini   boards/esp32s3_flash_16MB.json   data/{x509_crt_bundle.bin,README.md}
LICENSE (MIT)  THIRD_PARTY.md  docs/build-lock.md
include/  lv_conf.h  pins.h (pin numbers)  secrets.example.h  [secrets.h gitignored, Wi-Fi only, env:dev only]
lib/
  SensorLib/                 vendored MIT snapshot (unmodified, LICENSE + VENDORED.md). No Arduino_GFX, no DriveBus
  xbloom_proto/              PURE C++17, builds natively: crc16, frame, commands (allowlisted set only —
                             no commit/pause/resume builders), recipe, validate, blob, notify, machine_info,
                             brew_tracker, load_fsm (pure, timing injected)
  xbloom_cloud/              PURE C++ + ArduinoJson, builds natively: rsa_chunks, base64, forms,
                             map_recipe, recipe_codec
  hal/                       co5300 (own QSPI driver on spi_master) + LVGL flush/rounder, touch, sy6970 (own), battery, rtc
src/
  main.cpp                   task + queue creation
  app/      events.h  app_state  settings (Preferences)
  app/      radio_arbiter  credential_slot
  machine/  ble_link (NimBLE scan/connect/notify; the ONLY writeValue call, behind the allowlist)  machine_task
  net/      wifi_mgr  portal  cloud_client (HTTPS + mbedTLS)  recipe_store  net_task
  ui/       ui_task  theme (design tokens)  icons.h (9×9 dot bitmaps)  fonts/ (Doto subsets)  nav
            widgets/{round_list,recipe_card,pour_ring,progress_arc,dot_ring,figure}
            screens/{boot,setup,home,recipes,detail,approve,brew,done,status,settings,error}
test/       test_native_{crc,frames,blob,validate,allowlist,load_fsm,notify,brew_tracker,cloud_map,cloud_pages,rsa_chunks}/
            fixtures/ (committed, sanitised, each labelled captured | derived | synthesized; README with ref revisions)
            test_embedded_{smoke,rsa,creds,wipe}/ (on-device)
tools/      gen_vectors.py (dev-only: refs/xbloom-ble protocol.py → candidate vectors; CI never needs refs/)
            gen_ca_bundle.sh  rsa_roundtrip.py  embed_html.py  yaml2recipe.py  gen_fonts.sh (lv_font_conv)
            check_forbidden_opcodes.sh (CI grep, §0)
```

---

## 9. Testing strategy

### 9.1 Native (`pio test -e native`) — no hardware, runs in CI

**Fixture provenance.** Every vector is committed under `test/fixtures/` (CI never reads the gitignored
`refs/`) and carries one label:

- **captured** — bytes recorded from a real machine or the official app, as quoted by a ref (HCI capture,
  hardware log). The only kind that validates a protocol claim.
- **derived** — produced by running a ref's code (`tools/gen_vectors.py` over [BLE-py] `protocol.py`). It
  proves we match *that implementation*, nothing more. A derived vector can never validate a point where we
  deliberately deviate from the ref that generated it (ratio ceiling, independent pattern/vibration bytes).
- **synthesized** — written by us from the documented format (all cloud JSON, the info blob, timelines).

`test/fixtures/README.md` pins the reference revisions (commit hashes of the three `refs/` checkouts) the
derived vectors came from. Vectors below marked † are captured according to the cited ref test; the rest
are derived unless stated.

| Vector | Hex | Origin |
|---|---|---|
| CRC check | `crc16("123456789") = 0x2189` | `test_crc16_kermit_known_vector` |
| A4 handshake | `580101a41f1400000001b900000001000000bdd1` | `build_session_start`; identical in [XBRW] §D |
| 56 status query | `580101561f0c00000001c015` | `build_status_query` |
| A6 dose 16 | `580101a61f1800000001000000000000000010000000088c` | `build_load_frames` |
| A8 110/90 | `580101a81f14000000010000dc420000b44221a1` | `build_load_frames` |
| 41 "simple" (16 g, grind 62; 35 ml/90°/40 s + 115 ml/90°/5 s, spiral, rpm 100, 3.0) | `580101411f1f0000000110235a0200d800641e735a0200fb00001e3e5e25bb` | `RECIPES["simple"]` |
| 41 "over_127ml" (18 g, grind 75; 45 ml agit + 235 ml @3.2) | `580101411f2300000001142d5c0202e2005a1e7f5b02006c5b0200fb0000204b9c5ec0` | `RECIPES["over_127ml"]` |
| Cancel † | `580101479e0c00000001553e` | `test_commit_start_cancel_frames_match_capture` |
| **Forbidden (negative fixtures)**: commit †, pause, resume | `580101421f0c000000017fcf`, `580101469e10000000010100000065db`, `5801014c9e100000000101000000edcc` | Used only to prove `BleLink::write` **refuses** these exact bytes and that no builder can produce them |
| Info request | `580101499e0c0000000174b8` | derived with the unified builder |
| Mode Pro (type-2 framing check) | `580102f72c1000000001000000002a90` | `test_set_mode_pro_byte_exact` |
| Status armed / idle / awaiting † | `580207571f10000000c11f000000ce5e` / `…c1010000002d33` / `…c11e0000007542` | `test_golden_captured_frames` |
| ACKs | `580207a61f0c000000c12b8f`, `580207411f0c000000c1ab6a` | same |
| Water 256.0 g / cup 226.45 g | `5802074b9e10000000c100007a480000` / `580207155010000000c12d7262430000` — the Python tests zero the CRC bytes (`test_telemetry.py:85,132`). Used two ways: as **rejection** tests through the full receiver (bad CRC → dropped), and, with the CRC recomputed by us (*synthesized*), as decode tests through the full receiver | `test_scale_end_of_brew_values` |
| Two frames in one notification † | `580207fe2c10000000c19132785667745802074b9e10000000c100000000fd32` | [XBRW] ble-protocol.md "more than one frame" — also the fixture for the **binary** mode event 11518 |
| Info blob, Easy mode | 59-byte payload with ASCII `"91327856"` at 51–58 (*synthesized*; serial `J15ABC123456` placeholder) | format per [XBRW] ble-protocol.md; a second fixture with 58 bytes must decode to Unknown |

Test groups:

- **Safety:** allowlist table contains exactly the §4.3 codes; `BleLink::write` (native build with a fake
  transport) refuses the three forbidden frames and any allowlisted code in the wrong state; load frames are
  exactly `A4,A6,A8,41|44`; **load FSM scripts**: happy path; no fresh idle → zero staging writes; missing
  `A6` ACK → stop; lost blob ACK → ambiguous, zero further writes; lost final ACK followed at once by a
  physical press (`0x22`, `40502`) → zero writes, tracker takes over; disconnect at every step; non-idle
  state mid-load. Each script asserts the complete list of written frames.
- **Cancel:** requested → confirmed on idle; no confirmation → one retry with the alternate form → not
  confirmed; link loss → unknown outcome. Never "cancelled" without an observed idle.
- **Blob (independent vectors, hand-computed from the documented layout, not generated by [BLE-py]):**
  pours of 127 / 128 / 254 / 255 ml (0, 1, 1, 2 lead chunks: remainders 127, 1, 127, 1); center with
  vibration none/before/after/both (`00 00`, `00 01`, `00 02`, `00 03`); rpm only in the first pour; no-grind
  → opcode 8004 + tail `FE`; **ratio where ceiling ≠ rounding: 16 g / 245 ml = 153.125 → `0x9A` (154), not
  153**; 18 g / 250 ml → 139; ratio > 255 → rejected; segments > 255 B → rejected. (REVIEW.md's example,
  16 g / 241 ml, gives 151 under both ceil and round — 150.625 — so it is not used.)
- **Validation:** each row of the §4.4 table, incl. NaN, zero/negative ml, 13 pours, flow conversion done once.
- **RX:** notification splitting, header/`LEN`/status/CRC rejection, `LEN` larger than the notification
  (MTU truncation), corrupt `LEN` in the first of two packed frames, 16-bit dispatch, scale sanity filter;
  MTU 23 and MTU 77 → link unsupported; saturated `bleRx` → `rxOverflow`, state Unknown, no control frame
  evicted; zero-CRC samples rejected.
- **Info / mode:** ASCII mode at 51–58, 58-byte payload → Unknown, binary mode event decoded separately,
  serial masked in every output including the debug ring.
- **`BrewTracker`:** scripted timelines (*synthesized* from the sequences documented in [XBRW]
  ble-protocol.md: 6-pour brew, grinder positioning, bypass, ~20 s grinding silence) plus missed start,
  missed done, dial start, early auto-tare, transient `0x0C` mid-pour (brew survives), `0x0C` before water
  (blocked), duplicate terminal events (one `BrewDone`), completion during a disconnect.
- **Cloud mapping** (*synthesized* JSON): grinder — flag omitted with positive size → off; flag 2 → off;
  size missing → off; size 81 → off; each asserted **through to opcode 8004 and tail `FE`**; flag 1 size 53
  → 8001; BP 99.4 → 99 with chip; pattern 1/2/3 and unknown → unsendable; vibration flags; bypass
  on/off/implausible and "not sent" acknowledgement flag; tea; Original → view-only;
  `pourDataJSONStr` vs `pourList`; decimals like `18.00`; missing fields.
- **Cloud paging / envelopes:** bare-row list vs wrapped detail; both partitions; missing `list` on page 1
  (empty) vs mid-walk (error) per partition; exactly full final page then `[]`; page cap; second partition
  fails → previous cache kept; error classification for each `CloudErr`; token round-trips byte-identical
  (`%2F` preserved); no call is ever repeated with another encoding.
- **Other:** CRC; frame build/parse round-trip; RSA chunker with fake block cipher; Base64; auth form JSON
  compact and field-complete; recipe cache codec round-trip and member binding.

### 9.2 On hardware

- `test_embedded_smoke`: PSRAM size, NVS round-trip, LittleFS mount. `test_embedded_rsa`: encrypt/decrypt
  round-trip with the test key pair (§5.2). `test_embedded_creds`, `test_embedded_wipe` (§6, §5.5).
- TLS: a real handshake to the cloud host succeeds with valid time; fails (and is reported as `Tls`/`Time`)
  with the clock set to 2001 and with an empty trust bundle.
- **Heap/coexistence soak** (§3 thresholds), run at M2, M3, M6 and before release.
- **Outbound-write log** on every hardware session until release; reviewed against the allowlist (§0).
- Manual checklist per milestone: display orientation/offset/colour order, touch axes, MTU log,
  load→armed timing, a water-only run (grinder-off recipe, no beans) before a real brew, link drop
  mid-brew, phone-app contention.
- Optional bench **fake machine** (second ESP32 or Python `bless`): exposes the service, ACK-echoes
  commands, replays a canned brew timeline — UI/FSM work without burning water and beans.
- Cloud: one live login + list against the user's account via the portal; nothing recorded in the
  repo; fixtures are synthetic.

---

## 10. Milestones

| M | Deliverable | Exit criteria |
|---|---|---|
| **M0** Bring-up | Build gate of §2 (clean, repeat, offline, native separately, `docs/build-lock.md`); own CO5300 driver + LVGL "hello" with expanding rounder + PSRAM buffers; touch; brightness; own SY6970 init incl. `BATFET_DIS`; BOOT button; `THIRD_PARTY.md` from the link map | `pio run` (no `-e`) reproducible; correct orientation/colours/offset, edge single-pixel flushes, touch dots land within 0…465 and release; cold boot ×10 without battery; ≥30 fps list scroll; heap/PSRAM report; no GPL object in the link map. *If the own driver fails: stop and take the recorded GPL decision ("Licensing"), do not drift into it* |
| **M1** Protocol core | `lib/xbloom_proto` incl. allowlist, validation, load FSM, tracker + all native tests of §9.1 | `pio test -e native` green; forbidden-opcode CI check green |
| **M2** BLE link | NimBLE scan/connect/MTU/subscribe, session start rule (§4.5), info blob, state + weight stream on a debug screen; `bleRx`; radio arbiter; **first coexistence soak** (BLE connected + Wi-Fi STA + TLS fetch + redraw) | Stable 30 min idle link; reconnect after machine power-cycle; negotiated MTU logged and ≥ 78; §3 thresholds hold; `rxOverflow == 0`; machine reports state after `A4` without `8022` (or the rule is revised) |
| **M3** Load & approve | Built-in sample recipes → Detail → Send → Armed → Approve screen; cancel (both wire forms qualified); ambiguous-load screen; `A8` per vessel; center-pour encoding check; second soak with portal up | Machine arms 10/10 from fresh idle; **§0 gate: staged recipe inert 10 min unattended across navigation / reconnect / reset, then brews from a physical press; write log shows only allowlisted codes**; cancel confirmed by observed idle in Armed and mid-pour (water-only run) |
| **M4** Brew progress | `BrewTracker`, Brew/Done screens, error overlays, gap handling | Full real brew tracked: stages, water (g) arc, time; survives grinding silence, a BLE drop (shows unknown, then recovers) and a dial-started brew |
| **M5** Provisioning | NVS settings, SoftAP portal + QR (credential routes AP-only), STA + SNTP, paged on-screen keyboard, credential slot + wipe tests, `[env:dev]` Wi-Fi seed | Fresh device → on Wi-Fi without reflashing; keyboard qualification (20-char password, ≤ 2 corrections); `/api/login` unreachable over STA; no password string in `firmware.bin` |
| **M6** Cloud | RSA (round-trip test) + login + paged list (both partitions) + mapping + member-bound atomic cache; share-id import; manual JSON; error taxonomy | User's recipes appear; survives reboot offline; wrong password handled with no second attempt; failed second partition keeps the old cache; soak thresholds hold during a 20-page sync with BLE connected |
| **M7** Polish | Round recipe list tuning, status/settings screens, dim/sleep, Korean font subset, release checklist ("Licensing") | Release soak: 5 brews, no reboot, no leak, thresholds logged; write log clean |

M1 can run in parallel with M0; M5/M6 are independent of M2–M4 (shared only via `RecipeStore`).

---

## 11. Risks and open questions

| # | Risk / question | Mitigation / how it gets answered |
|---|---|---|
| R1 | Protocol verified only on firmware V12.0D.500; a different firmware may differ | Show firmware; raw-frame debug view; unknown states/events logged, never fatal |
| R2 | Negotiated MTU may be too small (out: long recipes; in: 75-byte info frame) | Log MTU in M2; minimum 78 or the link is unsupported; over-long frames refused, never fragmented (§4.1) |
| R3 | Frame pacing (0.4 s vs 2 s); a lost ACK leaves the outcome unknown | ACK-paced, no replay, fail closed and reconcile passively (§4.5); fixed 2 s gap as the compile-time remedy; measure in M3 |
| R4 | `A8` semantics unknown (cup range vs stage temps); wrong values might affect overflow protection | Constant (110, 90), no runtime override in product builds; qualified per vessel in M3; unqualified vessel types unsendable |
| R5 | Bypass temperature encoding (`×10` vs plain) | Resolved (XS-4): ×10, per XBRW's hardware frame (850 for 85 °C, bypass fired) and HomoLand's APK-decoded `build_a6`; outlet temperature itself not thermometer-measured by any source |
| R6 | Cloud API changes, account lockout, ToS | Read-only calls, low frequency (manual sync + at most once per boot), cache + three fallbacks |
| R7 | Login plain vs encrypted, quoted vs raw Base64 body | [XBRW]'s live-verified forms only; no run-time probing; the alternate variant is a bench build switch (§5.5) |
| R8 | TLS on core 2.0.14: CA bundle + time; internal-RAM pressure with BLE connected | SNTP/RTC before TLS; radio arbiter both directions; budget + thresholds in §3, soaked from **M2**; tracker marks gaps as unknown (weights are cumulative) |
| R9 | Board variant mismatch (1.43 vs 1.75, other LilyGO 1.75 product) | M0 smoke test; panel selected by one build flag |
| R10 | Own CO5300 driver is new code; QSPI flush speed for 466×466 from PSRAM via a bounce buffer | It is small and M0 is its gate; measure; fallback internal 40-row buffers; recorded GPL fallback ("Licensing") |
| R11 | Machine allows one BLE central; the phone app steals/blocks the link | Explicit error text; auto-retry with backoff |
| R12 | NVS stores Wi-Fi password and cloud token unencrypted; residual password copies in buffers we do not own | Stated on the login screen; wipe table (§5.5); password never stored or compiled in (§6); flash + NVS encryption as documented hardening |
| R13 | Build reproducibility | Pins probe-built here (§2); the machine-wide platform is 8.0.0, so the pin matters; M0 build gate incl. offline rebuild; `docs/build-lock.md` |
| R14 | Center pour without agitation: `00 00` ([XBRW]) vs `00 01` ([BLE-py]) | Resolved (XS-4): pattern and vibration are independent bytes in the official app (HomoLand `MACHINE_PATTERN_CODES` / `VIBRATION_CODES`, APK-decoded); BLE-py's captured `00 01` is centre + vibrate-before. Centre pours are sendable |
| R15 | Does the machine report state after `A4` alone, and is `8022` harmless on a running brew? Our session-start rule assumes yes / avoids the question | M2 observation; until then `8022` is never sent into a non-idle or unknown state |
| R16 | LGPL core / licence inventory is an engineering reading | `THIRD_PARTY.md` from the link map; confirm before distribution beyond personal use |
| R17 | Cancel wire form unresolved between refs | Outcome is taken only from observed state; both forms qualified in M3 |
| R18 | The machine's scale step is skipped after our SEND (XS-9) | §4.10 / §4.10.1: our load frames equal the app's; no source has a "select / stop at scale" frame; the scale bit exists only for 11510 presets and the bean step follows `8002` (both forbidden). Only the supervised experiments in §4.10.1 can show otherwise; nothing sent until a source documents a non-start frame |

Open questions for the user (none block M0–M4):

- Q1. Confirm the board label reads *T-Display-S3-AMOLED-1.43-1.75* with the 1.75" H0175Y003AM panel, and whether a battery is attached (SY6970 config).
- Q2. Machine model: xBloom **Studio** (assumed). Do you also own an original xBloom (affects `adaptedModel` default filter)?
- Q3. *(closed in revision 2)* Approve-on-machine is the only start path; the device cannot start a brew.
- Q4. Are your recipes created in your own account (they appear in the list) or mostly opened from share links (need the share-id import path)?
- Q5. *(closed in revision 2)* Bypass is never sent in v1; bypass recipes brew without it after an explicit acknowledgement. Is that acceptable, or should bypass recipes be blocked outright?
- Q6. Tea recipes (`cupType 4`) and Original-model recipes are view-only in v1, and only the session token (not the password) is stored in flash, unencrypted unless flash encryption is enabled — acceptable?
- Q8. Is an MIT release intended (as planned), and is distribution beyond personal use expected? That decides how much weight the licence checklist needs.
- Q7. UI language English only, or Korean too? Korean/CJK recipe names need a font subset (~200–600 KB flash) — include in M7?
