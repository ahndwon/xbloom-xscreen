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
#include "xb_machine_fsm.h"

namespace machine {

namespace {
constexpr size_t kTxLog = 48, kRxLog = 12;
TxLogEntry s_tx[kTxLog];
RxLogEntry s_rxl[kRxLog];
size_t s_txHead = 0, s_txCount = 0, s_rxHead = 0, s_rxCount = 0;
portMUX_TYPE s_logMux = portMUX_INITIALIZER_UNLOCKED;

void logTx(void*, const uint8_t* d, size_t n, xb::TxResult r) {
  TxLogEntry e = {millis(), uint16_t(n >= 5 ? d[3] | (d[4] << 8) : 0), uint8_t(n > 255 ? 255 : n), uint8_t(r)};
  portENTER_CRITICAL(&s_logMux);
  s_tx[s_txHead] = e;
  s_txHead = (s_txHead + 1) % kTxLog;
  if (s_txCount < kTxLog) ++s_txCount;
  portEXIT_CRITICAL(&s_logMux);
#ifdef XB_BENCH
  Serial.printf("[tx] %08lu code=0x%04X len=%u %s\n", (unsigned long)e.ms, e.code, e.len, xb::txResultName(r));
#endif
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

void task(void*) {
  static xb::TxGate gate(s_link.gateTransport());
  gate.setLogger(logTx, nullptr);
  static xb::MachineFsm fsm(gate);
  s_link.begin(g_q.bleRx);

  bool want = true;
  uint32_t nextAttempt = 0, backoff = 2000, lastSnap = 0, seenOverflow = 0;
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
        const uint8_t* v = rec + kRxRecordHeader;
        const size_t vn = n - kRxRecordHeader;
        size_t off = 0;
        xb::RxFrame f;
        xb::RxResult r;
        while ((r = xb::nextRxFrame(v, vn, off, f)) == xb::RxResult::Ok) {
          logRx(f);
          fsm.onFrame(f, at, gen);
          if (fsm.takeMachineBrewStarted()) {
            radio::noteMachineActivity();
            cloud::abort();
          }
        }
        if (r != xb::RxResult::End && gen == fsm.generation() && fsm.link() != xb::LinkState::Down)
          fsm.onBadFrame();
      }
      wait = 0;
    }
    const uint32_t ov = s_link.rxOverflow();
    if (ov != seenOverflow) {
      seenOverflow = ov;
      fsm.onRxOverflow(millis());
    }
  };

  for (;;) {
    uint32_t now = millis();

    // ---- link management
    if (!s_link.connected()) {
      if (s_link.takeDisconnected()) fsm.onLinkDown(now);
      // No BLE scan/connect while the setup portal is up: the scan starves the SoftAP (coex) and
      // phones then report "not connected to the internet" for 192.168.4.1.
      const bool due = int32_t(now - nextAttempt) >= 0;
      if (!(want && due && !radio::tlsActive() && !radio::portalUp())) {
        // Why no attempt right now (once per 5 s at most, and only when the reason changes or repeats).
        static uint32_t lastWhy = 0;
        if (now - lastWhy >= 5000) {
          lastWhy = now;
          if (!want) Serial.println("[ble] idle: disconnected on request (Connect to resume)");
          else if (radio::portalUp()) Serial.println("[ble] waiting: setup portal is open");
          else if (radio::tlsActive()) Serial.println("[ble] waiting: cloud request in progress");
          else Serial.printf("[ble] waiting: retry in %lu ms (failures %d)\n", (unsigned long)(nextAttempt - now), failures);
        }
      }
      if (want && due && !radio::tlsActive() && !radio::portalUp()) {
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
          fsm.onLinkUp(s_link.mtu(), now, s_link.generation());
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
      } else if (!want) {
        s_linkUi = LinkUi::Off;
      }
    } else if (s_link.takeDisconnected()) {
      fsm.onLinkDown(now);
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
        case MachineCmdType::Connect: want = true; nextAttempt = now; backoff = 2000; break;
        case MachineCmdType::Disconnect: want = false; s_link.disconnect(); break;
        case MachineCmdType::Forget:
          settings::forgetMachine();
          s_link.disconnect();
          want = true;
          nextAttempt = now + 500;
          break;
        case MachineCmdType::RefreshInfo: fsm.requestRefreshInfo(now); break;
        case MachineCmdType::Acknowledge: fsm.acknowledgeOutcome(); break;
        case MachineCmdType::Cancel: fsm.requestCancel(now); break;  // user-initiated only
        case MachineCmdType::LoadRecipe: {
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
          if (!radio::tryAcquireForLoad()) {
            if (radio::portalUp()) postAppEvent(AppEvtType::Busy, 1, 0, "Close Wi-Fi setup first");
            else postAppEvent(AppEvtType::Busy, 2, 0, "Sync in progress");  // UI offers "stop sync and send"
            break;
          }
          xb::LoadFail why;
          if (fsm.requestLoad(r, now, why)) {
            s_loadedId = r.id;
          } else {
            radio::release(radio::Owner::Machine);
            postAppEvent(AppEvtType::LoadFailed, uint8_t(why));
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
      s.canLoad = fsm.canLoad(&why) && !radio::portalUp();
      s.loadBlock = uint8_t(why);
      s.canCancel = fsm.canCancel();
      s.load = fsm.loadState();
      s.lastFail = fsm.lastLoadFail();
      s.loadStep = int8_t(fsm.loadStep());
      s.cancel = fsm.cancelState();
      s.brew = bv;
      s.info = fsm.info();
      s.infoFresh = fsm.infoFresh(now);
      s.loadedRecipeId = s_loadedId;
      s.terminal = fsm.terminal();
      s.rxOverflow = fsm.rxOverflows();
      s.rxBad = fsm.rxBadFrames();
      s.txRejected = gate.rejectedCount();
      s.txSent = gate.sentCount();
      s.nowMs = now;
      xQueueOverwrite(g_q.machineSnap, &s);
    }
    for (size_t i = 0; i < nev; ++i) translate(evs[i]);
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
