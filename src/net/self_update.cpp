#include "self_update.h"

#include <Arduino.h>
#include <esp_heap_caps.h>
#include <esp_ota_ops.h>
#include <mbedtls/sha256.h>

#include <cstdlib>
#include <memory>
#include <new>

#include "app/radio_arbiter.h"
#include "app/settings.h"
#include "app/update_gate.h"
#include "app/update_ticket.h"
#include "app/version.h"
#include "cloud_tls.h"
#include "ota.h"
#include "ota_flash_pacing.h"
#include "ota_flash_scope.h"
#include "portal.h"
#include "update_roots.h"
#include "wifi_mgr.h"
#include "xb_http_body.h"
#include "xb_http_headers.h"

namespace upd {
namespace {

constexpr uint32_t kStepMs = 15000;
constexpr uint32_t kTotalMs = 600000;
constexpr size_t kChunk = 4096;
uint32_t s_id = 0, s_started = 0;
State s_state = State::Off;
bool s_radio = false, s_unordered = false;
uint8_t s_pct = 0;
const char* s_msg = "";
void (*s_publish)() = nullptr;
Manifest s_manifest;
const esp_partition_t* s_slot = nullptr;

void stage(State state, const char* msg = "") {
  s_state = state;
  s_msg = msg;
  if (s_publish) s_publish();
}

void releaseRadio() {
  if (!s_radio) return;
  s_radio = false;
  if (!ota::announcing()) {
    wifi::off();
    postAppEvent(AppEvtType::WifiDown);
  }
  radio::setPortalUp(false);
  postMachine(MachineCmdType::Connect);
}

void close() {
  releaseRadio();
  s_id = 0;
  stage(State::Off);
}

bool expired() { return millis() - s_started >= kTotalMs; }

otagate::Refuse eligibility(bool haveWifi) {
  MachineSnapshot machine{};
  xQueuePeek(g_q.machineSnap, &machine, 0);
  return gate(machine, haveWifi, radio::owner() == radio::Owner::Machine,
              portal::mode() != portal::Mode::Off || (!s_radio && radio::portalUp()), ota::isOpen(), s_radio);
}

bool stopped() {
  return !ticket.pending(s_id) || expired() || radio::owner() == radio::Owner::Machine;
}

void fail(const char* msg) {
  if (!ticket.pending(s_id)) { close(); return; }
  if (expired()) msg = "Update timed out";
  else if (radio::owner() == radio::Owner::Machine) msg = "Machine busy";
  releaseRadio();
  Serial.printf("[upd] %s\n", msg);
  stage(State::Failed, msg);
}

struct Free { void operator()(void* p) const { free(p); } };
using Buffer = std::unique_ptr<uint8_t, Free>;

Buffer buffer(size_t bytes) {
  auto* p = heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!p) p = malloc(bytes);
  return Buffer(static_cast<uint8_t*>(p));
}

void logHeap(const char* stageName) {
  Serial.printf("[upd] [heap] %s free=%u internal=%u largest=%u\n", stageName, unsigned(ESP.getFreeHeap()),
                unsigned(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)),
                unsigned(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL)));
}

class Response : public HttpHeaders {
 public:
  const char* get(const Url& url, char (&location)[kMaxUrl + 1], char (&line)[kMaxUrl + 32]) {
    if (!copy(url.host, host_, sizeof host_)) return "Invalid release URL";
    const auto err = tls_.openVerified(host_, kGithubRoots, stopped);
    if (err != xc::CloudErr::None)
      return err == xc::CloudErr::Tls ? "Secure connection failed" : "Update network error";
    logHeap("TLS connected");
    char headers[192];
    snprintf(headers, sizeof headers,
             " HTTP/1.1\r\nHost: %s\r\nUser-Agent: xbloom-xscreen/" XB_FW_VERSION
             "\r\nAccept: */*\r\nAccept-Encoding: identity\r\nConnection: close\r\n\r\n", host_);
    tls_.limitExchange(kStepMs);
    if (!send("GET ") || !send(url.target) || !send(headers)) return "Update network error";
    const char* error = HttpHeaders::read(tls_, line, location);
    if (code) Serial.printf("[upd] HTTP %d\n", code);
    if (locationLength > kMaxUrl)
      Serial.printf("[upd] Redirect too long location_len=%u cap=%u\n",
                    unsigned(locationLength), unsigned(kMaxUrl));
    if (error || redirect()) return error;
    body_ = HttpBody(chunked ? Framing::Chunked : lengthSeen ? Framing::Length : Framing::Close, length);
    tls_.limitExchange(0);
    return nullptr;
  }

  int read(uint8_t* out, size_t capacity) { return body_.read(tls_, out, capacity); }

 private:
  bool send(View text) {
    return tls_.write(reinterpret_cast<const uint8_t*>(text.data()), text.size()) == text.size();
  }

  char host_[64]{};
  cloud::CloudTls tls_;
  HttpBody body_;
};

template<class Consume>
const char* get(const char* initial, Consume consume) {
  struct Locations {
    char url[kMaxUrl + 1], location[kMaxUrl + 1], next[kMaxUrl + 1];
    char line[kMaxUrl + 32];
  };
  auto memory = buffer(sizeof(Locations));
  if (!memory) return "Not enough memory for update";
  auto& locations = *new (memory.get()) Locations;
  if (!copy(initial, locations.url, sizeof locations.url)) return "Invalid release URL";
  Redirects redirects;
  char tag[32]{};
  while (!stopped()) {
    Url target;
    if (!url(locations.url, target)) return "Invalid release URL";
    locations.location[0] = 0;
    Response response;
    logHeap("before TLS");
    if (const char* error = response.get(target, locations.location, locations.line)) return error;
    if (!response.redirect()) return consume(response, tag);
    View rejectedHost;
    if (const char* error = redirects.resolve(locations.url, locations.location, locations.next, rejectedHost)) {
      if (!rejectedHost.empty())
        Serial.printf("[upd] Disallowed redirect host %.*s\n", int(rejectedHost.size()), rejectedHost.data());
      return error;
    }
    Url next;
    if (!url(locations.next, next)) return "Invalid release redirect";
    if (next.host == kReleaseHost) {
      auto tail = next.target.substr(kReleasePath.size());
      copy(take(tail, '/'), tag, sizeof tag);
    }
    Serial.printf("[upd] redirect %.*s status=%d location_len=%u\n",
                  int(next.host.size()), next.host.data(), response.code, unsigned(response.locationLength));
    copy(locations.next, locations.url, sizeof locations.url);
  }
  return "Update network error";
}

const char* readManifest(Response& response, View redirectedTag) {
  auto bytes = buffer(kManifestBytes + 1);
  if (!bytes) return "Not enough memory for update";
  size_t got = response.length;
  const auto body = response.lengthSeen && got > kManifestBytes ? BodyResult::Oversized
                    : readBounded(response, bytes.get(), kManifestBytes, got);
  if (body == BodyResult::Oversized) {
    Serial.printf("[upd] manifest bytes%s%u cap=%u\n", response.lengthSeen ? "=" : ">=",
                  unsigned(got), unsigned(kManifestBytes));
    return "Manifest body too large";
  }
  if (body == BodyResult::Truncated) {
    Serial.printf("[upd] manifest received=%u\n", unsigned(got));
    return "Release body truncated";
  }
  const char* missing = nullptr;
  const char* error = parseManifest(View(reinterpret_cast<const char*>(bytes.get()), got),
                                    s_slot->size, s_manifest, missing);
  if (missing) Serial.printf("[upd] missing manifest field: %s\n", missing);
  if (error) return error;
  if (!redirectedTag.empty() && redirectedTag != s_manifest.tag) return "Invalid manifest version";
  return nullptr;
}

class Writer {
 public:
  bool begin(uint32_t) {
    active_ = esp_ota_begin(s_slot, OTA_WITH_SEQUENTIAL_WRITES, &handle_) == ESP_OK;
    return active_;
  }
  bool write(const uint8_t* bytes, size_t size) { return esp_ota_write(handle_, bytes, size) == ESP_OK; }
  void abort() {
    if (active_) esp_ota_abort(handle_);
    active_ = false;
  }
  bool finish() {
    Serial.println("[upd] sha256 OK");
    stage(State::Verifying);
    active_ = false;  // esp_ota_end consumes the handle, even on error
    return esp_ota_end(handle_) == ESP_OK;
  }
  bool setBoot() {
    if (esp_ota_set_boot_partition(s_slot) == ESP_OK) return true;
    ticket.unclaim(s_id);
    return false;
  }

 private:
  esp_ota_handle_t handle_{};
  bool active_ = false;
};

class Sha256 {
 public:
  Sha256() {
    mbedtls_sha256_init(&sha_);
    ready_ = mbedtls_sha256_starts_ret(&sha_, 0) == 0;
  }
  ~Sha256() { mbedtls_sha256_free(&sha_); }
  bool add(const uint8_t* bytes, size_t size) { return ready_ && mbedtls_sha256_update_ret(&sha_, bytes, size) == 0; }
  bool finish(uint8_t* out) { return ready_ && mbedtls_sha256_finish_ret(&sha_, out) == 0; }

 private:
  mbedtls_sha256_context sha_{};
  bool ready_;
};

const char* download(Response& response, View) {
  Serial.printf("[upd] image bytes=%u expected=%lu\n", unsigned(response.length), static_cast<unsigned long>(s_manifest.size));
  if (response.lengthSeen && response.length != s_manifest.size) return "Update size mismatch";
  Buffer bytes(static_cast<uint8_t*>(heap_caps_malloc(kChunk, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)));
  if (!bytes) return "Not enough memory for update";
  [[maybe_unused]] otaflash::Scope flashPacing;
  Writer writer;
  Sha256 sha;
  unsigned logged = 0;
  const auto progress = [&](uint32_t done, uint32_t total) {
    const uint8_t pct = uint8_t(uint64_t(done) * 100 / total);
    while (logged + 10 <= pct) {
      logged += 10;
      Serial.printf("[upd] %u%%\n", logged);
    }
    if (pct != s_pct) {
      s_pct = pct;
      s_publish();
    }
    vTaskDelay(1);
  };
  const auto claim = [] { return eligibility(true) == otagate::Refuse::None && !stopped() && ticket.claim(s_id); };
#ifdef XB_BOARD_TRGB21
  struct FirmwareReader {
    Response& response;
    int read(uint8_t* out, size_t count) { return otaflash::readBatch(response, out, count); }
  } reader{response};
#else
  auto& reader = response;
#endif
  switch (install(s_manifest, bytes.get(), kChunk, reader, writer, sha, stopped, progress, claim)) {
    case Result::Ok: return nullptr;
    case Result::Size: return "Update size mismatch";
    case Result::Checksum: return "Update checksum mismatch";
    case Result::Flash: return "Could not install update";
    case Result::Cancelled: return "Update stopped";
    case Result::Network: return "Release body truncated";
  }
  return "Could not install update";
}

}  // namespace

bool open() { return s_radio || s_state == State::Done; }

void check(uint32_t id, void (*publish)()) {
  if (!ticket.pending(id) || (s_id == id && s_state != State::Off)) return;
  releaseRadio();
  s_id = id;
  s_publish = publish;
  s_started = millis();
  s_manifest = {};
  s_pct = 0;
  s_unordered = false;
#if !defined(XB_BOARD_TRGB21) || defined(XB_TRGB_PANEL_REV2)
  fail("Update unavailable for this board");
  return;
#endif
  if (const auto why = eligibility(settings::haveWifi()); why != otagate::Refuse::None) {
    fail(otagate::text(why));
    return;
  }
  const auto* running = esp_ota_get_running_partition();
  s_slot = esp_ota_get_next_update_partition(nullptr);
  if (!running || !s_slot || running->address == s_slot->address) { fail("Could not install update"); return; }
  if (radio::owner() == radio::Owner::Net) { fail("Wi-Fi busy · try again"); return; }
  if (!radio::tryStartPortal()) { fail("Machine busy"); return; }
  s_radio = true;
  stage(State::Checking);
  if (!wifi::staUp()) {
    if (!wifi::phyReadyForUpdate()) { fail("Wi-Fi busy · try again"); return; }
    if (!wifi::staConnectForUpdate(kStepMs, stopped)) { fail("Wi-Fi connection failed"); return; }
  }
  if (!wifi::syncTime(kStepMs, stopped)) { fail("Secure connection failed"); return; }

  if (const char* error = get(kLatest, readManifest)) { fail(error); return; }
  if (stopped()) { fail("Update stopped"); return; }
  Version runningVersion, releaseVersion;
  semver(s_manifest.tag, releaseVersion);
  s_unordered = !orderedBuild(XB_FW_VERSION, runningVersion);
  const int order = s_unordered ? -1 : compare(runningVersion, releaseVersion);
  Serial.printf("[upd] release %s running=%s bytes=%lu slot=%lu%s\n", s_manifest.tag, XB_FW_VERSION,
                static_cast<unsigned long>(s_manifest.size), static_cast<unsigned long>(s_slot->size),
                s_unordered ? " unversioned build" : "");
  if (order >= 0) releaseRadio();
  stage(order < 0 ? State::Ready : order == 0 ? State::Current : State::Ahead);
}

void confirm(uint32_t id) {
  if (id != s_id || !ticket.pending(id) || s_state != State::Ready) return;
  if (const auto why = eligibility(true); why != otagate::Refuse::None) {
    fail(otagate::text(why));
    return;
  }
  if (stopped()) { fail("Update stopped"); return; }
  stage(State::Downloading);
  char firmware[128];
  if (!firmwareUrl(s_manifest.tag, firmware)) { fail("Invalid manifest version"); return; }
  if (const char* error = get(firmware, download)) { fail(error); return; }
  stage(State::Done);
  delay(1500);
  Serial.println("[upd] reboot");
  Serial.flush();
  ESP.restart();
}

void loop() {
  if (!s_id || s_state == State::Done) return;
  if (!ticket.pending(s_id)) close();
  else if (s_state == State::Ready && stopped()) fail("Update stopped");
}

void fill(NetSnapshot& snapshot) {
  snapshot.updateTicket = s_id;
  snapshot.updateState = uint8_t(s_state);
  snapshot.updateSize = s_manifest.size;
  snapshot.updatePct = s_pct;
  snapshot.updateUnordered = s_unordered;
  strlcpy(snapshot.updateTag, s_manifest.tag, sizeof snapshot.updateTag);
  strlcpy(snapshot.updateMsg, s_msg, sizeof snapshot.updateMsg);
}

}  // namespace upd
