# xbloom-screen

Firmware for the **LilyGO T-RGB 2.1"** (round 480×480 LCD) that shows your xBloom recipes,
**loads** one onto an **xBloom Studio** over Bluetooth LE, and shows machine status and live brew progress.
The LilyGO T-Display-S3 AMOLED 1.75" (round 466×466) also has a build target.

> **Unofficial.** Not affiliated with, endorsed by or supported by xBloom / TBDx Inc. The BLE protocol
> and the cloud API are reverse-engineered and may change at any time. "xBloom" is used only to name the
> compatible machine. Personal-use project.

**It never starts a brew.** Sending a recipe only *arms* the machine; you start the brew by pressing the
control **on the machine**. See [Safety](#safety).

Design and rationale in [`PLAN.md`](PLAN.md) (revision 2.2) and [`REVIEW.md`](REVIEW.md).

---

## Hardware

| Board / panel | Touch controller (I²C address) | Build env |
|---|---|---|
| T-RGB 2.1" half circle, 480×480 ST7701S | FT3267 (0x38) | `t_rgb_21` |
| T-RGB 2.1" full circle, 480×480 ST7701S | CST820 (0x15) | `t_rgb_21` |
| T-RGB 2.1" **V2** panel, half or full circle | Same controllers as above | `t_rgb_21_rev2` |
| T-RGB 2.8" full circle, 480×480 ST7701S | GT911 (0x5D or 0x14) | `t_rgb_21` selects the 2.8" init table when GT911 is detected |
| T-Display-S3 AMOLED 1.75", 466×466 CO5300 H0175Y003AM | CST9217 (0x5A) | `tdisplay_amoled_175` |

A T-RGB 2.8" board with missing or nonfunctional touch is unsupported because the firmware uses GT911
detection to select its panel initialization table.

The boards use an ESP32-S3R8 with 16 MB QIO flash and 8 MB octal PSRAM (`qio_opi`). The firmware supports
the xBloom Studio and was implemented from protocol observations of machine firmware V12.0D.500.

**T-RGB pinout** ([`include/pins.h`](include/pins.h))

| Signal | GPIO or expander pin |
|---|---|
| I²C SDA / SCL (expander, touch and Grove) | GPIO 8 / 48 |
| Touch INT / BOOT / battery ADC (1:2 divider) | GPIO 1 / 0 / 4 |
| RGB HSYNC / VSYNC / DE / PCLK | GPIO 47 / 41 / 45 / 42 |
| RGB565 D0–D15, original panel | 7, 6, 5, 3, 2, 14, 13, 12, 11, 10, 9, 21, 18, 17, 16, 15 |
| RGB565 D0–D15, V2 panel | 43, 7, 6, 5, 3, 14, 13, 12, 11, 10, 9, 44, 21, 18, 17, 16 |
| AW9364 backlight | GPIO 46 |
| XL9535 (0x20) touch reset / power enable | IO1 / IO2 (drive power enable high) |
| XL9535 LCD CS / MOSI / SCK / reset | IO3 / IO4 / IO5 / IO6 |
| XL9535 SD chip select | IO7 (preserved, input at expander power-on) |

Power comes through a TP4065 charger and RT9080 LDO. Settings → About shows the raw battery sense voltage,
sampled on demand at most once every 10 seconds. Measure on battery power with USB disconnected because
the charger skews the ADC reading.
The Home battery icon stays neutral because the board has no VBUS or charge-state telemetry. TLS uses SNTP
to obtain time after a cold boot. Cached and built-in recipes remain accessible offline.

**AMOLED pinout:** QSPI D0–D3 = 11/13/14/15, SCLK 12, CS 10, RST 17, LCD_EN 16 (active high),
I²C SDA 7 / SCL 6, touch INT 9 (shared with PCF8563 INT). This board has the SY6970 charger (0x6A),
PCF8563 RTC and the No-Battery Mode setting.

**BOOT (GPIO 0):** short press wakes the screen or goes back. Hold for three seconds from Home or a
screen with back navigation to open Settings. The serial log and Settings → About show the detected
touch model. BOOT wake and back work on supported boards without touch.

## Build

Requirements: PlatformIO Core 6.x (tested with 6.2.0), Python 3, and — for native tests — any host C++17
compiler as `g++`. Every dependency is pinned; `docs/build-lock.md` records what resolved.

```sh
pio run                              # default is t_rgb_21
pio test -e native                   # host-side tests
pio test -e t_rgb_21 --without-uploading --without-testing  # compile embedded tests
```

| Env | Purpose |
|---|---|
| `t_rgb_21` | Default T-RGB release image. |
| `t_rgb_21_rev2` | T-RGB release image with the V2 panel table, timing and RGB pin order. |
| `tdisplay_amoled_175` | T-Display-S3 AMOLED release image. |
| `dev` | Extends `t_rgb_21` and seeds **Wi-Fi only** from `include/secrets.h` (gitignored) into NVS when NVS has none. Copy `include/secrets.example.h` → `include/secrets.h`. **An `env:dev` image contains your Wi-Fi password.** |
| `native` | Host unit tests (`test/test_native_*`). |

Compile-time switches (all default to the safe setting):

| Flag | Default | Meaning |
|---|---|---|
| `XB_SEND_BYPASS` | `1` | Bypass water is sent in `8102` as float volume (ml) + float temperature × 10 + dose (layout hardware-observed by XBRW, same in HomoLand's APK-decoded `build_a6`). 0 restores the old view-only rule. |
| `XB_SEND_TEA` | `1` | Tea recipes are uploaded with `4513` (A4, A6, `4513`; no cup frame) and left on the machine's pre-start screen; the tea start code `4512` is forbidden. Starting a loaded tea from the machine's own control is **unverified**. 0 restores view-only tea. |
| `XB_ALLOW_BYPASS_ACK` | `0` | Only with `XB_SEND_BYPASS=0`: send bypass recipes **without** the bypass after an acknowledgement screen. |
| `XB_CENTER_POUR_QUALIFIED` | `1` | Centre pours are sent as `[pattern 0, vibration]`, independent bytes per the official app (HomoLand APK decode; the captured "single dot" `00 01` is centre + vibrate-before). 0 restores the old gate (PLAN R14). |
| `XB_QUALIFIED_CUP_MASK` | `0x0F` | Coffee cup types that may be sent (bit n = cupType n). All four by default: cupType is not on the BLE wire, every cup gets the same frames (as XBRW). Narrow it to re-introduce a per-vessel gate. |
| `XB_QSPI_HZ` | 40 MHz | AMOLED panel clock. LilyGO's example uses 8 MHz. |
| `XB_TRGB_INIT_I2C_HZ` | `400000` | T-RGB panel initialization clock. Set to `1000000` to try LilyGO's speed, which exceeds the XL9535's 400 kHz rating. |
| `XB_RGB_PCLK_HZ` | 8 MHz / 10 MHz | T-RGB pixel clock in Hz. The V2 default is 10 MHz. |
| `XB_RGB_SYNC_LAST_FLUSH` | `1` | T-RGB waits up to one frame before copying the last LVGL flush. Set to `0` to disable the wait. |
| `XB_TOUCH_SWAP_XY`, `XB_TOUCH_MIRROR_X`, `XB_TOUCH_MIRROR_Y` | `0` | T-RGB touch orientation. Swapping is applied before mirroring and clamping to 0…479. |
| `XB_TLS_INSECURE` | off | Bench only: disables certificate validation and prints a banner. Never in a build you log in with. |
| `XB_BENCH` | off | Serial log of every outbound write and the heap thresholds every 5 s. |
| `XB_CLOUD_WIRE_VARIANT` | `0` | 1 = raw (unquoted) Base64 list body, for bench diagnosis only. The firmware never probes variants at run time. |

`tools/check_forbidden_opcodes.py` runs before every board build: it fails the build if a commit /
pause / resume code literal appears anywhere in `src/` or our libraries outside
`lib/xbloom_proto/src/forbidden_codes.h`, or if NimBLE `writeValue` is called anywhere but `BleLink::send`.

### T-RGB display bandwidth

The ST7701S is initialized with 9-bit SPI via the expander at 400 kHz I²C by default. LilyGO measured
about 6 seconds at this speed. Expect the backlight to stay off until initialization completes and the
boot screen is drawn. A failed init transfer returns the bus to 400 kHz, resets the panel, and retries
the full table once. Touch and Grove run at 400 kHz.

The RGB peripheral reads one 460,800-byte PSRAM framebuffer, at 16 MB/s during active pixels on the 8 MHz
panel (about 27 fps) and 20 MB/s on the 10 MHz V2 panel (about 34 fps). LVGL uses one 24-row draw buffer
(23,040 bytes) in internal DMA-capable SRAM, with a logged PSRAM fallback. The firmware logs free internal
heap and the largest free block after LVGL initializes. `esp_lcd_panel_draw_bitmap` copies each rectangle
to the framebuffer and writes back its cache lines before the draw buffer is reused.

The pinned Arduino SDK uses 80 MHz octal PSRAM and has `CONFIG_SPIRAM_TRY_ALLOCATE_WIFI_LWIP` enabled and
`CONFIG_LCD_RGB_ISR_IRAM_SAFE` disabled. ESP-IDF 4.4.6 exposes a single framebuffer with continuous scanout
and restarts DMA at each VSYNC end, so a bandwidth-related shift normally clears on the next frame. This
version has no bounce-buffer support, framebuffer-count setting, framebuffer getter or public restart API.
The last LVGL flush can wait for the next VSYNC, bounded by one frame period and capped at 40 ms for clock
overrides. This reduces tearing on that copy. Earlier chunks still share the live framebuffer. Flash
writes (NVS, LittleFS) can stall PSRAM access and briefly glitch the image. Screen sleep turns the
backlight off and keeps touch and panel scanout active for wake. [ESP-IDF 4.4.6 RGB driver](https://github.com/espressif/esp-idf/blob/v4.4.6/components/esp_lcd/src/esp_lcd_rgb_panel.c)

## Flash

```sh
pio run -e t_rgb_21 -t upload                       # select t_rgb_21_rev2 for a V2 panel
pio device monitor -b 115200                         # boot log: [boot] psram/power/display/touch, [heap]
```

ESP32-S3 boot-mode tips:

* The build enables native USB Serial/JTAG CDC (`ARDUINO_USB_MODE=1`, `ARDUINO_USB_CDC_ON_BOOT=1`).
  A USB terminal is optional. If upload cannot find or open
  the port (blank board, crashed firmware, port busy): **hold BOOT, tap RST, release BOOT** — the chip
  enters the ROM download mode and appears as a new serial port. Upload again, then tap RST to run.
* After flashing from download mode the S3 sometimes stays in it; tap RST once.
* Close any serial monitor before uploading. On Linux you may need to be in the `dialout` group.
* To start over completely, `pio run -t erase` wipes NVS and LittleFS. Then upload.

## First-time setup (provisioning)

Nothing secret is in the firmware; Wi-Fi and the xBloom login are entered at run time.

**A. With a phone (recommended — SoftAP portal)**

1. On first boot (no Wi-Fi, no account) the screen shows **SET UP WITH YOUR PHONE**: a Wi-Fi QR code plus
   the network name `xbloom-screen-XXXX` and a WPA2 passphrase (generated once per device and kept, so phones that remember the network can rejoin).
2. Scan the QR (or join manually), open **http://192.168.4.1** (most phones open it by themselves).
3. Pick your home Wi-Fi from the list of networks the device sees (signal bars, 🔒 = secured; *Rescan*
   refreshes, *Other network…* types a hidden SSID), enter its password → *Save Wi-Fi*. The on-screen
   keyboard path shows the same scanned list first. Then your xBloom email + password → *Log in*.
   The device connects, logs in once, discards the password, syncs your recipes (both the Studio and
   Original partitions) and caches them on the device.
4. The portal closes after a successful login, after 10 min without a setup action, after 30 min in
   any case, or when you leave the screen.
   Later: **Settings → SET UP WITH PHONE**.

**B. Without a phone — on-screen keyboard:** Setup → **USE KEYBOARD INSTEAD**, or Settings →
**USE KEYBOARD**: network name → Wi-Fi password → xBloom email → password. The keyboard is paged
(6 keys × 3 rows; the bottom key cycles pages `a-r`, `s-z`, `A-R`, `S-Z`, `123`, `[]{`). "skip"
skips a step.

**No account / recipes not in your account:** the device ships three sample recipes (from xbloom-ble's
examples). Turn **WEB SETUP** on in Settings, open the displayed `http://<ip>/`, and enter the six-digit PIN.
One client can exchange the PIN for a token bound to its IP address. Keep that browser tab open. Reloading
it loses the token and requires a new PIN from the device. Web Setup closes after three minutes, two minutes
after unlocking, or five wrong PINs, whichever comes first. A wrong PIN imposes a one-second wait between
attempts across all clients.

The page can **import a share link** (`https://share-h5.xbloom.com/?id=…`) or **add a recipe as JSON**
(schema in `lib/xbloom_cloud/src/xc_map.h`). Submit Wi-Fi and account credentials through the WPA2 SoftAP
portal or the on-screen keyboard. **SEND is disabled while either setup mode is open.**

STA Web Setup uses plain HTTP. Someone who can observe or modify LAN traffic can read the PIN and token,
alter the page or requests, and replay the token from the bound IP while it is valid. Another LAN client
can also exhaust the PIN attempts. Use Web Setup on a trusted local network and close it when finished.

**Using it:** Home → **RECIPES** → tap a card → **SEND TO MACHINE** → the screen says
**APPROVE ON MACHINE** → press the machine's control. The brew screen follows automatically (also for
brews started from the machine's dial). Close the xBloom phone app first: the machine accepts one
Bluetooth client at a time.

Stored on the device (NVS, namespace `xb`): Wi-Fi SSID + password, account email, member id, session
token, machine address, display settings. Recipe cache on LittleFS (`/recipes.json`, bound to the account;
`/local.json` for imports). **NVS is plaintext unless you enable flash encryption + NVS encryption**
(ESP-IDF "Flash Encryption" and "NVS Encryption"); without it anyone with the board and a USB cable can read
the Wi-Fi password and the token. Settings → LOG OUT removes token, member id, email and the account cache;
FORGET WI-FI removes the Wi-Fi credentials; FORGET EVERYTHING erases the NVS namespace and formats LittleFS.
Cache files are written to `*.tmp`, read back and verified, then renamed over the committed copy; a failed
write keeps the previous cache and the sync reports failure. A synced collection is capped at 2000 recipes.

## Safety

* **The firmware cannot start a brew.** There is no builder, queue message, setting, gesture or screen for
  the commit/start code (`8002` / `0x1F42`), pause (`40518`) or resume (`40524`) — nor FreeSolo, grinder,
  slot or mode writes. They exist only in `forbidden_codes.h` so tests can prove their absence.
* **One writer, one allowlist.** Every outbound byte goes through `xb::TxGate::write`
  (`lib/xbloom_proto/src/xb_txgate.cpp`). It re-reads the code from the bytes about to be sent, checks
  header/LEN/CRC, refuses forbidden codes in every state, and permits each allowlisted code only in its
  state (handshake/info not while armed or brewing; "back to home" 8022 only into an observed idle machine
  or after a cancel; staging frames only inside a load that started from a fresh observed idle; cancel only
  with a user-initiated token). A `static_assert` and `test_native_allowlist` prove the forbidden codes are
  absent; the only NimBLE `writeValue` call is private behind the gate.
* **Loads fail closed.** No automatic retry or replay. A lost ACK or link drop after staging shows
  **CHECK THE MACHINE** and only listens. A new send needs your new tap and a fresh idle observation:
  "back to home" (8022) is sent only on an idle report that arrived after the load's own handshake, and
  staging frames only while the state is known. A lost notification (RX overflow) aborts a load that has
  not staged anything ("DATA LOST - TRY AGAIN") and turns a partly staged one into CHECK THE MACHINE.
  A `0x1F` (armed/paused) seen before our recipe blob also stops the load. Notifications queued on a
  previous connection are discarded after a reconnect. SEND sends exactly the recipe version shown on
  Detail ("Recipe changed - reopen it" otherwise).
* **Status channel required.** The link is used only if FFE1 accepts write-without-response and FFE2's
  CCCD exists and acknowledges the subscription; otherwise the screen shows NO STATUS CHANNEL. A link
  that is up but has not reported a state yet shows NO STATE YET.
* **Failed bring-up stops.** Power enable (T-RGB) or PMIC (AMOLED) readback, PSRAM, panel, LVGL or
  queue failures show a diagnostic on serial and on screen if available. Radios stay off.
* **Cancel is a request**, behind a 1.5 s hold. The screen says CANCELLED only after the machine reports
  idle; otherwise NOT CONFIRMED / LINK LOST — use the machine's own controls.
* Bypass water is never sent. Recipes with bypass, tea recipes and Original-model recipes are view-only.
* Live data is shown honestly: water is a **mass** stream (grams), stage and time show "–" after a gap,
  estimates carry "~", temperature is the recipe **target**, not a measurement.
* Hardware gate still to do (PLAN §0, M3): with `XB_BENCH` write logging, a staged recipe must stay inert
  for 10 minutes across navigation, reconnect and reset, then brew from a physical press.

## What is untested on hardware

Firmware builds and host tests do not qualify the display or other peripherals on real hardware.

### T-RGB hardware checklist

- **Boot and power:** Cold boot with USB, then with battery alone. Check the serial boot status for PSRAM,
  expander power-enable readback, panel init and the expected touch model.
- **RGB order and timing:** Check solid red, green and blue, a neutral gray gradient, and single-pixel
  updates. Check that the rim is centered without clipping. Garbled or shifted colours from power-up
  on a V2 panel call for `t_rgb_21_rev2`.
- **Scanout under load:** Watch for image shifting, flicker or persistent tearing during BLE plus Wi-Fi
  activity, full-screen transitions and NVS/LittleFS writes. Check minimum free internal heap and the
  largest free block during a BLE-connected TLS handshake and redraw against PLAN §3. Confirm a transient
  shift clears promptly.
- **Touch:** Test the center and all four cardinal directions, drags, releases and wake. Check FT3267
  on the half-circle variant, CST820 on the full-circle variant, and GT911 on the 2.8" variant. Adjust
  `XB_TOUCH_*` flags for the panel orientation if needed. Confirm BOOT back and wake on a 2.1" board with
  touch absent.
- **Backlight:** Check low, mid and high, idle dimming, screen off and wake. Sweep all 16 nonzero pulse
  steps on the bench, including increases that wrap the step counter. [AW9364 datasheet](https://doc.awinic.com/doc/20230609wm/9f53ac5f-650f-41d3-9787-4aabfabd27cc.pdf)
- **Battery:** With USB unplugged, compare Settings → About battery sense against a multimeter across
  the battery terminals. Verify that the Home icon stays neutral.
- **Clock:** After a cold boot, check that cached recipes remain available offline and TLS waits for
  network time after Wi-Fi connects.

### AMOLED and shared hardware checks

* CO5300 init sequence, colour order (`LV_COLOR_16_SWAP`), column offset 6, even-aligned flushes,
  QSPI at 40 MHz, brightness register, sleep/wake; frame rate.
* Touch orientation (`465 − raw` on both axes), release events, the shared IRQ line.
* SY6970 register map (BQ25890-compatible layout assumed: REG07 watchdog, REG02 ADC, REG09 BATFET_DIS,
  REG0B/0E status) and cold boot without a battery.
* BLE: discovery, MTU negotiation (≥ 78 required), notifications, ACK pacing, arming (`0x1F`), the session
  start rule (does the machine report state after A4 alone? PLAN R15), both cancel wire forms (R17),
  centre-pour encoding (R14), A8 per vessel (R4).
* Cloud: TLS with the embedded bundle, the plain-JSON login, the quoted encrypted list body, paging. The
  firmware has **never contacted** `client-api.xbloom.com`. The pinned SDK's mbedTLS cannot check
  certificate dates, so the firmware checks the validity period of every certificate the server sends
  and of the CA bundle entry that verified the chain before writing a request. Board qualification still
  needs expired, future-dated, wrong-host and untrusted TLS chains and cancellation during a stalled
  connect, handshake, and response.
* SoftAP portal + QR on a phone, captive DNS, keyboard usability (52 px keys), dim/off, heap/coexistence
  thresholds of PLAN §3, the on-device tests in `test/test_embedded_*` (built, not run; the wipe and
  credential suites call the production handlers and use the `xbtest` NVS namespace / `/xbtest` files).
* Hold controls disarming when the finger slides off, Settings refreshing in place, recipe paging.

## Layout

```
platformio.ini  boards/  data/x509_crt_bundle.bin  include/{pins.h, lv_conf.h, secrets.example.h}
lib/xbloom_proto/   pure C++17: framing, TX allowlist gate, validation, blob, telemetry, tracker, load FSM
lib/xbloom_cloud/   pure C++: RSA chunking, base64, forms, recipeVo mapping, paging, cache codec
lib/hal/            board facade, ST7701S RGB and CO5300 QSPI drivers, touch/power/RTC, LVGL port
lib/SensorLib/      vendored MIT snapshot (touch, RTC)
src/main.cpp        bring-up order, queues, tasks
src/app/            events, NVS settings, credential slot, radio arbiter
src/machine/        BleLink (the only writeValue), Machine task
src/net/            Wi-Fi, SoftAP portal, HTTPS cloud client, RSA, recipe store, samples, Net task
src/ui/             theme tokens, widgets, screens, Doto fonts
test/               test_native_* (host), test_embedded_* (device), fixtures/ (labelled vectors)
tools/              forbidden-opcode check, CA bundle + font generators, RSA host check, yaml2recipe
```

## Licences and credits

Firmware: MIT (`LICENSE`). Third-party inventory: [`THIRD_PARTY.md`](THIRD_PARTY.md); texts in `docs/licenses/`.
No GPL code is linked: the display and charger drivers were written for this project instead of using
LilyGO's GPL-3.0 `Arduino_GFX` CO5300 class and `Arduino_DriveBus`.

* **xbloom-ble** (MIT, © 2026 Janczykkkko) — BLE protocol, frame builders, CRC, telemetry decoding, cloud
  client and test vectors, translated to C++.
* **XBRW / XBRW++** — protocol and cloud behaviour documented in its `docs/machine-integration/` (used as a
  behaviour reference; no `library/` source was translated) and the design system's palette and type scale
  (MIT, © 2026 Jesper Hessius, contributions only).
* **LilyGO** (MIT) — board definition, pin maps, ST7701S register tables, panel and touch reference;
  **SensorLib** (MIT, © 2022 lewis he).
* **LVGL** (MIT), **NimBLE-Arduino** (Apache-2.0), **ArduinoJson** (MIT), **Arduino-ESP32 / ESP-IDF**
  (LGPL-2.1 / Apache-2.0), **Doto** and **Montserrat** fonts (SIL OFL 1.1), Mozilla CA store (MPL-2.0).
