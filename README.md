# xbloom-screen

Firmware for the **LilyGO T-Display-S3 AMOLED 1.75"** (round 466×466) that shows your xBloom recipes,
**loads** one onto an **xBloom Studio** over Bluetooth LE, and shows machine status and live brew progress.

> **Unofficial.** Not affiliated with, endorsed by or supported by xBloom / TBDx Inc. The BLE protocol
> and the cloud API are reverse-engineered and may change at any time. "xBloom" is used only to name the
> compatible machine. Personal-use project.

**It never starts a brew.** Sending a recipe only *arms* the machine; you start the brew by pressing the
control **on the machine**. See [Safety](#safety).

Design and rationale: [`PLAN.md`](PLAN.md) (revision 2) and [`REVIEW.md`](REVIEW.md).

---

## Hardware

| Part | Detail |
|---|---|
| Board | LilyGO *T-Display-S3-AMOLED-1.43-1.75 V1.0*, **1.75" panel H0175Y003AM** |
| MCU | ESP32-S3R8: 16 MB QIO flash, 8 MB octal PSRAM |
| Display | CO5300 QSPI AMOLED 466×466 (own driver, `lib/hal/src/co5300.*`) |
| Touch | CST9217 at I²C 0x5A (SensorLib) |
| Power | SY6970 charger at I²C 0x6A (own register code, `lib/hal/src/sy6970.*`) |
| RTC | PCF8563 (clock holdover for TLS) |
| Button | BOOT (GPIO 0): short = back / wake, hold 3 s = Settings |
| Machine | xBloom **Studio**, protocol knowledge from firmware **V12.0D.500** only |

Pins (`include/pins.h`): QSPI D0–D3 = 11/13/14/15, SCLK 12, CS 10, RST 17, **LCD_EN 16** (driven high
before the panel init), I²C SDA 7 / SCL 6, TP_INT 9 (shared with the RTC interrupt, which stays off).
Only the 1.75" H0175Y003AM panel is supported (`-D XB_PANEL_H0175Y003AM`).

## Build

Requirements: PlatformIO Core 6.x (tested with 6.2.0), Python 3, and — for native tests — any host C++17
compiler as `g++`. Every dependency is pinned; `docs/build-lock.md` records what resolved.

```sh
pio run                              # = pio run -e tdisplay_amoled_175 (the default env)
pio test -e native                   # 131 host-side unit tests
pio test -e tdisplay_amoled_175      # on-device tests (needs the board attached)
```

| Env | Purpose |
|---|---|
| `tdisplay_amoled_175` | Release image. No credentials of any kind compiled in. |
| `dev` | Same + seeds **Wi-Fi only** from `include/secrets.h` (gitignored) into NVS when NVS has none. Copy `include/secrets.example.h` → `include/secrets.h`. **An `env:dev` image contains your Wi-Fi password — never share it.** |
| `native` | Host unit tests (`test/test_native_*`). |

Compile-time switches (all default to the safe setting):

| Flag | Default | Meaning |
|---|---|---|
| `XB_ALLOW_BYPASS_ACK` | `0` | 0: recipes with bypass water are **view-only** ("BYPASS: VIEW ONLY"). 1: they can be sent after an acknowledgement screen, **without** bypass (bypass is never sent). |
| `XB_CENTER_POUR_QUALIFIED` | `0` | Centre pours stay unsendable until their `00 00` encoding is qualified on a water-only run (PLAN R14). |
| `XB_QUALIFIED_CUP_MASK` | `1<<2` | Vessel types whose A8 values (110, 90) are qualified; only xDripper/Omni (cupType 2) by default (PLAN R4). |
| `XB_QSPI_HZ` | 40 MHz | Panel clock; drop to 8 MHz (the LilyGO example's value) if the image is corrupted. |
| `XB_TLS_INSECURE` | off | Bench only: disables certificate validation and prints a banner. Never in a build you log in with. |
| `XB_BENCH` | off | Serial log of every outbound write and the heap thresholds every 5 s. |
| `XB_CLOUD_WIRE_VARIANT` | `0` | 1 = raw (unquoted) Base64 list body, for bench diagnosis only. The firmware never probes variants at run time. |

`tools/check_forbidden_opcodes.py` runs before every board build: it fails the build if a commit /
pause / resume code literal appears anywhere in `src/` or our libraries outside
`lib/xbloom_proto/src/forbidden_codes.h`, or if NimBLE `writeValue` is called anywhere but `BleLink::send`.

## Flash

```sh
pio run -e tdisplay_amoled_175 -t upload            # add --upload-port /dev/ttyACM0 if needed
pio device monitor -b 115200                         # boot log: [boot] psram/power/display/touch, [heap]
```

ESP32-S3 boot-mode tips:

* The board enumerates as native USB CDC (`ARDUINO_USB_CDC_ON_BOOT=1`). If upload cannot find or open
  the port (blank board, crashed firmware, port busy): **hold BOOT, tap RST, release BOOT** — the chip
  enters the ROM download mode and appears as a new serial port. Upload again, then tap RST to run.
* After flashing from download mode the S3 sometimes stays in it; tap RST once.
* Close any serial monitor before uploading. On Linux you may need to be in the `dialout` group.
* To start over completely: `pio run -t erase` (wipes NVS + LittleFS too), then upload.

## First-time setup (provisioning)

Nothing secret is in the firmware; Wi-Fi and the xBloom login are entered at run time.

**A. With a phone (recommended — SoftAP portal)**

1. On first boot (no Wi-Fi, no account) the screen shows **SET UP WITH YOUR PHONE**: a Wi-Fi QR code plus
   the network name `xbloom-screen-XXXX` and a **one-time WPA2 passphrase** (new on every session).
2. Scan the QR (or join manually), open **http://192.168.4.1** (most phones open it by themselves).
3. Enter your home Wi-Fi → *Save Wi-Fi*. Then your xBloom email + password → *Log in*.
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
* **Failed bring-up stops.** No PSRAM / panel / LVGL → serial diagnostic loop; PMIC readback or queue
  allocation failure → reason on screen. Bluetooth and Wi-Fi are not started in either case.
* **Cancel is a request**, behind a 1.5 s hold. The screen says CANCELLED only after the machine reports
  idle; otherwise NOT CONFIRMED / LINK LOST — use the machine's own controls.
* Bypass water is never sent. Recipes with bypass, tea recipes and Original-model recipes are view-only.
* Live data is shown honestly: water is a **mass** stream (grams), stage and time show "–" after a gap,
  estimates carry "~", temperature is the recipe **target**, not a measurement.
* Hardware gate still to do (PLAN §0, M3): with `XB_BENCH` write logging, a staged recipe must stay inert
  for 10 minutes across navigation, reconnect and reset, then brew from a physical press.

## What is untested on hardware

Everything that needs the board or the machine. This code has been compiled and unit-tested on a host
only; **no part of it has run on a T-Display-S3 or talked to an xBloom yet.** In particular:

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
lib/hal/            CO5300 driver, SY6970, touch/RTC/board bring-up, LVGL port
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
* **LilyGO** (MIT) — board definition, pin map, panel/touch facts; **SensorLib** (MIT, © 2022 lewis he).
* **LVGL** (MIT), **NimBLE-Arduino** (Apache-2.0), **ArduinoJson** (MIT), **Arduino-ESP32 / ESP-IDF**
  (LGPL-2.1 / Apache-2.0), **Doto** and **Montserrat** fonts (SIL OFL 1.1), Mozilla CA store (MPL-2.0).
