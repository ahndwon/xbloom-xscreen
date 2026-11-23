#include "cloud_client.h"

#include "app/settings.h"

#include <Arduino.h>
#include <HTTPClient.h>
#include <time.h>

#include "app/credential_slot.h"
#include "cloud_tls.h"
#include "psram_alloc.h"
#include "rsa.h"
#include "xc_cancel.h"
#include "xc_crypto.h"

namespace cloud {

namespace {
xc::Cancellation s_cancel;
char s_body[640];  // the one fixed buffer for the login body; wiped after use

struct BodyReader {
  CloudTls& tls;
  int read() { return tls.read(); }
  size_t readBytes(char* data, size_t size) { return tls.readBody(data, size); }
};

struct Conn {
  CloudTls tls;
  HTTPClient http;
  const char* ep = "";
  uint32_t t0 = 0;

  xc::CloudErr open(const char* endpoint) {
    ep = endpoint;
    t0 = millis();
    // HTTPClient::begin() must run BEFORE the handshake: on the first begin() its host is still
    // empty, so beginInternal() sees "switching host" and, if the client is already connected,
    // calls disconnect() -> tls.stop(). That closed every freshly verified connection, and POST
    // then failed in connect() with HTTPC_ERROR_CONNECTION_REFUSED (-1) ("Login: Offline").
    http.useHTTP10(true);  // no chunked encoding: the body can be stream-parsed
    http.setTimeout(15000);
    http.setReuse(false);
    if (!http.begin(tls, String(xc::kBaseUrl) + endpoint)) {
      Serial.printf("[http] begin(%s) failed\n", endpoint);
      return xc::CloudErr::Network;
    }
    http.addHeader("Content-Type", "application/json");
    http.addHeader("Referer", xc::kReferer);
    http.setUserAgent(xc::kUserAgent);
    return tls.open();
  }

  // Never logs the body: only its size, the request line and the outcome.
  int post(const uint8_t* body, size_t n, Result& r) {
    const uint32_t t1 = millis();
    Serial.printf("[http] POST /%s HTTP/1.0 body=%u B (tls %u ms)\n", ep, unsigned(n), unsigned(t1 - t0));
    const int code = http.POST(const_cast<uint8_t*>(body), n);
    Serial.printf("[http] status %d (%s) content-length=%d in %u ms, out=%u B in=%u B aborted=%d\n", code,
                  code > 0 ? "HTTP" : HTTPClient::errorToString(code).c_str(), http.getSize(),
                  unsigned(millis() - t1), unsigned(tls.bytesOut()), unsigned(tls.bytesIn()), int(aborted()));
    if (code <= 0) {
      r.err = xc::CloudErr::Network;
      r.http = code;
    }
    return code;
  }
};

Result cancelled() {
  Result r;
  r.err = xc::CloudErr::Network;
  strlcpy(r.info, "aborted", sizeof r.info);
  return r;
}

void fill(Result& r, const xc::Envelope& e) {
  r.err = e.err;
  r.http = e.http;
  strlcpy(r.info, e.info, sizeof r.info);
}
}  // namespace

Operation::Operation() { s_cancel.begin(); }
Operation::~Operation() { s_cancel.end(); }
void abort() { s_cancel.request(); }
bool aborted() { return s_cancel.requested(); }
bool claimCommit() { return s_cancel.claimCommit(); }

bool loginBufferIsZero() {
  for (char c : s_body)
    if (c) return false;
  return true;
}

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
  r.err = c.open(xc::kEpLogin);
  if (r.err != xc::CloudErr::None) { wipeAll(); return r; }
  const int code = c.post(reinterpret_cast<const uint8_t*>(s_body), n, r);
  creds::zero(s_body, sizeof s_body);  // success, failure and every early return
  if (code <= 0) return r;
  JsonDocument filter;
  filter["result"] = true;
  filter["info"] = true;
  filter["token"] = true;
  filter["member"]["tableId"] = true;
  // Region hints for the UI's Auto language (undocumented: tried, never required).
  for (const char* k : {"countryCode", "country", "countryName", "areaCode", "phoneAreaCode", "region",
                        "regionCode", "nation", "nationality", "area", "timeZone", "timezone", "locale"}) {
    filter["member"][k] = true;
    filter[k] = true;
  }
  JsonDocument doc(SpiRamJsonAllocator::instance());
  BodyReader reader{c.tls};
  const DeserializationError de = deserializeJson(doc, reader, DeserializationOption::Filter(filter));
  const bool ok = de == DeserializationError::Ok;
  Serial.printf("[http] body %u B, json %s, %u ms total\n", unsigned(c.tls.bytesIn()), de.c_str(),
                unsigned(millis() - c.t0));
  c.tls.stop();
  if (aborted()) return cancelled();
  const xc::Envelope e = xc::classify(code, ok, doc.as<JsonVariantConst>());
  fill(r, e);
  if (e.err == xc::CloudErr::None) r.err = xc::parseLogin(doc.as<JsonVariantConst>(), out);
  if (r.err == xc::CloudErr::None) {
    char cc[24];
    if (xc::regionFromLogin(doc.as<JsonVariantConst>(), cc, sizeof cc)) {
      Serial.printf("[i18n] login response region hint: %s\n", cc);
      settings::setRegion(cc);
    } else {
      Serial.println("[i18n] login response has no region field");
      settings::setRegion("");
    }
  }
  doc.clear();
  return r;
}

Result listPage(const xc::Session& s, int adaptedModel, int page, xc::RecipeSink sink, void* ctx, xc::PageResult& pr) {
  Result r;
  pr = xc::PageResult();
  if (aborted()) return cancelled();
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
  r.err = c.open(xc::kEpList);
  if (aborted()) return cancelled();
  if (r.err != xc::CloudErr::None) return r;
  const int code = c.post(reinterpret_cast<const uint8_t*>(body.data()), body.size(), r);
  if (aborted()) return cancelled();
  if (code <= 0) return r;
  JsonDocument filter;
  xc::makeListFilter(filter);
  JsonDocument doc(SpiRamJsonAllocator::instance());
  BodyReader rd{c.tls};
  const DeserializationError de = deserializeJson(doc, rd, DeserializationOption::Filter(filter));
  c.tls.stop();
  if (aborted()) return cancelled();
  if (de == DeserializationError::NoMemory) { r.err = xc::CloudErr::NoMemory; return r; }
  pr = xc::parseListPage(code, de == DeserializationError::Ok, doc.as<JsonVariantConst>(),
                          adaptedModel, sink, ctx, {}, aborted);
  if (aborted()) return cancelled();
  fill(r, pr.env);
  return r;
}

Result detail(const char* shareId, xb::Recipe& out) {
  Result r;
  if (!clockValid()) { r.err = xc::CloudErr::Time; return r; }
  const std::string body = xc::buildDetailBody(shareId);
  Conn c;
  r.err = c.open(xc::kEpDetail);
  if (r.err != xc::CloudErr::None) return r;
  const int code = c.post(reinterpret_cast<const uint8_t*>(body.data()), body.size(), r);
  if (code <= 0) return r;
  JsonDocument filter;
  xc::makeDetailFilter(filter);
  JsonDocument doc(SpiRamJsonAllocator::instance());
  BodyReader reader{c.tls};
  const bool ok = deserializeJson(doc, reader, DeserializationOption::Filter(filter)) ==
                  DeserializationError::Ok;
  c.tls.stop();
  if (aborted()) return cancelled();
  fill(r, xc::parseDetail(code, ok, doc.as<JsonVariantConst>(), out));
  return r;
}

}  // namespace cloud
