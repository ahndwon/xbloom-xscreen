# xbloom-screen — Implementation Plan

Firmware + UI for the LilyGO T-Display-S3 AMOLED 1.75" (round 466×466) that logs in to the
user's xBloom account, lists their recipes, loads one onto an xBloom Studio over BLE (the user
approves on the machine), and shows machine status and live brew progress.

Sources of truth (paths relative to `refs/`, which is gitignored):

| Tag | Path | Used for |
|---|---|---|
| **[BLE-py]** | `xbloom-ble/xbloom_ble/{protocol,client,recipe,telemetry,cloud}.py`, `README.md`, `docs/REVERSE-ENGINEERING.md`, `tests/` | Framing, load sequence, timings, telemetry, cloud client, test vectors |
| **[XBRW]** | `XBRW/docs/machine-integration/{ble-protocol,cloud-api}.md`, `library/machine/{protocol,commands,Machine}.ts`, `library/cloud/*.ts`, `library/XBloomRecipe.ts`, `constants/machine.ts` | Full command/event table, hardware-verified corrections, live-verified cloud behaviour, `recipeVo` mapping |
| **[LILYGO]** | `lilygo-amoled/libraries/Mylibrary/pin_config.h`, `platformio.ini`, `examples/{Original_Test,lvgl_benchmark}`, `libraries/*` | Pins, panel/touch drivers, toolchain versions |

Where [BLE-py] and [XBRW] disagree, this plan says which one wins and why (§4.9, §5.3–5.5).

---

## 0. Non-negotiable safety invariant

Inherited from `xbloom-ble/CLAUDE.md` and kept verbatim in spirit:

- **Loading a recipe only arms the machine (state `0x1F`). It never brews.** `buildLoadFrames()`
  emits only `A4, A6, A8, 41|44`. A static assert plus a native test rejects `0x42/0x46/0x47/0x4C`
  inside a load sequence (port of `test_load_frames_are_load_only`, `test_load_frames_opcode_order`).
- Default product flow = **load → "Approve on machine" → user presses the machine's button**.
- Remote commit (`0x42`) is an *optional, off-by-default* setting behind a hold-to-confirm
  gesture, in its own function (`Machine::commitBrew()`), never called from the load path.
- `0x9E46` is **never** sent as "start" (see §4.9, C4: it is Pause on real hardware).

---

## 1. Board identification and pin map

**Board:** LilyGO *T-Display-S3-AMOLED-1.43-1.75 V1.0*, 1.75" variant, panel module
**H0175Y003AM** = **CO5300** QSPI AMOLED 466×466 + **CST9217** touch.
MCU ESP32-S3R8, 16 MB QIO flash, 8 MB octal PSRAM ([LILYGO] `README.md` "PurchaseLink", `platformio.ini`
`memory_type = qio_opi`, `boards/esp32s3_flash_16MB.json`).

Pin map — `libraries/Mylibrary/pin_config.h` (Arduino flavour, has `#define H0175Y003AM` active):

| Function | GPIO | Notes |
|---|---|---|
| LCD QSPI SDIO0/1/2/3 | 11 / 13 / 14 / 15 | `Arduino_ESP32QSPI(CS, SCK, D0..D3)` |
| LCD SCLK / CS / RST | 12 / 10 / 17 | |
| **LCD_EN** | **16** | Must be driven HIGH before `gfx->begin()` (`Original_Test.ino:1155`) |
| I2C SDA / SCL | 7 / 6 | Shared: CST9217 (0x5A), SY6970 charger, PCF8563 RTC |
| TP_INT | 9 | FALLING; shared with `PCF8563_INT` (also 9) |
| Battery ADC | 4 | |
| SD CS/MOSI/MISO/SCLK | 38 / 39 / 40 / 41 | not used |
| BOOT button | 0 | Not in `pin_config.h`; `Deep_Sleep_Wake_Up_H0175Y003AM.ino:14` uses `GPIO_NUM_0`. Only user button (+ hardware RST) |

Panel init (from `Original_Test.ino:61-64`, `Lvgl_benchmark.ino:28`):

```cpp
new Arduino_CO5300(bus, LCD_RST, 0 /*rot*/, false /*IPS*/, 466, 466,
                   6 /*col_offset1*/, 0, 0, 0);     // 6-column RAM offset
gfx->Display_Brightness(0..255);                    // LilyGO-patched Arduino_GFX API
```

Touch (from `Original_Test.ino:1200-1216`, `Lvgl_benchmark.ino:55-70`): `TouchDrvCST92xx`
(SensorLib), `jumpCheck()`, `setPins(-1, TP_INT)`, `begin(Wire, 0x5A, 7, 6)`; coordinates are
**flipped on both axes**: `x = 466 - rawX`, `y = 466 - rawY`.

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
   (can drop pixels); we use the expanding form `x1 &= ~1; y1 &= ~1; x2 |= 1; y2 |= 1`.
5. SY6970: without a battery the 5 V rail is unstable unless the battery channel is disabled
   (README "Charging chip"). Init like `Original_Test.ino:1158-1198` (watchdog off, ADC on); add a
   "no battery" setting that disables charging.

---

## 2. Toolchain

Chosen to match what [LILYGO] examples are proven on, so the vendored display stack compiles unchanged.

| Item | Choice | Why |
|---|---|---|
| Build | PlatformIO, `framework = arduino` | requested |
| Platform | **`espressif32 @ 6.5.0`** (Arduino-ESP32 **2.0.14**, IDF 4.4.6) | Exactly [LILYGO] `platformio.ini` / README "espressif32-v6.5.0, esp32_v2.0.14" |
| Board | custom `boards/esp32s3_flash_16MB.json` copied from refs | qio flash + `memory_type = qio_opi` |
| Display | **Arduino_GFX 1.3.7, vendored** from `refs/lilygo-amoled/libraries/Arduino_GFX-1.3.7` | Carries `Arduino_CO5300` with offsets + `Display_Brightness()`; registry 1.3.7 is not guaranteed identical |
| Touch | **SensorLib 0.2.0 snapshot, vendored** (`SensorLib-20240907`, `TouchDrvCST92xx`) | Same as examples |
| UI | **LVGL 8.3.11** (registry, pinned) | Examples use 8.3.5 (`lv_disp_drv_t` API); 8.3.11 is the last 8.3 bugfix. LVGL 9.2.2 is only used by the ESP-IDF example — rejected to keep the proven flush/indev code |
| BLE | **NimBLE-Arduino 1.4.3** (pinned) | Central role, write-without-response, low RAM; known-good with core 2.0.x. (2.x API differs; do not float) |
| JSON | **ArduinoJson 7.x** (pinned exact) | Stream + filter parsing of large `recipeVo` lists, PSRAM allocator |
| HTTPS | `WiFiClientSecure` + `HTTPClient` (core) | CA bundle via `setCACertBundle()` |
| RSA | mbedTLS from the core: `mbedtls_pk_parse_public_key` + **`mbedtls_pk_encrypt`** | `pk_encrypt` signature is identical in mbedTLS 2.x and 3.x (unlike `mbedtls_rsa_pkcs1_encrypt`), so a later core bump does not break it |
| Config / storage | `Preferences` (NVS); LittleFS on the data partition of `default_16MB.csv` | Wi-Fi, token, machine MAC, settings; recipe cache |
| Portal / tests | core `WebServer` + `DNSServer` + `ESPmDNS`; `[env:native]` + Unity | No extra dependencies; protocol/mapping tests on the host |

`platformio.ini` sketch:

```ini
[env:tdisplay_amoled_175]
platform = espressif32 @ 6.5.0
board = esp32s3_flash_16MB
framework = arduino
board_build.arduino.memory_type = qio_opi
board_build.partitions = default_16MB.csv   ; + board_build.filesystem = littlefs
board_build.embed_files = data/x509_crt_bundle.bin
build_flags =
  -D BOARD_HAS_PSRAM -D ARDUINO_USB_MODE=1 -D ARDUINO_USB_CDC_ON_BOOT=1
  -D XB_PANEL_H0175Y003AM
  -D LV_CONF_INCLUDE_SIMPLE -I include          ; include/lv_conf.h
  -D CONFIG_BT_NIMBLE_ROLE_PERIPHERAL_DISABLED -D CONFIG_BT_NIMBLE_ROLE_BROADCASTER_DISABLED
  -D CONFIG_BT_NIMBLE_MAX_CONNECTIONS=1
lib_deps = lvgl/lvgl @ 8.3.11, h2zero/NimBLE-Arduino @ 1.4.3, bblanchon/ArduinoJson @ 7.2.1
test_ignore = test_native_*          ; lib/Arduino_GFX + lib/SensorLib are vendored (refs/ is gitignored)

[env:native]
platform = native
build_flags = -std=gnu++17 -D XB_NATIVE
lib_deps = bblanchon/ArduinoJson @ 7.2.1
lib_ignore = Arduino_GFX, SensorLib, hal, ui
test_filter = test_native_*
```

Offline reproducibility: all versions are exact pins; the two LilyGO-specific libraries are
committed under `lib/`. After one online `pio pkg install` (platform + toolchain + three registry
libs land in `~/.platformio` / `.pio/libdeps`) `pio run` builds offline. If fully air-gapped
builds are required, also vendor LVGL/NimBLE/ArduinoJson into `lib/` (decision deferred, cheap).
**Not verified in the planning environment:** whether PlatformIO and the 6.5.0 platform are already
installed/cached here — first task of M0.

`include/lv_conf.h` (start from `refs/lilygo-amoled/libraries/lvgl-8.3.5/lv_conf.h`): depth 16,
`LV_COLOR_16_SWAP 0` (flush with `draw16bitRGBBitmap`), `LV_MEM_CUSTOM 1` → `ps_malloc/free`,
`LV_TICK_CUSTOM 1` (`millis()`), enable `LV_USE_ARC, ROLLER, KEYBOARD, TEXTAREA, QRCODE, MSGBOX, SPINNER`,
fonts Montserrat 20/28/48 built-in + converted Doto 20/32/72 subsets (see "Design references")
(+ a subset CJK font later for Korean recipe names, §11 Q7).

---

## 3. Architecture and concurrency

Tasks: **UI** (core 1, prio 2, 12 k stack; LVGL + touch), **Machine** (core 1, prio 3, 6 k; session FSM, pacing,
brew tracker), **Net** (core 0, prio 1, 16 k for TLS; Wi-Fi, portal, cloud, recipe store), plus the NimBLE host task (core 0).

- **LVGL thread-safety rule:** only the UI task touches LVGL. No LVGL mutex. Everything else
  communicates by value through FreeRTOS queues:
  - `machineCmdQ` (UI→Machine): `Connect, Disconnect, LoadRecipe{RecipeId}, Commit, Cancel, RefreshInfo, Forget`.
  - `netCmdQ` (UI/portal→Net): `WifiConnect, StartPortal, StopPortal, Login{email,pw}, SyncRecipes, ImportShare{id}, Logout`.
  - `appEventQ` (→UI): discrete events (`LoadArmed, LoadFailed{reason}, BrewStage{i}, BrewDone, SyncDone{n}, LoginFailed{kind}, …`).
  - `machineSnapshotQ` (length 1, `xQueueOverwrite`): POD `MachineSnapshot` ≤10 Hz (link state,
    machine state, water g, cup g, pour index, elapsed ms, info fields). UI polls it in an `lv_timer` (100 ms).
- **NimBLE callbacks** (notify, disconnect) run in the NimBLE host task: they only `memcpy`
  the notification into `bleRxQ` (items: `{len, uint8_t[256]}`, depth 16; drop-oldest for the 10 Hz
  weight streams if full) — no parsing, no LVGL, no blocking.
- **Recipes** are owned by `RecipeStore` (Net task writes on sync; UI/Machine read). Access via a
  mutex-guarded copy-out API (`bool get(id, Recipe&)`, `list(page)`); `Recipe` is a fixed-size POD
  (≤12 pours) so copies are cheap and no pointers cross tasks.
- **Memory:** LVGL heap in PSRAM (`LV_MEM_CUSTOM`); two draw buffers of 466×116 px (≈108 KB each)
  from PSRAM (`heap_caps_malloc(MALLOC_CAP_SPIRAM)`), falling back to the example's internal
  466×40 if QSPI-from-PSRAM proves slow (measure in M0). ArduinoJson documents and the HTTP
  body buffer use a PSRAM allocator. Internal RAM is reserved for Wi-Fi + TLS (~45 KB peak) + NimBLE (~35 KB).
- **Wi-Fi/BLE coexistence** (single 2.4 GHz radio, software TDM on ESP32-S3):
  - Wi-Fi is **on only when needed** (sync, login, portal). After a sync the Net task calls
    `WiFi.disconnect(true); WiFi.mode(WIFI_OFF)`; BLE then has the radio exclusively.
  - No cloud traffic while the machine FSM is in `Loading…Brewing`; `SyncRecipes` is rejected
    with "busy brewing". BLE scan is not started while a TLS handshake is in flight.
  - STA uses modem sleep (`WiFi.setSleep(true)`, mandatory for coexistence). SoftAP portal +
    BLE connection is the worst case: allowed, but scan is paused and the UI warns.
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

NimBLE specifics: `NimBLEDevice::setMTU(517)` before connect and log the negotiated MTU. A
write-without-response cannot exceed MTU−3: a 3-pour recipe frame is ~39 B, a worst-case blob
frame ~270 B, the info notification ~73 B. If negotiated MTU−3 < frame length, fail the load with
a clear error (do not fragment — unverified behaviour). `writeValue(data, len, /*response=*/false)`.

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
- **RX must (a) split multiple frames per notification by `LEN`** ([XBRW] `splitFrames`; observed
  on hardware), (b) verify CRC and drop bad frames, (c) dispatch on the **16-bit code**, not the
  low byte ([BLE-py] `parse_notification` keys on `data[3]` only, which conflates `0x9E4B` water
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
| 8001 / 8004 | `41 1F` / `44 1F` | Pours blob (grind / no-grind) | recipe blob §4.4 | `build_41`, `build_load_frames`, [XBRW] `encodeCoffeeBlob` |
| 8002 | `42 1F` | Commit (optional remote start) | — | `build_commit` |
| 40519 | `47 9E` | Cancel | — | `build_cancel` |
| 40518 / 40524 | `46 9E` / `4C 9E` | Pause / Resume (stretch, M7) | `01 00 00 00` | [XBRW] `PAUSE_COMMAND/RESUME_COMMAND` |

Not ported in v1: slot writes (`build_save_slot`, `build_set_mode`), tea (4512/4513), FreeSolo,
grinder/scale standalone, calibration writes. Slot save is a sensible later feature (needs all 3 slots).

### 4.4 Recipe blob — port of `protocol.py: _pour_segments, _grind_byte, build_41, _ratio_byte`

```
blob    = LEN(u8 = #segment bytes) | segments… | grind(u8) | ratio(u8)
segment = [ml, tempC, pattern, vib, negPause, 00, rpm, flow×10]     (8 bytes, ml ≤ 127)
lead    = [127, tempC, pattern, vib]                                (4 bytes, repeated while ml > 127)
```

- `pattern`: 0 center, 1 ring/circular, 2 spiral. `vib`: bit0 = agitate before, bit1 = after
  (0 none, 1 before, 2 after, 3 both). This generalises `PATTERN_CODES` in [BLE-py]
  (spiral+agit → `02 02`; its "center → `00 01`" row is center + agitate-before) per [XBRW] "Recipe Blob Format".
- `negPause = (256 − pause_s) & 0xFF` (0 → 0).
- `rpm` = **grinder speed**, only in the *first* pour's 8-byte segment, 0 in all later ones
  (`build_41` zeroes it for `i > 0`).
- `flow×10`: 3.0 ml/s → `0x1E`.
- `grind`: 1–80, or **`0xFE`** when the grinder is off (never `0x00` = finest). Opcode 8001 with grinder, 8004 without.
- `ratio` = brew ratio ×10. **Use ceiling**: `min(255, (10·Σml + dose − 1) / dose)` (integer math).
  [BLE-py] uses Python `round()`; [XBRW] `ratioByte` uses `ceil` after a field report that an
  undershoot (138 for 18 g/250 ml) silently skipped grinding. Both agree on all [BLE-py] vectors.
- Segment bytes ≤ 255 (`MAX_BLOB_SEGMENT_BYTES`) → reject longer recipes before sending.

Validation (port of `recipe.py: Recipe.validate`, applied to cloud-derived recipes with *clamp-and-flag*
semantics rather than hard failure where [XBRW] `getRecipe` clamps): dose 1–18 g (hard), grind 1–80 or off,
pour temp clamp to 40–95 °C (cloud "BP" arrives as 99.4 → 95, flag `tempClamped`), rpm 60–120
(out of range → 120, as [XBRW]), flow 3.0–3.5, pause 0–255, ≥1 pour, Σml ≥ 1. A recipe that fails hard
checks is listed greyed-out with the reason and cannot be sent.

### 4.5 Load flow ("send recipe → approve on machine") — port of `client.py: XBloomClient.load_recipe`

```
1. ensure connected + ffe2 subscribed
2. → A4 handshake                        wait 500 ms          (client.py: sleep 0.5)
3. → 56 status query                     wait 2000 ms settle  (client.py: settle=2.0)
4. → 40521 info request, wait ≤2 s for info blob → preflight (§4.8)     [XBRW addition]
5. → A6 (dose, bypass)                   wait for ACK echo (code == 0x1FA6) or 2 s; min gap 400 ms
6. → A8 (110.0, 90.0)                    same
7. → 41/44 pours blob                    same
8. wait ≤10 s for status 0x1F (armed)    (ack_timeout=10) → emit LoadArmed
9. UI shows "Approve on the machine". We send nothing further.
10. user presses machine button → states/events of §4.7 drive the Brew screen.
```

- Pacing is mandatory: write-without-response has no flow control and bursts are dropped
  ([XBRW] §D.5; [BLE-py] uses 0.4 s gaps, [XBRW] 2 s). Policy: wait for each frame's ACK echo
  (every command is echoed with the same code) with a 400 ms floor and 2 s ceiling; on a missing
  ACK or no `0x1F`, retry the whole sequence **once** with fixed 2 s gaps, then fail with the stage name.
- Failure signals: status `0x0C` no water / `0x0F` no beans (after commit), events 8203 gear, 8204
  dose/water, link drop. Each maps to a specific error screen.
- `0x1F` also means "paused" — only treat it as *armed* inside the load FSM.
- Optional remote start (setting, default off): after `LoadArmed`, hold-to-confirm → `0x42`
  only (port of first half of `XBloomClient.start`); then observe. Machine may auto-proceed to
  `0x22` or sit in `0x1E` awaiting the button — in the latter case show "press the button", do not send `0x46`.
- Cancel: `0x47` (`cancel_brew`) from Approve/Brew screens behind a confirm.

### 4.6 Notifications we decode — port of `telemetry.py: parse_notification, _decode_scale_grams, STATE_NAMES` + [XBRW] `EVENT`, `MACHINE_STATE`, `readInfo`

| Code | Hex (lo hi) | Meaning | Body |
|---|---|---|---|
| = sent code | — | ACK echo of our command | — |
| 8023 | `57 1F` | **Machine state** | u8 state (table below) |
| 40523 | `4B 9E` | **Water dispensed** stream ~10 Hz | f32 LE **milligrams** (÷1000) |
| 20501 | `15 50` | **Cup/scale weight** stream ~10 Hz | f32 LE grams |
| 40521 | `49 9E` | Machine info blob (on request only) | ≥59 bytes, §4.8 |
| 40502 | `36 9E` | Brew starting / grinder start | |
| 40505 | `39 9E` | Grinder gear position (changes before grinding) | position |
| 40506 / 40507 | `3A 9E` / `3B 9E` | Heater start / **grinder stop** | |
| 40510 | `3E 9E` | **Pour start** | pour index, **zero-based** |
| 40520 | `48 9E` | Bypass firing (no pour-start for it) | |
| 40511 | `3F 9E` | Brewer stop (all water delivered + drawdown) | |
| 40512 / 40513 | `40 9E` / `41 9E` | "Enjoy" — brew done | |
| 40515 / 40516 | `43 9E` / `44 9E` | Paused (volume so far) / resumed | f32 |
| 40522 | `4A 9E` | **Water low warning** (not a stop — [XBRW] capture) | |
| 40517, 8203, 8204 | | Errors: idling, gear position, dose/water mismatch | |
| 8009 / 8011 | `49 1F` / `4B 1F` | Machine sleeping / awake | |

State byte (8023): `01` idle (Pro home) · `41` idle (Easy/Auto home) *or* complete · `1D` loading ·
`1F` armed (or paused) · `1E` awaiting confirm · `20` pre-brew · `22` starting/grinding ·
`10`,`23`,`3B` brewing · `24` ready (coffee done, cup still on scale) · `0C` no water · `0F` no beans ·
`43`/`25` slot saving/saved · others → `unknown_0xNN` (shown raw in the debug screen).
Scale decode keeps `_decode_scale_grams` sanity filter (NaN, <0, >2000 g → ignore).

### 4.7 What live brew data actually exists (honest answer to feature 4)

| Wanted | Available? | How |
|---|---|---|
| Machine state | **Yes** | 8023 state byte |
| Current pour stage | **Yes** | 40510 index (0-based); bypass via 40520 |
| Water dispensed (ml) | **Yes**, ~10 Hz | 40523 (mg). Climbs through the brew |
| Cup weight (g) | **Yes**, ~10 Hz | 20501. Caveats: firmware auto-tares 2–3× in the first ~4 s of bloom; ~15–19 g thermal offset on hot brews ([XBRW] §C) |
| Progress % | **Derived** | `water_ml / Σ recipe ml` (+ bypass volume), clamped; stage ring from pour index |
| Elapsed time | **Derived locally** | timer from first 40510 (or 40502); ETA = Σ(ml/flow + pause) from the recipe |
| Grinding phase | **Partly** | 40502/40505/40507; note **~20 s of silence** on 8023 while grinding — do not time out |
| Live water temperature | **No** | Not in any decoded frame. Show the *recipe set-point* of the active pour, labelled "target" |
| Remaining tank water | Only low/ok flag | info blob `waterEnough`, event 40522 |

`BrewTracker` (pure C++, native-tested): phases `Idle → Armed → AwaitingConfirm → Grinding → Pouring(i) →
Bypass → Drawdown → Done | Failed(reason) | Cancelled`. Transitions keyed on events first, state byte
second. Silence budget 8 s after commit-type transitions, renewed by changing 40505 positions
([XBRW] "Grinder positioning before brew start"); no silence timeout during grinding. `Done` on 40512 or
state `0x24`; return to Home when state goes `0x01`/`0x41` (cup lifted) or on tap.
Because the user starts the brew at the machine, the tracker must also work for a brew we did
not load (e.g. started from the dial): then no recipe totals → show weights/time only.

### 4.8 Machine status (feature 3) — info blob 40521, port of [XBRW] `readInfo` / "Machine Info Blob"

Offsets in body after `C1`: 0–12 serial (ASCII) · 13–18 model · 19–28 firmware string · 33 `waterEnough`
(0 low/1 ok; ignore when `waterFeed==1`) · 36 `waterFeed` (0 tank/1 tap) · 37 grinder dial (raw−30, min 1) ·
40 temp unit · 41 weight unit · 51–54 mode (`91 32 78 56` → Easy/Auto, else Pro). Requires ≥59 bytes.
Requested at connect, before each load (preflight: block on water low with tank feed), and when the
Status screen opens — each needs a fresh `A4` if >20 s old (`HANDSHAKE_FRESH_MS`), which beeps;
so Status screen refresh is manual ("Refresh" button), not periodic. Serial is displayed masked
and never logged (no-personal-data rule).

### 4.9 Reference disagreements and our decision

| # | Topic | [BLE-py] | [XBRW] | Decision |
|---|---|---|---|---|
| C4 | `0x9E46` | "start" (`build_start`, sent if stalled in `0x1E`) | **Pause**, hardware 2026-10-08 | Never send as start. Pause/resume only as explicit stretch feature |
| C8 | ratio byte | `round` | `ceil` | ceil |
| C3 | `A8` values | (110, 90) "stage temps" | "set cup" (200, 80); others differ | Default (110, 90) (HCI-captured for xDripper, and the named reference); compile-time constant + hidden debug setting |
| — | frame gap | 0.4 s (+0.5/2.0 settle) | 2.0 s every frame | ACK-paced, 0.4–2 s, retry at 2 s |
| — | commit behaviour | may wait in `0x1E` | auto-proceeds to grinding | Observe; never assume |
| — | bypass in `A6` | always zero | float vol + float temp (×10 "scaled", **scaling unconfirmed**) | Send bypass when the cloud recipe enables it, using [XBRW] default; detail screen shows a "bypass (experimental)" badge; setting to disable |
| — | Pro-mode switch before load | n/a | not required | Do not switch modes |

All protocol knowledge is from firmware **V12.0D.500** only; show the firmware string on the
Status screen and a one-time warning if it differs.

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
- Success ⇔ JSON `result == "success"`; else `info` holds the message.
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
- Body on the wire: [XBRW] sends the Base64 as a **JSON string** (`"…"`, quoted); [BLE-py] sends
  it raw. [XBRW]'s form is live-verified → default; raw form is the automatic second attempt.
- Implementation: `mbedtls_pk_parse_public_key` once; per chunk `mbedtls_pk_encrypt` with
  `mbedtls_ctr_drbg` seeded from `esp_random` entropy. The chunk/concat/Base64 logic lives in
  pure C++ taking a `BlockEncryptFn` so native tests cover it with a fake block cipher
  (lengths, multiples of 128, chunk boundaries at 117/118/234 bytes).

### 5.3 Endpoints used

| Call | Endpoint | Body | Encrypted | Port of |
|---|---|---|---|---|
| Login | `tMemberLogin.thtml` | `email, password, jpushId:"", interfaceVersion, skey, phoneType, clientType, languageType` | **No** (plain; live-verified by [XBRW]) — fallback: encrypted, as `cloud.py: login` does | `session.ts: signIn`, `cloud.py: XBloomCloud.login` |
| List my recipes | `tuMyTeaRecipeCreated.tuhtml` | auth fields + `pageNumber, countPerPage, adaptedModel` | Yes | `cloudLibrary.ts: fetchPartition`, `cloud.py: list_recipes` |
| Public recipe by share id | `RecipeDetail.html` | `tableIdOfRSA, interfaceVersion: 19700101, skey` | No | `cloud.py: fetch_public, parse_share_id`; `XBloomRecipe.fetchRecipeDetail` |

- Login response: `token` (string), `member.tableId` (int → `memberId`); reject success without both.
- List: page through until a short page; `countPerPage = 20` (bounded RAM; pagination verified by
  [XBRW]), max 50 pages; a missing `list` on page 1 = empty account, mid-walk = error (do not show a silently truncated library).
- `adaptedModel` partitions the library: **1 = Studio, 2 = original xBloom** ([XBRW] live spike;
  note `cloud.py`'s docstring says the opposite). Fetch **both** partitions; tag each recipe; default
  filter shows Studio, Settings can show all. Grind scales differ between models — an "Original"
  recipe is flagged and needs an extra confirm before sending.
- The list contains only recipes the account **created** — not ones merely opened from share links.
  Hence the share-id import path below.

### 5.4 Mapping `recipeVo` → `Recipe` — port of `XBloomRecipe.getRecipe` (primary) and `cloud.py: recipe_from_cloud`

| Cloud field | → | Notes |
|---|---|---|
| `tableId`, `theName` | id, name | UTF-8; truncate to 48 bytes on a code-point boundary |
| `dose` | `dose_g` | arrives as `18.00`; round |
| `grinderSize`, `isSetGrinderSize` | grind / grinderOff | off if `isSetGrinderSize == 2` or size missing/0 (cloud booleans: **1 = on, 2 = off**) |
| `rpm` | grinder rpm | 60–120 else 120 |
| `grandWater` | ratio (display only) | is the **ratio**, not total water; wire ratio byte is recomputed from pours |
| `cupType` | 1 xPod, 2 xDripper/Omni, 3 other, 4 **tea** | tea → listed but "not supported in v1" |
| `isEnableBypassWater`, `bypassVolume`, `bypassTemp` | bypass | enabled only if flag==1 and 1 ≤ vol ≤ 500; temp default 85 |
| `pourList[]` (list rows) or `pourDataJSONStr` (string) | pours | accept either; `pourCount` if present bounds the loop |
| pour `volume`, `temperature`, `flowRate`, `pausing` | ml, °C (round+clamp), flow, pause_s | |
| pour `pattern` | 1→center(0), 2→spiral(2), 3→ring(1), else spiral | [XBRW] reads 3 = circular; `cloud.py` treats everything ≠1 as spiral |
| pour `isEnableVibrationBefore/After` | vib bit0 / bit1 | 1 = on |
| `theColor` | accent colour of the list item | optional |
| `adaptedModel`, `shareRecipeLink` | model tag, share id | |

Parsing: ArduinoJson `deserializeJson(doc, stream, DeserializationOption::Filter(filter))`
keeping only the fields above (rows carry large `podsVo` objects), `http.useHTTP10(true)` so the
body can be streamed, document in PSRAM. Pure function `bool mapRecipeVo(JsonObjectConst, Recipe&, MapIssues&)`
lives in `lib/xbloom_cloud` and is native-tested with fixture JSON.

### 5.5 Persistence, token caching, failure modes

NVS namespace `xb`: `wifi_ssid`, `wifi_pass`, `cloud_email`, `cloud_member` (u32), `cloud_token`,
`ble_mac`, `ble_addr_type`, UI/settings keys. The **password is never stored** (as `session.ts`): it is
used once, then zeroed. Token lifetime is unknown ("appears durable", no refresh endpoint) — reuse
until a call fails. NVS is not encrypted unless flash encryption is enabled → documented; "Logout /
Forget" wipes the keys. Recipe cache: `/recipes.json` on LittleFS in our own compact schema
(`{v, synced_at, items:[…]}`), written atomically (tmp + rename), loaded at boot.

| Failure | Detection | Behaviour |
|---|---|---|
| No Wi-Fi / DNS / TLS | connect or HTTP error | Use cached recipes, banner "offline — last sync <date>" |
| Wrong credentials | login `result != success` | Show server `info`, stay on login; nothing stored |
| Token rejected | encrypted call fails | Mark session stale, keep cache, prompt re-login (portal or keyboard) |
| Body format rejected | fail on JSON-string form | Retry once with raw-Base64 form (and encrypted login) before declaring failure |
| API changed / garbage / captive portal HTML | JSON parse error or missing fields | "xBloom cloud unavailable"; cache + fallbacks remain usable |
| Partial list | missing `list` mid-walk, page cap | Discard the partial walk, keep the previous cache |
| Unmappable row | `mapRecipeVo` false | Count and show "N recipes could not be read" |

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

No secrets in the repo. Three input paths, in priority order:

1. **SoftAP captive portal (primary).** First boot (or Settings → Setup): AP `xbloom-screen-XXXX`
   with a random WPA2 passphrase generated per session; the screen shows SSID, passphrase and a
   Wi-Fi QR code (`lv_qrcode`), then the URL `http://192.168.4.1`. `DNSServer` answers everything
   (captive). Single page (embedded gzip HTML in flash): Wi-Fi scan list + password; xBloom email +
   password; share-link import box; recipe JSON box; status. `POST /api/wifi`, `/api/login`,
   `/api/import`, `/api/recipe`, `GET /api/state`. The xBloom password goes browser → device over the
   WPA2-protected SoftAP (plain HTTP), is used for one login and discarded.
2. **Same page in STA mode** at `http://xbloom-screen.local` — only while "Web setup" is toggled on in
   Settings, and each session needs the 6-digit PIN shown on the display (auto-off after 10 min).
3. **On-screen keyboard (no phone at all).** `lv_keyboard` + `lv_textarea` inside the inscribed
   ~330 px square: SSID picker (scan roller) → password → email → password. Usable but slow; kept as
   the fully stand-alone path the user asked for.

Dev convenience: optional gitignored `include/secrets.h` (`XB_WIFI_SSID`, `XB_WIFI_PASS`,
`XB_EMAIL`, `XB_PASSWORD`), included via `__has_include`; only seeds NVS when it is empty.
`include/secrets.example.h` is committed. (`.gitignore` already lists `include/secrets.h`.)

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
  are eyeballed from JPEG screenshots — approximate, not official tokens.**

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
  | Hero numeral (water ml, timer) | Doto ExtraBold | 72 | `0-9 : . ' " - /` | built-in `lv_font_montserrat_48` |
  | Values | Doto ExtraBold | 32 | digits, `A-Z`, `° . : / %` | `montserrat_28` |
  | Micro-labels / status line | Doto Bold | 20, UPPERCASE, letter-space 2 px | ASCII 0x20-0x7E + `° ·` | `montserrat_20` |
  | Recipe names, body, errors | Montserrat SemiBold (LVGL built-in, stands in for Inter) | 28 / 20 | built-in Latin; Korean subset per §11 Q7 as `fallback` font | — |

  Doto is not shipped with LVGL: convert `refs/XBRW/assets/fonts/Doto-{Bold,ExtraBold}.ttf` (or the upstream release)
  with `tools/gen_fonts.sh`. No text below 20 px (XBRW's own floor is 11 pt, `library/dotoMetrics.ts`; our panel is
  viewed from further away). If Doto's dots smear at 20 px on the panel (check in M0), micro-labels fall back to Montserrat 20 caps.
- **Icons:** XBRW-style 9×9 bitmaps drawn at 4 px pitch (36 px icon) / 6 px pitch (54 px) as `lv_canvas`/A1 images,
  recolourable; pour glyphs redrawn at 28 px. Our own set is drawn in `src/ui/icons.h`.
- **Touch:** targets ≥ 64 px (XBRW/HIG 44 pt minimum scaled up); primary button = accent pill ≥ 220×72 px inside the
  lower chord; destructive = outlined `danger` pill with hold-to-confirm; one primary action per screen.

### Licensing and trademark rules

- **XBRW:** `refs/XBRW/LICENSE` is **MIT but scoped to Jesper Hessius's contributions** (UI, design system, navigation);
  `NOTICE` states the code inherited from the two upstream forks (chiefly `library/` card-format handling) has **no
  licence** and the app as a whole may not be redistributed. We therefore *re-implement* the design in C/LVGL: colour
  values, type scale and layout ideas only. If any design-system text is copied verbatim (e.g. `dotIcons.ts` bitmaps,
  `cupLineFor`), keep the MIT copyright notice in `THIRD_PARTY.md`; default is to draw our own icon bitmaps. Do not use
  the XBRW++ name, wordmark, app icon or brand magenta.
- **Doto font:** SIL OFL 1.1 (`refs/XBRW/assets/fonts/Doto-OFL.txt`, © 2024 The Doto Project Authors) — embedding a
  converted subset is allowed; ship the OFL text. Montserrat (LVGL built-in) is OFL as well.
- **Official xBloom:** take visual language only. **No xBloom logo (the serif "xb" mark / wordmark), app icon, machine
  photos/renders, marketing imagery or app screenshots in firmware or repo**; no claim of affiliation. "xBloom" appears
  only as plain text to name the compatible machine; the Boot/About screen says "unofficial — not affiliated with xBloom".

---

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
| **Setup: Wi-Fi/Login** | White QR on a `raised` rounded square (≤ 230 px, centred); Doto micro-labels `SSID` / `PASS` above sans values; white pill "Use keyboard instead" ([XB-APP] white selected-pill idiom); progress dots on rim; server error in `danger` | choose path; legal note "unofficial API" in `dim` |
| **Home** | Centre: 54 px dot-glyph link icon coloured `success` (ready) / `warn` (connecting) / `dangerFaint` (not found) as [XBRW-UI] `MachineDot`; below it the machine state word in Doto 32 caps (`READY`, `BREWING`, `NO WATER`) and model/mode in sans `dim`. Rim: thin full ring in the same state colour (`line` when idle). Top chord: Wi-Fi · account · battery as 36 px dot icons. Bottom chord: accent-less white pill **RECIPES** (primary) + 64 px dot-icon button **status** | tap Recipes; long-press centre = reconnect |
| **Recipe list** | Vertical snap-scroll carousel of **accent-filled cards** (card ≈ 330×150, radius 28; neighbours scale to 0.8, fade and follow the circle — `lv_example_scroll_6` technique). Card = [XBRW-UI] `RecipeCard` + [XB-APP] tile: sans-bold 28 name in ink `#0C0C0C` (2 lines max); row `DOSE 15g · RATIO 1:16 · GRIND 53` as Doto micro-label over Doto 32 value; brewer tag `XPOD/OMNI/OTHER` top-left in Doto 20; **pour count as a large tone-on-tone numeral** (black @ 15 %) on the right, replacing XBRW's staircase watermark. Badges (no-grind, bypass, tea, Original, unsendable) = small `key`-style dark chips; unsendable cards are `raised` grey instead of accent. Pull past top = Sync | tap centre card → Detail; rim arc (accent of the centred card) shows list position |
| **Recipe detail** | Rim: **pour ring** — one segment per pour (length ∝ ml, 3° gaps, accent fill; bypass segment in `info`), i.e. [XB-APP] "Pours" bar strip bent round the bezel. Centre top: name (sans 28, white) + brewer tag. Middle: three figures `DOSE` / `GRIND` / `RPM` ([XB-APP] detail triple) and a second row `RATIO` / `WATER` / `TIME`, Doto micro-label + Doto 32. Swipe up → pour table rows `01 ◎ 45 ml 91° ⏸30` with [XBRW-UI] pour glyphs (bullseye / ring / spiral, agitation mark); tapping a ring segment highlights its row | Bottom: accent pill **SEND TO MACHINE** (ink text); swipe right back |
| **Send / Approve** | Sending: recipe name small on top; 24-dot rim ring advancing through Connecting → Handshake → 1/3…3/3 with Doto step label (400 ms "ceremony" easing). **Armed:** rim ring pulses in accent (1.2 s breath, floor 35 % as `DotBloom`); centre dot-matrix pictogram of the machine's knob row with the one to press lit; Doto 32 `APPROVE ON MACHINE`; under it the meta line `15g · 1:16 · 240ml` in `dim`. If remote start enabled: hold-to-brew — the rim fills in accent over 2 s | outlined `danger` pill CANCEL (confirm) → `0x47`; auto-advance to Brew on `0x1E/0x22`/40502 |
| **Brew progress** | Rim: segmented **water arc** (270°, 16 px) = water dispensed / total; completed pours solid accent, active pour filling, pauses hatched/dim, future `line`, bypass in `info`; a small complement-coloured tick ([XBRW-UI] `cupLineFor`) marks cup weight on the same scale. Centre: Doto micro-label `WATER` + **Doto 72 numeral** in accent with `ml` unit (tap toggles to `CUP` g in white) — the [XB-APP] live view's LED readout. Above: recipe name (sans 20, `dim`, 1 line). Below: `TIME 1:22` and `POURS 2/5` side by side (Doto 32, as [XB-APP] `POURS 2/5 · 01'03"`); status line in accent Doto 20 `POURING · SPIRAL · 92° TARGET` / `GRINDING` / `PAUSE 0:23` (warn) / `DRAWDOWN` ([XBRW-UI] `BrewNowCard`). No temperature claimed beyond the set-point (§4.7) | bottom outlined `danger` CANCEL (hold 1.5 s, ring fills); optional Pause/Resume in `warn`/`success` (M7) |
| **Done** | Rim ring fully lit in accent, then settles to `success`; dot `success` glyph; Doto 32 `ENJOY`; three figures `WATER` / `CUP` / `TIME`; `dim` hint "lift the cup" | tap → Home (auto when state → idle) |
| **Machine status** | Scrollable list of rows inside the square, [XBRW-UI] settings-row style: Doto micro-label left in `dim`, value right in white (Doto for numbers, sans for text), `line` hairlines. Rows: link + RSSI, state, firmware, model, mode (Pro/Auto, drawn as the [XB-APP] two-segment pill, read-only), water ok/low (`warn`) + source, grinder dial, units, last error (`danger`); last raw frames (debug) | pill REFRESH with "beeps" caption |
| **Settings** | Same row style; toggles as [XB-APP] white-selected segmented pills; sections titled with Doto micro-labels: Wi-Fi, account (email, logout), sync now, web setup toggle + PIN, machine (forget/re-pair), brightness, sleep timeout, remote start (off), bypass send (on), show Original recipes, about/versions/licences (MIT/OFL notices, "not affiliated with xBloom") | |
| **Error overlay** | Scrim `rgba(0,0,0,0.62)` + `surface` disc; 54 px dot `error` glyph; headline in `warn` (blocked/recoverable: no water, no beans, phone app holding the link) or `danger` (failed: gear error, dose/water mismatch, load not armed, cloud errors) per [XBRW-UI] `brew.tsx:384`; sans 20 cause text; BLE drop mid-brew is a non-modal `warn` rim + "machine continues; reconnecting…" | white pill RETRY / text DISMISS |

App-level state machine: `Boot → (no recipes & no Wi-Fi ? Setup : Home)`; BLE auto-connect runs in
the background from Home; `LoadRecipe` is enabled only when link = Ready and machine state ∈ {`01`,`41`}.

---

## 8. Project layout

```
platformio.ini   boards/esp32s3_flash_16MB.json   data/x509_crt_bundle.bin
include/  lv_conf.h  pins.h (from pin_config.h)  secrets.example.h  [secrets.h gitignored]
lib/
  Arduino_GFX/  SensorLib/   vendored from refs/lilygo-amoled/libraries (unmodified, with LICENSE)
  xbloom_proto/              PURE C++17, builds natively: crc16, frame, commands, recipe, blob,
                             notify, machine_info, brew_tracker
  xbloom_cloud/              PURE C++ + ArduinoJson, builds natively: rsa_chunks, base64, forms,
                             map_recipe, recipe_codec
  hal/                       display (CO5300 + LVGL flush/rounder), touch, power (SY6970, battery), rtc
src/
  main.cpp                   task + queue creation
  app/      events.h  app_state  settings (Preferences)
  machine/  ble_link (NimBLE scan/connect/write/notify)  machine_task (session + load FSM)
  net/      wifi_mgr  portal  cloud_client (HTTPS + mbedTLS)  recipe_store  net_task
  ui/       ui_task  theme (design tokens)  icons.h (9×9 dot bitmaps)  fonts/ (Doto subsets)  nav
            widgets/{round_list,recipe_card,pour_ring,progress_arc,dot_ring,figure}
            screens/{boot,setup,home,recipes,detail,approve,brew,done,status,settings,error}
test/       test_native_{crc,frames,blob,notify,brew_tracker,cloud_map,rsa_chunks}/  fixtures/*.json
            test_embedded_smoke/ (on-device: PSRAM, NVS, LittleFS, RSA output length)
tools/      gen_vectors.py (refs/xbloom-ble protocol.py → test/vectors.h)  embed_html.py  yaml2recipe.py  gen_fonts.sh (lv_font_conv)
```

---

## 9. Testing strategy

### 9.1 Native (`pio test -e native`) — no hardware, runs in CI

Golden vectors (already cross-checked while planning; `tools/gen_vectors.py` regenerates them by
loading `refs/xbloom-ble/xbloom_ble/protocol.py` directly):

| Vector | Hex | Origin |
|---|---|---|
| CRC check | `crc16("123456789") = 0x2189` | `test_crc16_kermit_known_vector` |
| A4 handshake | `580101a41f1400000001b900000001000000bdd1` | `build_session_start`; identical in [XBRW] §D |
| 56 status query | `580101561f0c00000001c015` | `build_status_query` |
| A6 dose 16 | `580101a61f1800000001000000000000000010000000088c` | `build_load_frames` |
| A8 110/90 | `580101a81f14000000010000dc420000b44221a1` | `build_load_frames` |
| 41 "simple" (16 g, grind 62; 35 ml/90°/40 s + 115 ml/90°/5 s, spiral, rpm 100, 3.0) | `580101411f1f0000000110235a0200d800641e735a0200fb00001e3e5e25bb` | `RECIPES["simple"]` |
| 41 "over_127ml" (18 g, grind 75; 45 ml agit + 235 ml @3.2) | `580101411f2300000001142d5c0202e2005a1e7f5b02006c5b0200fb0000204b9c5ec0` | `RECIPES["over_127ml"]` |
| Commit / Cancel | `580101421f0c000000017fcf` / `580101479e0c00000001553e` | `test_commit_start_cancel_frames_match_capture` |
| Pause / Resume | `580101469e10000000010100000065db` / `5801014c9e100000000101000000edcc` | [XBRW] `spikeFrames` |
| Info request | `580101499e0c0000000174b8` | derived with the unified builder |
| Mode Pro (type-2 framing check) | `580102f72c1000000001000000002a90` | `test_set_mode_pro_byte_exact` |
| Status armed / idle / awaiting | `580207571f10000000c11f000000ce5e` / `…c1010000002d33` / `…c11e0000007542` | `test_golden_captured_frames` |
| ACKs | `580207a61f0c000000c12b8f`, `580207411f0c000000c1ab6a` | same |
| Water 256.0 g / cup 226.45 g | `5802074b9e10000000c100007a480000` / `580207155010000000c12d7262430000` (CRC bytes zeroed in the Python test → payload-decode test only) | `test_scale_end_of_brew_values` |
| Two frames in one notification | `580207fe2c10000000c19132785667745802074b9e10000000c100000000fd32` | [XBRW] ble-protocol "more than one frame" |

Test groups: CRC; frame build/parse round-trip; blob encoding (split >127 ml, rpm only on first
pour, `0xFE` no-grind + opcode 8004, ratio ceil incl. 18 g/250 ml → 139, 255 clamp, >255-byte reject);
**load-only invariant** (opcodes exactly `A4,A6,A8,41|44`); notification splitting, CRC rejection,
16-bit dispatch, scale sanity filter, info-blob offsets (synthetic 61-byte blob); `BrewTracker` fed
with the scripted timelines in [XBRW] (6-pour capture, grinder-positioning capture, bypass capture,
~20 s grinding silence); cloud mapping from fixture `recipeVo` JSON (grinder off, BP 99.4 °C clamp,
pattern 1/2/3, vibration flags, bypass on/off/implausible, tea, `pourDataJSONStr` vs `pourList`,
decimals like `18.00`, missing fields → rejected); RSA chunker with fake block cipher; Base64;
auth form JSON is compact and field-complete; recipe cache codec round-trip.

### 9.2 On hardware

- `test_embedded_smoke`: PSRAM size, NVS round-trip, LittleFS mount, real RSA output = 128·n bytes.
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
| **M0** Bring-up | Toolchain check, `pio run` green, vendored libs, CO5300 + LVGL "hello" with rounder + PSRAM buffers, touch, brightness, SY6970 init, BOOT button | Correct orientation/colours, touch dots land, ≥30 fps on a list scroll, heap/PSRAM report |
| **M1** Protocol core | `lib/xbloom_proto` + all native tests of §9.1 (protocol part) | `pio test -e native` green |
| **M2** BLE link | NimBLE scan/connect/MTU/subscribe, session handshake, info blob, state + weight stream on a debug screen | Stable 30 min idle link; reconnect after machine power-cycle |
| **M3** Load & approve | Built-in sample recipes → Detail → Send → Armed → Approve screen; cancel | Machine arms and prompts 10/10 times; no brew without the machine button |
| **M4** Brew progress | `BrewTracker`, Brew/Done screens, error overlays | Full real brew tracked: stages, water arc, time; survives grinding silence and a BLE drop |
| **M5** Provisioning | NVS settings, SoftAP portal + QR, STA + SNTP, on-screen keyboard path, secrets.h seed | Fresh device → on Wi-Fi without reflashing |
| **M6** Cloud | RSA + login + paged list (both partitions) + mapping + cache; share-id import; manual JSON | User's recipes appear; survives reboot offline; wrong password handled |
| **M7** Polish | Round recipe list tuning, status/settings screens, dim/sleep, coexistence rules, optional pause/resume and remote commit, Korean font subset | Soak test: 5 brews, no reboot, no leak (heap watermark logged) |

M1 can run in parallel with M0; M5/M6 are independent of M2–M4 (shared only via `RecipeStore`).

---

## 11. Risks and open questions

| # | Risk / question | Mitigation / how it gets answered |
|---|---|---|
| R1 | Protocol verified only on firmware V12.0D.500; a different firmware may differ | Show firmware; raw-frame debug view; unknown states/events logged, never fatal |
| R2 | Negotiated MTU may be too small for long recipes | Log MTU in M2; refuse over-long frames with a clear message |
| R3 | Frame pacing (0.4 s vs 2 s) | ACK-paced with retry at 2 s; measure in M3 |
| R4 | `A8` semantics unknown (cup range vs stage temps); wrong values might affect overflow protection | Default to HCI-captured (110, 90); hidden setting; note in M3 checklist |
| R5 | Bypass temperature encoding unconfirmed (`×10` vs plain) | Badge "experimental", setting to disable; verify with a thermometer once |
| R6 | Cloud API changes, account lockout, ToS | Read-only calls, low frequency (manual sync + at most once per boot), cache + three fallbacks |
| R7 | Login plain vs encrypted, quoted vs raw Base64 body | Ordered attempts (§5.5); record which variant worked in NVS |
| R8 | TLS on core 2.0.14: CA bundle + time; internal-RAM pressure with BLE connected | SNTP/RTC before TLS; Wi-Fi off while brewing; measure min free heap in M6; no cloud during a brew; tracker tolerates notification gaps (weights are cumulative) |
| R9 | Board variant mismatch (1.43 vs 1.75, other LilyGO 1.75 product) | M0 smoke test; panel selected by one build flag |
| R10 | Vendored Arduino_GFX 1.3.7 is old (and LilyGO-patched); QSPI flush speed for 466×466 | Measure; fallback smaller partial buffers; keep upgrade path to upstream GFX ≥1.5 (has CO5300) as a later option |
| R11 | Machine allows one BLE central; the phone app steals/blocks the link | Explicit error text; auto-retry with backoff |
| R12 | NVS stores Wi-Fi password and cloud token unencrypted | Document; "Forget everything" action; flash encryption as an optional hardening note |
| R13 | PlatformIO/platform availability and offline cache in the build environment not verified | First task of M0 |

Open questions for the user (none block M0–M4):

- Q1. Confirm the board label reads *T-Display-S3-AMOLED-1.43-1.75* with the 1.75" H0175Y003AM panel, and whether a battery is attached (SY6970 config).
- Q2. Machine model: xBloom **Studio** (assumed). Do you also own an original xBloom (affects `adaptedModel` default filter)?
- Q3. Is approve-on-machine the only start path you want, or should the optional hold-to-brew remote commit be included (off by default)?
- Q4. Are your recipes created in your own account (they appear in the list) or mostly opened from share links (need the share-id import path)?
- Q5. Should recipes with bypass water send the bypass (experimental encoding) or be flagged and sent without it?
- Q6. Tea recipes (`cupType 4`) are out of scope for v1, and only the session token (not the password) is stored in flash — both acceptable?
- Q7. UI language English only, or Korean too? Korean/CJK recipe names need a font subset (~200–600 KB flash) — include in M7?
