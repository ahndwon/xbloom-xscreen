#include "cloud_client.h"

#include <Arduino.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#include <time.h>

#include <atomic>
#include <memory>

#include "app/credential_slot.h"
#include "app/radio_arbiter.h"
#include "psram_alloc.h"
#include "rsa.h"
#include "xc_crypto.h"

extern const uint8_t rootca_crt_bundle_start[] asm("_binary_data_x509_crt_bundle_bin_start");

namespace cloud {

namespace {
std::atomic<bool> s_abort{false};

// Reader that ends the stream as soon as an abort is requested, so a dial start during a
// response read/parse stops the parse (ArduinoJson custom reader: read() + readBytes()).
struct AbortableReader {
  Stream& s;
  int read() { return s_abort.load() ? -1 : s.read(); }
  size_t readBytes(char* b, size_t n) {
    if (s_abort.load()) return 0;
    return s.readBytes(b, n);
  }
};
char s_body[640];  // the one fixed buffer for the login body; wiped after use

struct Conn {
  std::unique_ptr<WiFiClientSecure> tls;
  HTTPClient http;
};

bool open(Conn& c, const char* endpoint) {
  c.tls.reset(new WiFiClientSecure());
#ifdef XB_TLS_INSECURE
  Serial.println("!!! XB_TLS_INSECURE: certificate validation is OFF (bench build only) !!!");
  c.tls->setInsecure();
#else
  c.tls->setCACertBundle(rootca_crt_bundle_start);
#endif
  c.tls->setHandshakeTimeout(20);
  c.http.useHTTP10(true);  // no chunked encoding: the body can be stream-parsed
  c.http.setTimeout(15000);
  c.http.setReuse(false);
  String url = String(xc::kBaseUrl) + endpoint;
  if (!c.http.begin(*c.tls, url)) return false;
  c.http.addHeader("Content-Type", "application/json");
  c.http.addHeader("Referer", xc::kReferer);
  c.http.setUserAgent(xc::kUserAgent);
  return true;
}

// POST + classify transport errors. Never logs bodies.
int post(Conn& c, const uint8_t* body, size_t n, Result& r) {
  radio::setTlsActive(true);
  const int code = c.http.POST(const_cast<uint8_t*>(body), n);
  radio::setTlsActive(false);
  if (code <= 0) {
    char tmp[8];
    const int tlsErr = c.tls->lastError(tmp, sizeof tmp);
    r.err = tlsErr != 0 ? xc::CloudErr::Tls : xc::CloudErr::Network;
    r.http = code;
  }
  return code;
}

void fill(Result& r, const xc::Envelope& e) {
  r.err = e.err;
  r.http = e.http;
  strlcpy(r.info, e.info, sizeof r.info);
}
}  // namespace

void abort() { s_abort.store(true); }
void clearAbort() { s_abort.store(false); }
bool aborted() { return s_abort.load(); }

bool clockValid() { return time(nullptr) > 1700000000; }  // after 2023-11: SNTP or RTC set

Result login(char* email, char* password, xc::Session& out) {
  Result r;
  out = xc::Session();
  auto wipeAll = [&]() {
    creds::zero(s_body, sizeof s_body);
    creds::zero(password, strlen(password));
  };
  if (!clockValid()) { r.err = xc::CloudErr::Time; wipeAll(); return r; }
  const size_t n = xc::buildLoginJson(s_body, sizeof s_body, email, password);
  creds::zero(password, strlen(password));
  if (!n) { r.err = xc::CloudErr::Format; wipeAll(); return r; }
  Conn c;
  if (!open(c, xc::kEpLogin)) { r.err = xc::CloudErr::Network; wipeAll(); return r; }
  const int code = post(c, reinterpret_cast<const uint8_t*>(s_body), n, r);
  creds::zero(s_body, sizeof s_body);  // success, failure and every early return
  if (code <= 0) { c.http.end(); return r; }
  JsonDocument filter;
  filter["result"] = true;
  filter["info"] = true;
  filter["token"] = true;
  filter["member"]["tableId"] = true;
  JsonDocument doc(SpiRamJsonAllocator::instance());
  const bool ok = deserializeJson(doc, c.http.getStream(), DeserializationOption::Filter(filter)) ==
                  DeserializationError::Ok;
  c.http.end();
  const xc::Envelope e = xc::classify(code, ok, doc.as<JsonVariantConst>());
  fill(r, e);
  if (e.err == xc::CloudErr::None) r.err = xc::parseLogin(doc.as<JsonVariantConst>(), out);
  doc.clear();
  return r;
}

Result listPage(const xc::Session& s, int adaptedModel, int page, xc::RecipeSink sink, void* ctx, xc::PageResult& pr) {
  Result r;
  pr = xc::PageResult();
  auto abortedResult = [&]() {
    r.err = xc::CloudErr::Network;
    strlcpy(r.info, "aborted", sizeof r.info);
    return r;
  };
  if (s_abort.load()) return abortedResult();
  if (!clockValid()) { r.err = xc::CloudErr::Time; return r; }
  static RsaEncryptor* rsa = nullptr;
  if (!rsa) {
    rsa = new RsaEncryptor();
    if (!rsa->loadPublicKeyB64(xc::kRsaPublicKeyB64)) { delete rsa; rsa = nullptr; r.err = xc::CloudErr::Format; return r; }
  }
  std::string form = xc::buildListForm(s, page, xc::kPageSize, adaptedModel);
  std::string b64;
  const bool enc = rsa->encrypt(form, b64);
  xc::secureZero(form);  // contains the token
  if (!enc) { r.err = xc::CloudErr::NoMemory; return r; }
  const std::string body = xc::encryptedBodyForWire(b64);
  Conn c;
  if (!open(c, xc::kEpList)) { r.err = xc::CloudErr::Network; return r; }
  if (s_abort.load()) { c.http.end(); return abortedResult(); }
  const int code = post(c, reinterpret_cast<const uint8_t*>(body.data()), body.size(), r);
  if (s_abort.load()) { c.http.end(); return abortedResult(); }  // aborted during connect/POST
  if (code <= 0) { c.http.end(); return r; }
  JsonDocument filter;
  xc::makeListFilter(filter);
  JsonDocument doc(SpiRamJsonAllocator::instance());
  AbortableReader rd{c.http.getStream()};
  const DeserializationError de = deserializeJson(doc, rd, DeserializationOption::Filter(filter));
  c.http.end();  // closes the TLS connection at once, also on abort
  if (s_abort.load()) return abortedResult();
  if (de == DeserializationError::NoMemory) { r.err = xc::CloudErr::NoMemory; return r; }
  pr = xc::parseListPage(code, de == DeserializationError::Ok, doc.as<JsonVariantConst>(), adaptedModel, sink, ctx);
  fill(r, pr.env);
  return r;
}

Result detail(const char* shareId, xb::Recipe& out) {
  Result r;
  if (!clockValid()) { r.err = xc::CloudErr::Time; return r; }
  const std::string body = xc::buildDetailBody(shareId);
  Conn c;
  if (!open(c, xc::kEpDetail)) { r.err = xc::CloudErr::Network; return r; }
  const int code = post(c, reinterpret_cast<const uint8_t*>(body.data()), body.size(), r);
  if (code <= 0) { c.http.end(); return r; }
  JsonDocument filter;
  xc::makeDetailFilter(filter);
  JsonDocument doc(SpiRamJsonAllocator::instance());
  const bool ok = deserializeJson(doc, c.http.getStream(), DeserializationOption::Filter(filter)) ==
                  DeserializationError::Ok;
  c.http.end();
  fill(r, xc::parseDetail(code, ok, doc.as<JsonVariantConst>(), out));
  return r;
}

}  // namespace cloud
