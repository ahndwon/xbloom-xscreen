#include "ble_link.h"

#include <Arduino.h>
#include <NimBLEDevice.h>
#include <string.h>
#include <strings.h>

#include <atomic>

namespace {
const NimBLEUUID kService("0000e0ff-3c17-d293-8e48-14fe2e4da212");
const NimBLEUUID kCharCommand("0000ffe1-0000-1000-8000-00805f9b34fb");
const NimBLEUUID kCharStatus("0000ffe2-0000-1000-8000-00805f9b34fb");
const NimBLEUUID kCharAux("0000ffe3-0000-1000-8000-00805f9b34fb");  // XBRW: also notifies, content unknown

MessageBufferHandle_t s_rx = nullptr;
NimBLEClient* s_client = nullptr;
NimBLERemoteCharacteristic* s_cmd = nullptr;
std::atomic<bool> s_disconnected{false};
std::atomic<uint32_t> s_rxOverflow{0};
std::atomic<uint32_t> s_rxEpoch{0};
std::atomic<uint32_t> s_gen{0};
std::atomic<uint16_t> s_maxRecord{514};
uint8_t s_rec[514 + kRxRecordHeader];  // used only from the NimBLE host task

// Runs in the NimBLE host task: copy only. No parsing, no LVGL, no blocking (PLAN.md §3).
void queueRecord(uint8_t chan, const uint8_t* data, size_t len) {
  if (!s_rx || !len) return;
  ++s_rxEpoch;  // odd until the record, or its loss, has been published
  if (len > s_maxRecord) {
    ++s_rxOverflow;
    ++s_rxEpoch;
    return;
  }
  const uint32_t g = s_gen, ms = millis();
  for (int i = 0; i < 4; ++i) {
    s_rec[i] = uint8_t(g >> (8 * i));
    s_rec[4 + i] = uint8_t(ms >> (8 * i));
  }
  s_rec[8] = chan;
  memcpy(s_rec + kRxRecordHeader, data, len);
  const size_t n = len + kRxRecordHeader;
  if (xMessageBufferSend(s_rx, s_rec, n, 0) != n) ++s_rxOverflow;  // new record lost
  ++s_rxEpoch;
}
void onNotify(NimBLERemoteCharacteristic*, uint8_t* data, size_t len, bool) { queueRecord(2, data, len); }
void onNotifyAux(NimBLERemoteCharacteristic*, uint8_t* data, size_t len, bool) { queueRecord(3, data, len); }

class ClientCb : public NimBLEClientCallbacks {
  void onConnect(NimBLEClient* c) override {
    Serial.printf("[ble] connected %s\n", c->getPeerAddress().toString().c_str());
  }
  void onDisconnect(NimBLEClient* c) override {
    s_disconnected = true;
    Serial.printf("[ble] disconnected %s (last error %d)\n", c->getPeerAddress().toString().c_str(),
                  c->getLastError());
  }
};

// Name match: "XBLOOM..." in any letter case (the adv name), anywhere in the name.
bool nameLooksLikeXbloom(const std::string& n) {
  static const char kWord[] = "xbloom";
  if (n.size() < sizeof kWord - 1) return false;
  for (size_t i = 0; i + sizeof kWord - 1 <= n.size(); ++i)
    if (strncasecmp(n.c_str() + i, kWord, sizeof kWord - 1) == 0) return true;
  return false;
}
ClientCb s_cb;
}  // namespace

bool BleLink::begin(MessageBufferHandle_t rx) {
  s_rx = rx;
  NimBLEDevice::init("");
  NimBLEDevice::setMTU(517);
  NimBLEDevice::setPower(ESP_PWR_LVL_P9);
  Serial.printf("[ble] stack up, own address %s\n", NimBLEDevice::getAddress().toString().c_str());
  return true;
}

void BleLink::restartStack() {
  Serial.println("[ble] restarting the BLE stack after repeated failures");
  disconnect();
  NimBLEDevice::deinit(true);
  s_client = nullptr;
  s_cmd = nullptr;
  delay(200);
  NimBLEDevice::init("");
  NimBLEDevice::setMTU(517);
  NimBLEDevice::setPower(ESP_PWR_LVL_P9);
}

bool BleLink::attach() {
  auto fail = [&](AttachFail f) {
    attachFail_ = f;
    return false;
  };
  const uint32_t t0 = millis();
  NimBLERemoteService* svc = s_client->getService(kService);
  if (!svc) {
    Serial.printf("[ble] discovery: service e0ff NOT found (%lu ms, err %d)\n", (unsigned long)(millis() - t0),
                  s_client->getLastError());
    std::vector<NimBLERemoteService*>* all = s_client->getServices(false);
    if (all) for (auto* s : *all) Serial.printf("[ble]   has service %s\n", s->getUUID().toString().c_str());
    return fail(AttachFail::NoService);
  }
  NimBLERemoteCharacteristic* cmd = svc->getCharacteristic(kCharCommand);
  NimBLERemoteCharacteristic* st = svc->getCharacteristic(kCharStatus);
  Serial.printf("[ble] discovery: service ok (%lu ms) ffe1=%s%s ffe2=%s%s\n", (unsigned long)(millis() - t0),
                cmd ? "yes" : "NO", cmd && cmd->canWriteNoResponse() ? "/wnr" : "",
                st ? "yes" : "NO", st && st->canNotify() ? "/notify" : "");
  // FFE1 must accept write-without-response (the only write form we use, PLAN.md §4.1).
  if (!cmd || !cmd->canWriteNoResponse()) return fail(AttachFail::NoCommandChar);
  if (!st || !st->canNotify()) return fail(AttachFail::NoStatusChar);
  // NimBLE 1.4.3 subscribe() returns true when the CCCD is missing: require it explicitly.
  if (!st->getDescriptor(NimBLEUUID(uint16_t(0x2902)))) {
    Serial.println("[ble] discovery: ffe2 has no CCCD");
    return fail(AttachFail::NoCccd);
  }
  mtu_ = s_client->getMTU();
  s_maxRecord = mtu_ > 3 ? uint16_t(mtu_ - 3) : 20;
  if (s_maxRecord > 514) s_maxRecord = 514;
  // Acknowledged CCCD write (write request): a rejected subscription fails the connect.
  if (!st->subscribe(true, onNotify, true)) {
    Serial.printf("[ble] subscribe ffe2 REJECTED (err %d)\n", s_client->getLastError());
    return fail(AttachFail::SubscribeRejected);
  }
  Serial.printf("[ble] subscribed ffe2, mtu %u\n", unsigned(mtu_));
  // ffe3 (Notify) is subscribed too, best effort: XBRW Transport.listenToEverythingThatTalks found
  // frames there that looked like "the machine never sends this" while only ffe2 was open.
  NimBLERemoteCharacteristic* aux = svc->getCharacteristic(kCharAux);
  if (aux && (aux->canNotify() || aux->canIndicate())) {
    const bool ok = aux->subscribe(aux->canNotify(), onNotifyAux, true);
    Serial.printf("[ble] ffe3 %s\n", ok ? "subscribed" : "subscribe refused (ignored)");
  } else {
    Serial.printf("[ble] ffe3 %s\n", aux ? "has no notify" : "not present");
  }
  s_cmd = cmd;
  attachFail_ = AttachFail::None;
  return true;
}

bool BleLink::connect(const char* rememberedMac, uint8_t addrType, char* macOut, size_t macCap, uint8_t& typeOut,
                      bool& found) {
  found = false;
  if (!s_client) {
    s_client = NimBLEDevice::createClient();
    s_client->setClientCallbacks(&s_cb, false);
    s_client->setConnectTimeout(10);
    // 15-30 ms interval, latency 0, 4 s supervision timeout (units: 1.25 ms / 10 ms).
    s_client->setConnectionParams(12, 24, 0, 400);
  }
  s_disconnected = false;
  NimBLEAddress target;
  bool haveTarget = false;
  // Always scan first, also with a remembered address: a direct connect to an address that is not
  // advertising (machine off, or held by the phone app) only times out and looked like
  // "CONNECTING" forever. The remembered machine wins when several are in range.
  const bool remembered = rememberedMac && rememberedMac[0];
  NimBLEAddress want;
  if (remembered) want = NimBLEAddress(std::string(rememberedMac), addrType);
  NimBLEScan* scan = NimBLEDevice::getScan();
  scan->setActiveScan(true);
  scan->setInterval(100);
  scan->setWindow(60);
  scan->setDuplicateFilter(true);
  Serial.printf("[ble] scan start (4 s)%s%s\n", remembered ? ", remembered " : "", remembered ? rememberedMac : "");
  const uint32_t ts = millis();
  NimBLEScanResults res = scan->start(4, false);
  std::string bestName;
  int unnamed = 0, matches = 0;
  int bestRssi = -127;
  bool lockedWanted = false;
  for (int i = 0; i < res.getCount(); ++i) {
    NimBLEAdvertisedDevice d = res.getDevice(i);
    const std::string name = d.getName();
    const bool byName = nameLooksLikeXbloom(name);
    const bool bySvc = d.isAdvertisingService(kService);
    const bool isWanted = remembered && d.getAddress() == want;
    const bool match = byName || bySvc || isWanted;
    if (!name.empty() || match) {
      Serial.printf("[ble]   '%s' %s rssi %d%s%s%s\n", name.c_str(), d.getAddress().toString().c_str(), d.getRSSI(),
                    match ? " MATCH" : "", bySvc ? " (service)" : "", isWanted ? " (remembered)" : "");
    } else {
      ++unnamed;
    }
    if (!match) continue;
    ++matches;
    // remembered address first, otherwise the strongest match
    if (isWanted || (!lockedWanted && d.getRSSI() > bestRssi)) {
      target = d.getAddress();  // carries the advertised address type (public/random)
      bestName = name;
      bestRssi = d.getRSSI();
      haveTarget = true;
      lockedWanted = lockedWanted || isWanted;
    }
  }
  Serial.printf("[ble] scan done: %d devices (%d unnamed), %d xBloom match(es), %lu ms\n", res.getCount(), unnamed,
                matches, (unsigned long)(millis() - ts));
  scan->clearResults();
  if (!haveTarget) return false;
  found = true;
  attachFail_ = AttachFail::None;
  ++s_gen;  // new generation before any notification of this connection can arrive
  drainedEpoch_ = 1;
  scan->stop();  // the controller must not be scanning while it initiates
  // err 574 = BLE_HS_ERR_HCI_BASE + 0x3E "connection failed to be established": the peer missed
  // the CONNECT_IND / first events. It is transient; retry right away while it still advertises.
  bool up = false;
  uint32_t tc = millis();
  for (int attempt = 1; attempt <= 3 && !up; ++attempt) {
    tc = millis();
    Serial.printf("[ble] connect %s (type %u) try %d\n", target.toString().c_str(), unsigned(target.getType()),
                  attempt);
    up = s_client->connect(target, true);
    if (!up) {
      const int err = s_client->getLastError();
      Serial.printf("[ble] connect FAILED err %d after %lu ms\n", err, (unsigned long)(millis() - tc));
      s_disconnected = false;  // a failed connect may report a disconnect
      delay(err == 574 ? 120 : 400);
    }
  }
  if (!up) return false;
  Serial.printf("[ble] link up in %lu ms, mtu %u\n", (unsigned long)(millis() - tc), unsigned(s_client->getMTU()));
  if (!attach()) {
    s_client->disconnect();
    return false;
  }
  strlcpy(macOut, target.toString().c_str(), macCap);
  {
    bool clean = !bestName.empty() && bestName.size() < sizeof name_;
    for (unsigned char ch : bestName)
      if (ch < 0x20 || ch >= 0x7F) clean = false;
    if (clean) {
      strlcpy(name_, bestName.c_str(), sizeof name_);
    } else {
      const std::string a = target.toString();  // "00:11:22:33:44:55"
      char h4[5] = {0};
      if (a.size() >= 17) {
        h4[0] = char(toupper(a[12])); h4[1] = char(toupper(a[13]));
        h4[2] = char(toupper(a[15])); h4[3] = char(toupper(a[16]));
      }
      snprintf(name_, sizeof name_, "xBloom %s", h4);
    }
  }
  typeOut = target.getType();
  return s_client->isConnected();
}

bool BleLink::connected() const { return s_client && s_client->isConnected() && s_cmd; }

bool BleLink::takeDisconnected() {
  if (!s_disconnected.exchange(false)) return false;
  s_cmd = nullptr;
  return true;
}

void BleLink::disconnect() {
  if (s_client && s_client->isConnected()) s_client->disconnect();
  s_cmd = nullptr;
}

int8_t BleLink::rssi() { return connected() ? int8_t(s_client->getRssi()) : 0; }

uint32_t BleLink::rxOverflow() const { return s_rxOverflow; }

uint32_t BleLink::rxEpoch() const { return s_rxEpoch; }

uint32_t BleLink::generation() const { return s_gen; }

// THE single outbound write. Reached only through TxGate (allowlist already enforced).
// Write-without-response: the command characteristic rejects Write Requests (PLAN.md §4.1).
bool BleLink::send(const uint8_t* data, size_t len, bool requireDrainedRx) {
  if (!connected()) return false;
  if (requireDrainedRx && ((drainedEpoch_ & 1) || drainedEpoch_ != rxEpoch())) return false;
  return s_cmd->writeValue(data, len, false);
}
