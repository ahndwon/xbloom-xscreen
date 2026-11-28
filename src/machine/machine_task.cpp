#include "machine_task.h"

#include <Arduino.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <string.h>

#include "app/events.h"
#include "app/radio_arbiter.h"
#include "app/settings.h"
#include "ble_link.h"
#include "net/cloud_client.h"
#include "net/recipe_store.h"
#include "xb_codes.h"
#include "xb_linkwatch.h"
#include "xb_userpause.h"
#include "xb_machine_fsm.h"

namespace machine {

namespace {
constexpr size_t kTxLog = 48, kRxLog = 12;
TxLogEntry s_tx[kTxLog];
RxLogEntry s_rxl[kRxLog];
size_t s_txHead = 0, s_txCount = 0, s_rxHead = 0, s_rxCount = 0;
portMUX_TYPE s_logMux = portMUX_INITIALIZER_UNLOCKED;

const char* codeName(uint16_t c) {
  switch (c) {
    case xb::CMD_HANDSHAKE: return "8100 handshake";
    case xb::CMD_STATUS_QUERY: return "8022 home";
    case xb::CMD_INFO_REQUEST: return "40521 info";
    case xb::CMD_BYPASS_DOSE: return "8102 dose";
    case xb::CMD_SET_CUP: return "8104 cup";
    case xb::CMD_POURS_GRIND: return "8001 pours";
    case xb::CMD_POURS_NO_GRIND: return "8004 pours-no-grind";
    case xb::CMD_CANCEL: return "40519 cancel";
    case xb::EVT_STATE: return "8023 state";
    case xb::EVT_WATER: return "water";
    case xb::EVT_CUP: return "cup";
    case xb::EVT_MODE: return "11518 mode";
    default: return "";
  }
}

void hexOut(const uint8_t* d, size_t n, size_t cap) {
  for (size_t i = 0; i < n && i < cap; ++i) Serial.printf("%02x", d[i]);
  if (n > cap) Serial.printf("..(+%u)", unsigned(n - cap));
}

void fsmTrace(void*, const char* m) { Serial.printf("[ble] fsm: %s\n", m); }

void logTx(void*, const uint8_t* d, size_t n, xb::TxResult r) {
  TxLogEntry e = {millis(), uint16_t(n >= 5 ? d[3] | (d[4] << 8) : 0), uint8_t(n > 255 ? 255 : n), uint8_t(r)};
  portENTER_CRITICAL(&s_logMux);
  s_tx[s_txHead] = e;
  s_txHead = (s_txHead + 1) % kTxLog;
  if (s_txCount < kTxLog) ++s_txCount;
  portEXIT_CRITICAL(&s_logMux);
  // Every outbound frame (no secrets travel over BLE: recipe parameters only).
  Serial.printf("[ble] tx 0x%04X %s len %u -> %s : ", e.code, codeName(e.code), unsigned(n), xb::txResultName(r));
  hexOut(d, n, 48);
  Serial.println();
}

// Device->app notification names (XBRW docs/machine-integration/ble-protocol.md, "Notifications").
const char* rxName(uint16_t c) {
  switch (c) {
    case 0x1FA4: return "8100 handshake ack";
    case 0x1F4B: return "8011 machine awake";
    case 0x1F49: return "8009 machine sleeping";
    case 0x1F57: return "8023 state";
    case 0x9E49: return "40521 machine info";
    case 0x9E4B: return "40523 water volume (dispensed, f32 mg)";
    case 0x5015: return "20501 scale/cup weight (f32 g)";
    case 0x290B: return "10507 scale weight (alt)";
    case 0x2CF7: return "11511 mode switch ack";
    case 0x2CF6: return "11510 easy recipe ack";
    case 0x2CF8: return "11512 recipe order ack";
    case 0x9E4E: return "40526 back to normal";
    case 0x9E36: return "40502 grinder start";
    case 0x9E3A: return "40506 brewer start";
    case 0x9E3B: return "40507 grinder stop";
    case 0x9E3E: return "40510 pour start";
    case 0x9E3F: return "40511 brewer stop";
    case 0x9E40: return "40512 enjoy";
    case 0x9E41: return "40513 enjoy (2)";
    case 0x9E43: return "40515 pour volume at pause";
    case 0x9E44: return "40516 pour resumed";
    case 0x9E45: return "40517 error: idling";
    case 0x9E48: return "40520 bypass";
    case 0x9E4A: return "40522 no water";
    case 0x200B: return "8203 error: gear position";
    default: {
      const char* n = codeName(c);
      return n[0] ? n : "(unnamed)";
    }
  }
}

// RX log: every distinct code is printed once (raw hex + name); repeats of streams and awake
// pings are only counted, with a one-line summary every 10 s. A state frame is printed whenever
// the state value changes; info and brew events are printed every time (they matter and are rare).
uint32_t s_rxFrames = 0;
struct SeenCode {
  uint16_t code;
  uint32_t count;
};
SeenCode s_seen[32];
int s_seenN = 0;
uint32_t s_lastSummary = 0;
int s_lastStateLogged = -1;
uint32_t s_ffe3Count = 0;

void rxSeenReset() {
  s_seenN = 0;
  s_lastStateLogged = -1;
  s_ffe3Count = 0;
}

bool isQuietRepeat(uint16_t c) {
  return c == xb::EVT_WATER || c == xb::EVT_CUP || c == 0x1F4B || c == 0x290B || c == 0x1FA4 || c == 0x1F49;
}

// Returns true the first time a code is seen on this connection.
bool noteCode(uint16_t c) {
  for (int i = 0; i < s_seenN; ++i)
    if (s_seen[i].code == c) {
      ++s_seen[i].count;
      return false;
    }
  if (s_seenN < int(sizeof s_seen / sizeof s_seen[0])) s_seen[s_seenN++] = {c, 1};
  return true;
}

void rxSummary(uint32_t now) {
  if (now - s_lastSummary < 10000 || !s_seenN) return;
  s_lastSummary = now;
  Serial.print("[ble] rx counts:");
  for (int i = 0; i < s_seenN; ++i) Serial.printf(" 0x%04X x%lu", s_seen[i].code, (unsigned long)s_seen[i].count);
  if (s_ffe3Count) Serial.printf(" ffe3 x%lu", (unsigned long)s_ffe3Count);
  Serial.println();
}

void logRxFrame(const xb::RxFrame& f, const uint8_t* raw, size_t rawLen) {
  const bool first = noteCode(f.code);
  bool show = first;
  if (f.code == xb::EVT_STATE && f.bodyLen >= 1 && int(f.body[0]) != s_lastStateLogged) show = true;
  if (!isQuietRepeat(f.code) && f.code != xb::EVT_STATE) show = true;  // events / info: always
  if (!show) return;
  if (f.code == xb::EVT_STATE && f.bodyLen >= 1) {
    s_lastStateLogged = f.body[0];
    const char* nm = xb::stateName(f.body[0]);
    Serial.printf("[ble] rx 0x1F57 8023 state 0x%02X %s : ", f.body[0], nm ? nm : "(unknown)");
  } else {
    Serial.printf("[ble] rx 0x%04X %s status 0x%02X body %u%s : ", f.code, rxName(f.code), f.status,
                  unsigned(f.bodyLen), first && isQuietRepeat(f.code) ? " (repeats counted only)" : "");
  }
  uint8_t tmp[96];
  const size_t c = rawLen < sizeof tmp ? rawLen : sizeof tmp;
  memcpy(tmp, raw, c);
  if (c >= 23 && f.code == xb::EVT_INFO)
    for (size_t i = 10; i < 23; ++i) tmp[i] = '*';  // serial
  hexOut(tmp, c, sizeof tmp);
  Serial.println();
}

// ffe3 is undocumented (XBRW ble-protocol.md: "no source documents what this is used for"; its
// frames are not 0x58-framed). Print the first one, then only count.
void logFfe3(const uint8_t* v, size_t n) {
  if (s_ffe3Count++ == 0) {
    Serial.printf("[ble] rx ffe3 len %u (undocumented, ignored; further ffe3 frames counted only): ", unsigned(n));
    hexOut(v, n, 48);
    Serial.println();
  }
}

void logRx(const xb::RxFrame& f) {
  RxLogEntry e = {};
  e.ms = millis();
  e.code = f.code;
  e.len = uint8_t(f.bodyLen > 255 ? 255 : f.bodyLen);
  const size_t n = f.bodyLen < sizeof e.bytes ? f.bodyLen : sizeof e.bytes;
  memcpy(e.bytes, f.body, n);
  if (f.code == xb::EVT_INFO) xb::maskInfoSerialInPlace(e.bytes, n);  // raw serial never stored
  portENTER_CRITICAL(&s_logMux);
  s_rxl[s_rxHead] = e;
  s_rxHead = (s_rxHead + 1) % kRxLog;
  if (s_rxCount < kRxLog) ++s_rxCount;
  portEXIT_CRITICAL(&s_logMux);
}

BleLink s_link;
LinkUi s_linkUi = LinkUi::Off;
uint32_t s_loadedId = 0;

void translate(const xb::FsmEvent& e) {
  using xb::FsmEvt;
  switch (e.type) {
    case FsmEvt::LinkReady: postAppEvent(AppEvtType::LinkChanged, uint8_t(LinkUi::Ready)); break;
    case FsmEvt::LinkUnsupported: postAppEvent(AppEvtType::LinkChanged, uint8_t(LinkUi::Unsupported)); break;
    case FsmEvt::LinkDown: postAppEvent(AppEvtType::LinkChanged, uint8_t(LinkUi::Connecting)); break;
    case FsmEvt::StateChanged: postAppEvent(AppEvtType::MachineState, e.arg); break;
    case FsmEvt::InfoUpdated: postAppEvent(AppEvtType::InfoUpdated); break;
    case FsmEvt::LoadStep: postAppEvent(AppEvtType::LoadStep, e.arg); break;
    case FsmEvt::LoadArmed: postAppEvent(AppEvtType::LoadArmed); break;
    case FsmEvt::LoadFailed: postAppEvent(AppEvtType::LoadFailed, e.arg); break;
    case FsmEvt::LoadAmbiguous: postAppEvent(AppEvtType::LoadAmbiguous); break;
    case FsmEvt::LoadNotLoaded: postAppEvent(AppEvtType::LoadNotLoaded); break;
    case FsmEvt::BrewStarted: postAppEvent(AppEvtType::BrewStarted); break;
    case FsmEvt::BrewTerminal: postAppEvent(AppEvtType::BrewTerminal, e.arg); break;
    case FsmEvt::CancelConfirmed: postAppEvent(AppEvtType::CancelConfirmed); break;
    case FsmEvt::CancelNotConfirmed: postAppEvent(AppEvtType::CancelNotConfirmed); break;
    case FsmEvt::CancelLinkLost: postAppEvent(AppEvtType::CancelLinkLost); break;
  }
}

// ---- XS-5: link freshness, pull-down refresh, SEND that first brings the machine back
xb::LinkWatch s_watch;
bool s_reconnecting = false;       // we dropped the link on purpose (stale / refresh / pre-send)
uint32_t s_readyAt = 0;
uint32_t s_overrideId = 0;         // XS-6: the recipe that replaces the armed one            // when the session became Ready (0 = not ready)
bool s_refreshPending = false;     // Home pull-down: until the link + a state are back
uint32_t s_refreshAt = 0;
bool s_pending = false;            // a SEND held until the link / a woken machine is back
xb::Recipe s_pendRecipe;
uint32_t s_pendAt = 0, s_pendStepAt = 0;
xb::PreSend s_pendStep = xb::PreSend::Wait;
xb::LoadFail s_preFail = xb::LoadFail::None;  // shown until the next SEND / acknowledgement

const char* preSendName(xb::PreSend p) {
  switch (p) {
    case xb::PreSend::Load: return "load";
    case xb::PreSend::Connect: return "connect";
    case xb::PreSend::Reconnect: return "reconnect (stale link)";
    case xb::PreSend::Wake: return "wake (8100 + 40521)";
    case xb::PreSend::Wait: return "wait";
    case xb::PreSend::GiveUp: return "give up";
  }
  return "?";
}

void task(void*) {
  static xb::TxGate gate(s_link.gateTransport());
  gate.setLogger(logTx, nullptr);
  static xb::MachineFsm fsm(gate);
  fsm.setTrace(fsmTrace, nullptr);
  s_link.begin(g_q.bleRx);

  bool want = true;
  static xb::UserPause pause;  // XS-11: RAM only - every boot starts unpaused
  uint32_t nextAttempt = 0, backoff = 2000, lastSnap = 0, seenOverflow = 0;
  // XS-11: resume after a user pause - the normal scan / connect / backoff path, at once.
  auto resumeLink = [&](const char* why) {
    Serial.printf("[ble] user reconnect (%s): pause cleared, scanning\n", why);
    want = true;
    nextAttempt = millis();
    backoff = 2000;
    s_reconnecting = true;
  };
  // Drop the link now and let the normal path reconnect at once (scan, connect, 8100, state).
  auto forceReconnect = [&](const char* why) {
    Serial.printf("[ble] reconnect start: %s - dropping the link\n", why);
    s_reconnecting = true;
    s_watch.reset();
    want = true;
    nextAttempt = millis() + 300;
    backoff = 2000;
    s_link.disconnect();
  };
  // The original SEND path, unchanged: radio, then MachineFsm::requestLoad (A4 .. blob).
  auto startLoad = [&](xb::Recipe& r, uint32_t t) {
    if (!radio::tryAcquireForLoad()) {
      if (radio::portalUp()) postAppEvent(AppEvtType::Busy, 1, 0, "Close Wi-Fi setup first");
      else postAppEvent(AppEvtType::Busy, 2, 0, "Sync in progress");  // UI offers "stop sync and send"
      return;
    }
    xb::LoadFail why;
    Serial.printf("[machine] load %u requested: link %u, state %s0x%02X, %lu frames on this link\n",
                  unsigned(r.id), unsigned(fsm.link()), fsm.stateKnown() ? "" : "unknown/last ",
                  unsigned(fsm.state()), (unsigned long)s_rxFrames);
    if (fsm.requestLoad(r, t, why)) {
      s_loadedId = r.id;
    } else {
      Serial.printf("[machine] load refused: %s\n", xb::loadFailText(why));
      radio::release(radio::Owner::Machine);
      postAppEvent(AppEvtType::LoadFailed, uint8_t(why));
    }
  };
  int failures = 0;
  static uint8_t rec[xb::kMaxNotification + kRxRecordHeader];

  // One ordered consumer of every queued notification. Each record carries the connection
  // generation and its arrival time; records from a previous connection are discarded by the
  // FSM. An overflow is reported only after the records that did arrive were consumed.
  auto drainRx = [&](TickType_t wait) {
    for (;;) {
      const uint32_t epoch = s_link.rxEpoch();
      const size_t n = xMessageBufferReceive(g_q.bleRx, rec, sizeof rec, wait);
      if (n == 0) {
        // A receive that began with this epoch found nothing. BleLink rechecks the epoch just
        // before a state-dependent write, including for records that could not be queued.
        s_link.noteRxDrained(epoch);
        break;
      }
      if (n > kRxRecordHeader) {
        const uint32_t gen = xb::rdU32(rec), at = xb::rdU32(rec + 4);
        const uint8_t chan = rec[8];
        const uint8_t* v = rec + kRxRecordHeader;
        const size_t vn = n - kRxRecordHeader;
        if (chan == 3) {  // undocumented aux channel: never parsed, never affects control state
          logFfe3(v, vn);
          wait = 0;
          continue;
        }
        size_t off = 0, start = 0;
        xb::RxFrame f;
        xb::RxResult r;
        while ((r = xb::nextRxFrame(v, vn, off, f)) == xb::RxResult::Ok) {
          ++s_rxFrames;
          logRx(f);
          logRxFrame(f, v + start, off - start);
          start = off;
          fsm.onFrame(f, at, gen);
          if (fsm.takeMachineBrewStarted()) {
            const uint8_t st = fsm.brewStartedState();
            const char* nm = st ? xb::stateName(st) : "brew event";
            Serial.printf("[sync] machine brew activity (state 0x%02X %s) - pausing cloud work\n", unsigned(st),
                          nm ? nm : "?");
            radio::noteMachineActivity();
            cloud::abort();
          }
          if (const uint8_t ts = fsm.takeTransientActive()) {
            const char* nm = xb::stateName(ts);
            Serial.printf("[sync] machine state 0x%02X %s - not a brew, cloud work continues\n", unsigned(ts),
                          nm ? nm : "?");
          }
        }
        if (r != xb::RxResult::End) {
          Serial.printf("[ble] rx ffe2 unparsed at %u/%u (result %u): ", unsigned(off), unsigned(vn), unsigned(r));
          hexOut(v, vn, 48);
          Serial.println();
          if (gen == fsm.generation() && fsm.link() != xb::LinkState::Down) fsm.onBadFrame();
        }
      }
      wait = 0;
    }
    rxSummary(millis());
    const uint32_t ov = s_link.rxOverflow();
    if (ov != seenOverflow) {
      Serial.printf("[ble] rx OVERFLOW (%lu records dropped) - state forgotten until the machine reports again\n",
                    (unsigned long)(ov - seenOverflow));
      seenOverflow = ov;
      fsm.onRxOverflow(millis());
    }
  };

  for (;;) {
    uint32_t now = millis();

    // ---- link management
    if (!s_link.connected()) {
      if (s_link.takeDisconnected()) {
        // NimBLE disconnect: forget the machine state at once (Home never shows a cached IDLE),
        // then the attempt below reconnects with the usual backoff.
        fsm.onLinkDown(now);
        s_watch.reset();
        if (pause.paused()) Serial.println("[ble] link down: machine state cleared, paused by the user - not reconnecting");
        else
          Serial.printf("[ble] link down: machine state cleared, reconnecting (next attempt in %ld ms)\n",
                        long(int32_t(nextAttempt - now) > 0 ? int32_t(nextAttempt - now) : 0));
      }
      // No BLE scan/connect while the setup portal is up: the scan starves the SoftAP (coex) and
      // phones then report "not connected to the internet" for 192.168.4.1.
      const bool due = int32_t(now - nextAttempt) >= 0;
      if (!(pause.mayScan(want) && due && !radio::tlsActive() && !radio::portalUp())) {
        // Why no attempt right now (once per 5 s at most, and only when the reason changes or repeats).
        static uint32_t lastWhy = 0;
        if (now - lastWhy >= 5000) {
          lastWhy = now;
          if (pause.paused()) Serial.println("[ble] paused by the user: no scan (Settings RECONNECT / Home pull-down to resume)");
          else if (!want) Serial.println("[ble] idle: disconnected on request (Connect to resume)");
          else if (radio::portalUp()) Serial.println("[ble] waiting: setup portal is open");
          else if (radio::tlsActive()) Serial.println("[ble] waiting: cloud request in progress");
          else Serial.printf("[ble] waiting: retry in %lu ms (failures %d)\n", (unsigned long)(nextAttempt - now), failures);
        }
      }
      if (pause.mayScan(want) && due && !radio::tlsActive() && !radio::portalUp()) {
        s_linkUi = LinkUi::Scanning;
        char mac[24] = {0}, got[24] = {0};
        uint8_t type = 0, gotType = 0;
        settings::machine(mac, sizeof mac, type);
        bool found = false;
        const bool ok = s_link.connect(mac, type, got, sizeof got, gotType, found);
        now = millis();
        if (ok) {
          if (strcmp(mac, got) != 0) settings::setMachine(got, gotType);
          Serial.printf("[ble] machine ready to talk: %s\n", got);
          failures = 0;
          backoff = 2000;
          s_linkUi = LinkUi::Connecting;
          s_rxFrames = 0;
          rxSeenReset();
          s_watch.reset();
          fsm.onLinkUp(s_link.mtu(), now, s_link.generation());
          if (s_reconnecting) Serial.println("[ble] reconnect: link up, session (8100 handshake, state) starting");
        } else {
          const AttachFail af = s_link.lastAttachFail();
          const bool noStatus = af == AttachFail::NoStatusChar || af == AttachFail::NoCccd ||
                                af == AttachFail::SubscribeRejected || af == AttachFail::NoCommandChar;
          // phone app may hold the link; a failed subscription is reported as such
          s_linkUi = noStatus ? LinkUi::NoStatus : (found ? LinkUi::Connecting : LinkUi::NotFound);
          Serial.printf("[ble] attempt %d failed: %s, attach=%u, next in %lu ms\n", failures + 1,
                        found ? "machine seen" : "no xBloom advertising", unsigned(af), (unsigned long)backoff);
          nextAttempt = now + backoff;
          // Not advertising (off, or the phone app holds it): keep looking every <= 8 s so the
          // screen attaches soon after the phone lets go. Seen but refusing: back off to 30 s.
          const uint32_t cap = found ? 30000 : 8000;
          backoff = backoff * 2 < cap ? backoff * 2 : cap;
          ++failures;
          if (found && failures % 3 == 0) s_link.restartStack();  // never a silent reboot mid-brew
        }
      } else if (pause.paused()) {
        s_linkUi = LinkUi::Paused;
      } else if (!want) {
        s_linkUi = LinkUi::Off;
      }
    } else if (s_link.takeDisconnected()) {
      fsm.onLinkDown(now);
      s_watch.reset();
      Serial.println("[ble] link down (already reconnected): machine state cleared");
    } else if (radio::portalUp() && radio::owner() != radio::Owner::Machine) {
      // Setup portal up and nothing in flight: drop the link so Wi-Fi gets the radio (DHCP to the
      // phone failed while connected). It reconnects when the portal closes.
      Serial.println("[ble] portal up: disconnecting machine");
      s_link.disconnect();
    }
    if (s_link.connected() && fsm.link() == xb::LinkState::Ready) s_linkUi = LinkUi::Ready;
    if (s_link.connected() && fsm.link() == xb::LinkState::Unsupported) s_linkUi = LinkUi::Unsupported;

    // ---- receive: one ordered consumer of every frame
    drainRx(pdMS_TO_TICKS(20));

    // ---- commands
    MachineCmd c;
    while (xQueueReceive(g_q.machineCmd, &c, 0) == pdTRUE) {
      now = millis();
      switch (c.type) {
        case MachineCmdType::Connect:  // system: portal / web setup / OTA window closed
          if (pause.on(xb::UserPause::Cmd::SystemConnect) == xb::UserPause::Act::StayPaused) {
            Serial.println("[ble] system reconnect ignored: paused by the user");
            break;
          }
          want = true; nextAttempt = now; backoff = 2000;
          break;
        case MachineCmdType::UserDisconnect: {
          const bool staging = fsm.loadState() != xb::LoadState::None && fsm.loadState() != xb::LoadState::Armed &&
                               fsm.loadState() != xb::LoadState::Brewing;
          switch (pause.on(xb::UserPause::Cmd::Disconnect, staging)) {
            case xb::UserPause::Act::RefusedStaging:
              Serial.println("[ble] user disconnect refused: a recipe is being sent");
              postAppEvent(AppEvtType::Busy, 0, 0, "Wait for the send to finish");
              break;
            case xb::UserPause::Act::DropLink: {
              Serial.println("[ble] user disconnect: link dropped, auto-reconnect paused");
              const bool armed = fsm.loadState() == xb::LoadState::Armed ||
                                 (fsm.stateKnown() && fsm.state() == xb::ST_ARMED && !fsm.tracker().view(now).active);
              if (armed) Serial.println("[ble] user disconnect: armed recipe left on the machine, no cancel");
              if (s_pending) {
                s_pending = false;
                Serial.println("[machine] pre-send: dropped (user disconnect) - nothing sent");
              }
              s_reconnecting = false;
              s_refreshPending = false;
              s_watch.reset();
              s_link.disconnect();  // no frame of any kind first
              s_linkUi = LinkUi::Paused;
              break;
            }
            default: break;  // already paused
          }
          break;
        }
        case MachineCmdType::UserReconnect:
          if (pause.on(xb::UserPause::Cmd::Reconnect) == xb::UserPause::Act::Resume) resumeLink("settings");
          else { want = true; nextAttempt = now; backoff = 2000; }  // long-press: reconnect as before
          break;
        case MachineCmdType::Refresh:
          if (pause.on(xb::UserPause::Cmd::Refresh) == xb::UserPause::Act::Resume) {
            resumeLink("pull-down");  // a pull while paused means "reconnect"
            break;
          }
          // Home pull-down. Doubles as the field check of the reconnect path: the log shows
          // "refresh (pull-down)", "reconnect start", "reconnect: link up", "refresh: done".
          if (fsm.loadState() != xb::LoadState::None || fsm.tracker().view(now).active) {
            Serial.println("[ble] refresh (pull-down) ignored: a load / brew is in progress");
            break;
          }
          s_refreshPending = true;
          s_refreshAt = now;
          Serial.printf("[ble] refresh (pull-down): link %s, state %s0x%02X%s, last frame %lu ms ago\n",
                        s_link.connected() ? "up" : "down", fsm.stateKnown() ? "" : "unknown/", unsigned(fsm.state()),
                        fsm.asleep() ? " asleep" : "", (unsigned long)(fsm.lastRxAt() ? now - fsm.lastRxAt() : 0));
          if (s_link.connected()) forceReconnect("pull-down refresh");
          else { want = true; nextAttempt = now; backoff = 2000; Serial.println("[ble] reconnect start: pull-down refresh (link was down)"); s_reconnecting = true; }
          break;
        case MachineCmdType::Disconnect: want = false; s_link.disconnect(); break;
        case MachineCmdType::Forget:
          if (pause.on(xb::UserPause::Cmd::Forget) == xb::UserPause::Act::Resume) resumeLink("forget / re-pair");
          settings::forgetMachine();
          s_link.disconnect();
          want = true;
          nextAttempt = now + 500;
          break;
        case MachineCmdType::RefreshInfo: fsm.requestRefreshInfo(now); break;
        case MachineCmdType::LeaveCancel: {
          if (pause.on(xb::UserPause::Cmd::LeaveCancel) == xb::UserPause::Act::Ignore) {
            Serial.println("[machine] leave-cancel: paused by the user (no link) - nothing sent, no scan");
            break;
          }
          if (s_pending) {  // a SEND still held for the link / a woken machine: drop it
            s_pending = false;
            Serial.println("[machine] leave-cancel: held SEND dropped - nothing sent");
            break;
          }
          const unsigned id = unsigned(s_loadedId);
          const uint8_t st = fsm.state();
          switch (fsm.requestLeaveCancel(now)) {
            case xb::MachineFsm::Leave::Cancelled:
              Serial.printf("[machine] leave-cancel: armed %u -> 40519+8022\n", id);
              break;
            case xb::MachineFsm::Leave::PendingArm:
              Serial.printf("[machine] leave-cancel: %u blob sent - cancel when it arms (0x1F)\n", id);
              break;
            case xb::MachineFsm::Leave::AbortedBeforeArm:
              Serial.printf("[machine] leave-cancel: load %u aborted before arming - nothing armed\n", id);
              radio::release(radio::Owner::Machine);
              break;
            case xb::MachineFsm::Leave::SkippedActive:
              Serial.printf("[machine] leave-cancel: skipped (state %s0x%02X, brewing/paused) - the brew goes on\n",
                            fsm.stateKnown() ? "" : "unknown/", unsigned(st));
              break;
            case xb::MachineFsm::Leave::NotOurs:
              Serial.printf("[machine] leave-cancel: nothing armed by us (state %s0x%02X) - nothing sent\n",
                            fsm.stateKnown() ? "" : "unknown/", unsigned(st));
              break;
            case xb::MachineFsm::Leave::Failed:
              Serial.println("[machine] leave-cancel: cancel could not be written");
              break;
          }
          break;
        }
        case MachineCmdType::Acknowledge:
          if (fsm.overriding()) {  // left during the replace: the cancel stands, nothing is staged
            fsm.abortOverride();
            Serial.printf("[machine] override: abandoned - %u not staged\n", unsigned(s_overrideId));
            s_overrideId = 0;
          }
          fsm.acknowledgeOutcome();
          s_preFail = xb::LoadFail::None;
          if (s_pending) {  // the user left the send screen: never load behind their back
            s_pending = false;
            Serial.println("[machine] pre-send: cancelled (left the screen) - nothing sent");
          }
          break;
        case MachineCmdType::Cancel: fsm.requestCancel(now); break;  // user-initiated only
        case MachineCmdType::LoadRecipe: {
          if (pause.on(c.replace ? xb::UserPause::Cmd::Replace : xb::UserPause::Cmd::Send) ==
              xb::UserPause::Act::ReconnectFirst) {
            Serial.printf("[machine] %s %u refused: disconnected by the user - reconnect first (nothing sent)\n",
                          c.replace ? "replace" : "send", unsigned(c.recipeId));
            postAppEvent(AppEvtType::Busy, 6, 0, "Reconnect first");
            break;
          }
          xb::Recipe r;
          if (!store::byId(c.recipeId, r)) {
            postAppEvent(AppEvtType::LoadFailed, uint8_t(xb::LoadFail::Unsendable));
            break;
          }
          if (r.needsBypassAck && !c.bypassAcknowledged) {
            postAppEvent(AppEvtType::LoadFailed, uint8_t(xb::LoadFail::Unsendable));
            break;
          }
          // Send exactly the version the user saw on Detail; a sync in between changed it.
          if (xb::recipeFingerprint(r) != c.fingerprint) {
            postAppEvent(AppEvtType::Busy, 4, 0, "Recipe changed - reopen it");
            break;
          }
          if (radio::portalUp()) {
            postAppEvent(AppEvtType::Busy, 1, 0, "Close Wi-Fi setup first");
            break;
          }
          // No Grind: a temporary copy (8004, grind byte 0xFE, rpm 0); the store is not touched.
          if (c.noGrind) {
            if (!r.grinderOn) { postAppEvent(AppEvtType::LoadFailed, uint8_t(xb::LoadFail::Unsendable)); break; }
            r = xb::withoutGrinder(r);
            Serial.printf("[machine] load %u NO GRIND (8004)\n", unsigned(r.id));
          }
          s_preFail = xb::LoadFail::None;
          if (c.replace) {
            // XS-6: the user confirmed REPLACE. Only an armed, unstarted recipe (0x1F, no brew or
            // pause seen) is cancelled (40519, 8022), then the new one is staged after idle.
            xb::LoadFail why;
            if (!radio::tryAcquireForLoad()) {
              postAppEvent(AppEvtType::Busy, 2, 0, "Sync in progress");
              break;
            }
            Serial.printf("[machine] override: cancel armed %u -> %u (state 0x%02X)\n", unsigned(s_loadedId),
                          unsigned(r.id), unsigned(fsm.state()));
            if (fsm.requestOverride(r, now, why)) {
              s_overrideId = r.id;
            } else {
              Serial.printf("[machine] override refused: %s - nothing sent\n", xb::loadFailText(why));
              radio::release(radio::Owner::Machine);
              postAppEvent(AppEvtType::LoadFailed, uint8_t(why));
            }
            break;
          }
          if (fsm.freshIdle(now, xb::LinkWatch::kQuietMs)) {
            startLoad(r, now);
          } else {
            // XS-5: the link is down / stale, or the machine sleeps / its state is unknown. Hold
            // the SEND, bring the machine back first (connect / reconnect / 8100 + 40521), then load.
            s_pending = true;
            s_pendRecipe = r;
            s_pendAt = now;
            s_pendStepAt = 0;
            s_pendStep = xb::PreSend::Wait;
            Serial.printf("[machine] pre-send: holding load %u - link %s%s, state %s0x%02X%s, last frame %lu ms ago (recover first)\n",
                          unsigned(r.id), s_link.connected() ? "up" : "DOWN", s_watch.stale() ? " (stale)" : "",
                          fsm.stateKnown() ? "" : "unknown/", unsigned(fsm.state()), fsm.asleep() ? " ASLEEP" : "",
                          (unsigned long)(fsm.lastRxAt() ? now - fsm.lastRxAt() : 0));
          }
          break;
        }
      }
    }

    // ---- time: consume anything that arrived meanwhile, so state-dependent writes in tick()
    // are decided on all pending control traffic.
    drainRx(0);
    now = millis();
    fsm.tick(now);

    // ---- XS-5: link freshness (see xb_linkwatch.h for N)
    switch (s_watch.tick(now, s_link.connected() && fsm.link() == xb::LinkState::Ready, fsm.lastRxAt())) {
      case xb::LinkWatch::Action::Probe:
        Serial.printf("[ble] link quiet %lu ms: probing with 40521 info\n", (unsigned long)(now - fsm.lastRxAt()));
        fsm.requestInfoProbe(now);  // silent; 8100 would beep
        break;
      case xb::LinkWatch::Action::Stale:
        Serial.printf("[ble] link STALE: no frame for %lu ms after the probe\n", (unsigned long)(now - fsm.lastRxAt()));
        if (fsm.loadState() == xb::LoadState::None) forceReconnect("stale link");
        break;
      default:
        break;
    }
    if (fsm.link() != xb::LinkState::Ready) s_readyAt = 0;
    else if (!s_readyAt) s_readyAt = now ? now : 1;
    if (s_reconnecting && s_readyAt && (fsm.stateKnown() || now - s_readyAt > 8000)) {
      s_reconnecting = false;  // a machine that reports no state still has a live link
      if (fsm.stateKnown()) Serial.printf("[ble] reconnect success: state 0x%02X\n", unsigned(fsm.state()));
      else Serial.println("[ble] reconnect success: link ready, no state reported yet");
    }
    if (s_refreshPending) {
      if (fsm.link() == xb::LinkState::Ready && fsm.stateKnown() && !s_reconnecting && now - s_refreshAt > 500) {
        s_refreshPending = false;
        Serial.printf("[ble] refresh: done in %lu ms (state 0x%02X)\n", (unsigned long)(now - s_refreshAt), unsigned(fsm.state()));
      } else if (now - s_refreshAt > xb::kPreSendMs) {
        s_refreshPending = false;
        Serial.println("[ble] refresh: machine did not come back (link / state)");
      }
    }
    // ---- XS-5: a held SEND
    if (s_pending) {
      xb::PreSendView v;
      v.linkUp = s_link.connected();
      v.linkReady = v.linkUp && fsm.link() == xb::LinkState::Ready;
      v.freshIdle = fsm.freshIdle(now, xb::LinkWatch::kQuietMs);
      v.stale = s_watch.stale();
      v.asleepOrUnknown = fsm.asleep() || !fsm.stateKnown();
      const xb::StateClass sc = xb::classifyState(fsm.state());
      v.recoverable = fsm.stateKnown() && sc == xb::StateClass::Recoverable && !fsm.tracker().view(now).active;
      v.busyNotIdle = fsm.stateKnown() && !xb::isIdleState(fsm.state()) && !v.recoverable;
      v.waitedMs = now - s_pendAt;
      const xb::PreSend step = xb::preSend(v);
      const bool repeat = step == s_pendStep && s_pendStepAt && now - s_pendStepAt < xb::kPreSendRetryMs;
      if (step == xb::PreSend::Load) {
        s_pending = false;
        Serial.printf("[machine] pre-send: machine back after %lu ms (state 0x%02X) - loading\n",
                      (unsigned long)v.waitedMs, unsigned(fsm.state()));
        startLoad(s_pendRecipe, now);
      } else if (step == xb::PreSend::GiveUp) {
        s_pending = false;
        s_preFail = xb::LoadFail::NoResponse;
        Serial.printf("[machine] pre-send: gave up after %lu ms - nothing sent\n", (unsigned long)v.waitedMs);
        postAppEvent(AppEvtType::LoadFailed, uint8_t(xb::LoadFail::NoResponse));
      } else if (step != xb::PreSend::Wait && !repeat) {
        s_pendStep = step;
        s_pendStepAt = now;
        Serial.printf("[machine] pre-send: %s\n", preSendName(step));
        if (step == xb::PreSend::Connect) { want = true; nextAttempt = now; backoff = 2000; s_reconnecting = true; }
        else if (step == xb::PreSend::Reconnect) forceReconnect("pre-send (stale link)");
        else if (step == xb::PreSend::Wake) {
          const char* nm = xb::stateName(fsm.state());
          Serial.printf("[machine] pre-send: wake from state %s0x%02X %s (8100 handshake + 40521)\n",
                        fsm.stateKnown() ? "" : "unknown/", unsigned(fsm.state()), nm ? nm : "(undocumented)");
          if (!fsm.requestRefreshInfo(now, /*forceHandshake=*/true))
            Serial.println("[machine] pre-send: wake not sendable in this state (gate) - waiting for idle");
        }
      }
    }
    // Collect this tick's events. If an outcome is among them, the snapshot that carries the
    // frozen result is published *before* the events, so the UI never pairs an outcome with a
    // previous snapshot; the UI also navigates from terminal.seq alone if an event is dropped.
    xb::FsmEvent evs[24];
    size_t nev = 0;
    bool urgent = false;
    while (nev < 24 && fsm.popEvent(evs[nev])) {
      const xb::FsmEvt t = evs[nev].type;
      if (t == xb::FsmEvt::BrewTerminal || t == xb::FsmEvt::CancelConfirmed ||
          t == xb::FsmEvt::CancelNotConfirmed || t == xb::FsmEvt::CancelLinkLost || t == xb::FsmEvt::LoadFailed ||
          t == xb::FsmEvt::LoadAmbiguous || t == xb::FsmEvt::LoadArmed || t == xb::FsmEvt::LoadNotLoaded)
        urgent = true;
      ++nev;
    }

    // Hold the radio while anything is staged or brewing (incl. dial-started brews); release after.
    const xb::BrewView bv = fsm.tracker().view(now);
    if (radio::owner() == radio::Owner::Idle &&
        (bv.active || fsm.loadState() != xb::LoadState::None || (fsm.stateKnown() && xb::stateIsActive(fsm.state()))))
      radio::tryAcquire(radio::Owner::Machine);
    if (radio::owner() == radio::Owner::Machine && fsm.loadState() == xb::LoadState::None && !bv.active &&
        bv.phase != xb::BrewPhase::Armed && fsm.cancelState() != xb::CancelState::Requested &&
        fsm.cancelState() != xb::CancelState::Retrying && !(fsm.stateKnown() && xb::stateIsActive(fsm.state())))
      radio::release(radio::Owner::Machine);

    // ---- snapshot <= 10 Hz (immediately when an outcome is pending)
    if (urgent || now - lastSnap >= 100) {
      lastSnap = now;
      MachineSnapshot s = {};
      s.link = s_linkUi;
      s.rssi = s_link.connected() ? s_link.rssi() : 0;
      s.mtu = s_link.mtu();
      s.stateKnown = fsm.stateKnown();
      s.state = fsm.state();
      xb::LoadFail why = xb::LoadFail::None;
      const bool can = fsm.canLoad(&why);
      // XS-5: link down / session starting / a sleeping machine's stale state are recovered by the
      // SEND itself (pre-send connect / wake), so SEND stays available for them.
      // XS-7: also a Recoverable state (standby 0x0A, brew-done 0x24, undocumented ...)
      const bool recoverable = pause.mayScan(want) && !s_pending &&
                               xb::sendRecoverable(why, fsm.stateKnown(), fsm.state(), fsm.asleep(),
                                                   fsm.tracker().view(now).active);
      s.canLoad = (can || recoverable) && !s_pending && !radio::portalUp() && !pause.paused();
      s.loadBlock = uint8_t(s_pending ? xb::LoadFail::Busy : why);
      s.canCancel = fsm.canCancel();
      s.load = fsm.loadState();
      s.lastFail = s_preFail != xb::LoadFail::None ? s_preFail : fsm.lastLoadFail();
      s.loadStep = int8_t(fsm.loadStep());
      s.cancel = fsm.cancelState();
      s.brew = bv;
      s.info = fsm.info();
      s.infoFresh = fsm.infoFresh(now);
      s.waterLowReported = fsm.waterLowReported();
      s.loadedRecipeId = s_loadedId;
      s.terminal = fsm.terminal();
      s.rxOverflow = fsm.rxOverflows();
      s.rxBad = fsm.rxBadFrames();
      s.txRejected = gate.rejectedCount();
      s.txSent = gate.sentCount();
      s.nowMs = now;
      s.rxFrames = s_rxFrames;
      strlcpy(s.machineName, s_link.displayName(), sizeof s.machineName);
      s.asleep = fsm.asleep();
      s.refreshing = s_refreshPending;
      s.reconnecting = s_reconnecting || s_watch.stale();
      s.preparingSend = s_pending;
      s.rxAgeMs = fsm.lastRxAt() ? now - fsm.lastRxAt() : 0;
      s.canOverride = fsm.canOverride() && !s_pending && !radio::portalUp() && !pause.paused();
      s.overriding = fsm.overriding();
      s.userPaused = pause.paused();
      if (s.userPaused && !s_link.connected()) s.link = LinkUi::Paused;
      xQueueOverwrite(g_q.machineSnap, &s);
    }
    for (size_t i = 0; i < nev; ++i) {
      if (evs[i].type == xb::FsmEvt::LoadFailed)
        Serial.printf("[machine] load failed: %s\n", xb::loadFailText(xb::LoadFail(evs[i].arg)));
      else if (evs[i].type == xb::FsmEvt::StateChanged)
        Serial.printf("[machine] state -> 0x%02X\n", unsigned(evs[i].arg));
      else if (evs[i].type == xb::FsmEvt::OverrideStaging) {
        Serial.printf("[machine] override: staging %u (armed recipe cleared)\n", unsigned(s_overrideId));
        s_loadedId = s_overrideId;
        s_overrideId = 0;
      } else if (evs[i].type == xb::FsmEvt::LoadArmed)
        Serial.println("[machine] recipe armed - press the button on the machine to brew");
      translate(evs[i]);
    }
  }
}
}  // namespace

void start() { xTaskCreatePinnedToCore(task, "machine", 8192, nullptr, 3, nullptr, 1); }

size_t txLog(TxLogEntry* out, size_t n) {
  portENTER_CRITICAL(&s_logMux);
  const size_t c = n < s_txCount ? n : s_txCount;
  for (size_t i = 0; i < c; ++i) out[i] = s_tx[(s_txHead + kTxLog - 1 - i) % kTxLog];
  portEXIT_CRITICAL(&s_logMux);
  return c;
}

size_t rxLog(RxLogEntry* out, size_t n) {
  portENTER_CRITICAL(&s_logMux);
  const size_t c = n < s_rxCount ? n : s_rxCount;
  for (size_t i = 0; i < c; ++i) out[i] = s_rxl[(s_rxHead + kRxLog - 1 - i) % kRxLog];
  portEXIT_CRITICAL(&s_logMux);
  return c;
}

}  // namespace machine
