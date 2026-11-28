#include "cloud_tls.h"

#include <Arduino.h>
#include <esp_heap_caps.h>
#include <mbedtls/error.h>

#define XB_TLS_LOG(...) Serial.printf(__VA_ARGS__)
#include "tls_anchor.h"
#include <esp_crt_bundle.h>
#include <lwip/dns.h>
#include <lwip/sockets.h>
#include <lwip/tcpip.h>
#include <time.h>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstring>

#include "app/radio_arbiter.h"
#include "cloud_client.h"

extern const uint8_t rootca_crt_bundle_start[] asm("_binary_data_x509_crt_bundle_bin_start");
extern const uint8_t rootca_crt_bundle_end[] asm("_binary_data_x509_crt_bundle_bin_end");

namespace cloud {
namespace {
constexpr uint32_t kPollMs = 10;
constexpr uint32_t kDnsMs = 5000;
constexpr uint32_t kConnectMs = 5000;
constexpr uint32_t kHandshakeMs = 15000;
constexpr uint32_t kUpdateIdleMs = 15000;
constexpr uint32_t kIoMs = 30000;  // whole HTTP exchange, even if a peer keeps trickling bytes

// lwIP runs DNS on its own task. Static storage lets the Net task return immediately from
// an aborted lookup. A late result cannot touch a closed connection or its stack.
enum class DnsState { Idle, Pending, Ready, Failed };
std::atomic<DnsState> s_dns{DnsState::Idle};
char s_dnsHost[64] = "";
uint32_t s_addr = 0;  // published by s_dns; only the Net task consumes it

void dnsDone(const char*, const ip_addr_t* ip, void*) {
  if (ip && IP_IS_V4(ip)) {
    s_addr = ip4_addr_get_u32(ip_2_ip4(ip));
    s_dns.store(DnsState::Ready);
  } else {
    s_dns.store(DnsState::Failed);
  }
}

void startDns(void*) {
  ip_addr_t ip;
  const err_t err = dns_gethostbyname_addrtype(s_dnsHost, &ip, dnsDone, nullptr, LWIP_DNS_ADDRTYPE_IPV4);
  if (err == ERR_OK) dnsDone(nullptr, &ip, nullptr);
  else if (err != ERR_INPROGRESS) dnsDone(nullptr, nullptr, nullptr);
}

template<class Stop>
bool resolve(const char* host, uint32_t& addr, Stop stop) {
  const uint32_t started = millis();
  while (!stop() && millis() - started < kDnsMs) {
    const auto state = s_dns.load();
    if (state == DnsState::Idle) {
      if (strlcpy(s_dnsHost, host, sizeof s_dnsHost) >= sizeof s_dnsHost) return false;
      s_dns.store(DnsState::Pending);
      if (tcpip_try_callback(startDns, nullptr) != ERR_OK) {
        s_dns.store(DnsState::Idle);
        return false;
      }
    } else if (state == DnsState::Ready || state == DnsState::Failed) {
      if (state == DnsState::Ready) addr = s_addr;
      s_dns.store(DnsState::Idle);
      if (strcmp(host, s_dnsHost) == 0) return state == DnsState::Ready;
    }
    delay(kPollMs);
  }
  return false;
}

template<class Stop>
bool connectSocket(mbedtls_net_context& net, const char* host, Stop stop) {
  sockaddr_in peer{};
  peer.sin_family = AF_INET;
  peer.sin_port = htons(443);
  if (!resolve(host, peer.sin_addr.s_addr, stop) || stop()) return false;
  net.fd = lwip_socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
  if (net.fd < 0 || mbedtls_net_set_nonblock(&net) != 0) return false;
  // lwIP also uses SO_SNDTIMEO for close retries if it cannot allocate a FIN.
  const timeval closeLimit{0, 50000};
  if (lwip_setsockopt(net.fd, SOL_SOCKET, SO_SNDTIMEO, &closeLimit, sizeof closeLimit) != 0) return false;
  if (lwip_connect(net.fd, reinterpret_cast<const sockaddr*>(&peer), sizeof peer) == 0) return !stop();
  if (errno != EINPROGRESS) return false;
  const uint32_t started = millis();
  while (!stop() && millis() - started < kConnectMs) {
    fd_set writes, errors;
    FD_ZERO(&writes);
    FD_ZERO(&errors);
    FD_SET(net.fd, &writes);
    FD_SET(net.fd, &errors);
    timeval wait{0, kPollMs * 1000};
    const int ready = lwip_select(net.fd + 1, nullptr, &writes, &errors, &wait);
    if (ready < 0) return false;
    if (ready > 0) {
      int error = 0;
      socklen_t size = sizeof error;
      return lwip_getsockopt(net.fd, SOL_SOCKET, SO_ERROR, &error, &size) == 0 && !error && !stop();
    }
  }
  return false;
}

bool wantsIo(int err) {
  return err == MBEDTLS_ERR_SSL_WANT_READ || err == MBEDTLS_ERR_SSL_WANT_WRITE;
}

const xc::CaBundle& caBundle() {
  static const xc::CaBundle bundle(rootca_crt_bundle_start,
      reinterpret_cast<uintptr_t>(rootca_crt_bundle_end) - reinterpret_cast<uintptr_t>(rootca_crt_bundle_start));
  return bundle;
}

xc::CertTime certTime(const mbedtls_x509_time& t) { return {t.year, t.mon, t.day, t.hour, t.min, t.sec}; }

// No secrets: return codes, verify flags and certificate names only.
void logTlsErr(const char* where, int ret) {
  char msg[96] = "";
#ifdef MBEDTLS_ERROR_C
  mbedtls_strerror(ret, msg, sizeof msg);
#endif
  Serial.printf("[tls] %s failed: -0x%04x %s\n", where, unsigned(-ret), msg);
}

void logVerifyResult(uint32_t flags) {
  char info[160] = "";
  mbedtls_x509_crt_verify_info(info, sizeof info, "  ", flags);
  Serial.printf("[tls] verify result %08x\n%s", unsigned(flags), info);
}
}  // namespace

CloudTls::CloudTls() {
  // HTTPClient reads header lines through Stream. read() below does the actual cancellable
  // waiting, so Stream itself only needs a single attempt at each byte.
  Stream::setTimeout(0);
  mbedtls_x509_crt_init(&pemRoots_);
  mbedtls_net_init(&net_);
  mbedtls_ssl_init(&ssl_);
  mbedtls_ssl_config_init(&config_);
  mbedtls_ctr_drbg_init(&drbg_);
  mbedtls_entropy_init(&entropy_);
}

CloudTls::~CloudTls() {
  stop();
  mbedtls_ssl_free(&ssl_);
  mbedtls_ssl_config_free(&config_);
  mbedtls_ctr_drbg_free(&drbg_);
  mbedtls_entropy_free(&entropy_);
  mbedtls_x509_crt_free(&pemRoots_);
}

bool CloudTls::prepareTrust() {
  if (roots_) {
    if (mbedtls_x509_crt_parse(&pemRoots_, reinterpret_cast<const uint8_t*>(roots_), strlen(roots_) + 1)) return false;
    mbedtls_ssl_conf_ca_chain(&config_, &pemRoots_, nullptr);
    mbedtls_ssl_conf_authmode(&config_, MBEDTLS_SSL_VERIFY_REQUIRED);
    mbedtls_ssl_conf_verify(&config_, verifyDates, this);
    return true;
  }
#ifdef XB_TLS_INSECURE
  Serial.println("!!! XB_TLS_INSECURE: certificate validation is OFF (bench build only) !!!");
  mbedtls_ssl_conf_authmode(&config_, MBEDTLS_SSL_VERIFY_NONE);
#else
  const auto& bundle = caBundle();
  if (!bundle.trustSize()) return false;
  arduino_esp_crt_bundle_set(rootca_crt_bundle_start);
  if (arduino_esp_crt_bundle_attach(&config_) != ESP_OK) return false;
  bundleVerify_ = config_.f_vrfy;
  bundleCtx_ = config_.p_vrfy;
  if (!bundleVerify_) return false;
  mbedtls_ssl_conf_authmode(&config_, MBEDTLS_SSL_VERIFY_REQUIRED);
  mbedtls_ssl_conf_verify(&config_, verify, this);
#endif
  return true;
}

int CloudTls::verify(void* ctx, mbedtls_x509_crt* crt, int depth, uint32_t* flags) {
  auto& self = *static_cast<CloudTls*>(ctx);
  if (aborted()) return MBEDTLS_ERR_X509_FATAL_ERROR;
  AnchorState st;
  st.seen = self.anchorSeen_;
  const int ret = anchorVerify(caBundle(), self.bundleVerify_, self.bundleCtx_, st, crt, depth, flags);
  if (st.seen && !self.anchorSeen_) {
    self.anchor_ = st.validity;
    self.anchorSeen_ = true;
  }
  return ret;
}

int CloudTls::verifyDates(void* ctx, mbedtls_x509_crt* crt, int, uint32_t* flags) {
  if (static_cast<CloudTls*>(ctx)->cancelled()) return MBEDTLS_ERR_X509_FATAL_ERROR;
  // The ESP32 SDK disables MBEDTLS_HAVE_TIME_DATE. Check every certificate in the
  // selected chain, including its trust anchor, while preserving all other verify flags.
  const time_t wall = time(nullptr);
  tm utc{};
  if (!gmtime_r(&wall, &utc)) return MBEDTLS_ERR_X509_FATAL_ERROR;
  const xc::CertTime now{utc.tm_year + 1900, utc.tm_mon + 1, utc.tm_mday, utc.tm_hour, utc.tm_min, utc.tm_sec};
  if (!xc::certTimeValid(certTime(crt->valid_from), certTime(crt->valid_to), now))
    *flags |= MBEDTLS_X509_BADCERT_EXPIRED;
  return 0;
}

bool CloudTls::datesValid() {
  const time_t wall = time(nullptr);
  tm utc{};
  if (!anchorSeen_ || !gmtime_r(&wall, &utc)) {
    Serial.printf("[tls] dates: anchor=%d clock=%ld -> reject\n", int(anchorSeen_), long(wall));
    return false;
  }
  const xc::CertTime now{utc.tm_year + 1900, utc.tm_mon + 1, utc.tm_mday, utc.tm_hour, utc.tm_min, utc.tm_sec};
  char nowTxt[24];
  snprintf(nowTxt, sizeof nowTxt, "%04d-%02d-%02dT%02d:%02d:%02dZ", now.year, now.mon, now.day, now.hour, now.min,
           now.sec);
  if (!xc::certTimeValid(anchor_.from, anchor_.to, now)) {
    Serial.printf("[tls] dates: anchor record %04d-%02d-%02d..%04d-%02d-%02d not valid at %s\n", anchor_.from.year,
                  anchor_.from.mon, anchor_.from.day, anchor_.to.year, anchor_.to.mon, anchor_.to.day, nowTxt);
    return false;
  }
  const mbedtls_x509_crt* crt = mbedtls_ssl_get_peer_cert(&ssl_);
  if (!crt) { Serial.println("[tls] dates: no peer certificate"); return false; }
  for (int i = 0; crt; crt = crt->next, ++i) {
    if (aborted()) return false;
    if (!xc::certTimeValid(certTime(crt->valid_from), certTime(crt->valid_to), now)) {
      Serial.printf("[tls] dates: cert #%d valid %04d-%02d-%02d..%04d-%02d-%02d, now %s -> reject\n", i,
                    crt->valid_from.year, crt->valid_from.mon, crt->valid_from.day, crt->valid_to.year,
                    crt->valid_to.mon, crt->valid_to.day, nowTxt);
      return false;
    }
  }
  return true;
}

int CloudTls::sendBio(void* ctx, const unsigned char* data, size_t size) {
  auto& self = *static_cast<CloudTls*>(ctx);
  return self.cancelled() ? MBEDTLS_ERR_NET_SEND_FAILED : mbedtls_net_send(&self.net_, data, size);
}

int CloudTls::recvBio(void* ctx, unsigned char* data, size_t size) {
  auto& self = *static_cast<CloudTls*>(ctx);
  return self.cancelled() ? MBEDTLS_ERR_NET_RECV_FAILED : mbedtls_net_recv(&self.net_, data, size);
}

bool CloudTls::cancelled() const { return stopRequested_ ? stopRequested_() : aborted(); }

xc::CloudErr CloudTls::open() {
  host_ = xc::kHost;
  return openConnection();
}

xc::CloudErr CloudTls::openVerified(const char* host, const char* roots, bool (*stop)()) {
  if (!host || !roots || !stop) return xc::CloudErr::Tls;
  host_ = host;
  roots_ = roots;
  stopRequested_ = stop;
  return openConnection();
}

xc::CloudErr CloudTls::openConnection() {
  using xc::CloudErr;
  active_ = true;
  radio::setTlsActive(true);
  Serial.printf("[tls] open %s heap=%u internal=%u largest=%u\n", host_, unsigned(ESP.getFreeHeap()),
                unsigned(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)),
                unsigned(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL)));
  if (!connectSocket(net_, host_, [this] { return cancelled(); })) {
    Serial.println("[tls] DNS/TCP connect failed");
    return CloudErr::Network;
  }
  int r = mbedtls_ctr_drbg_seed(&drbg_, mbedtls_entropy_func, &entropy_, nullptr, 0);
  if (r) { logTlsErr("drbg_seed", r); return CloudErr::Tls; }
  r = mbedtls_ssl_config_defaults(&config_, MBEDTLS_SSL_IS_CLIENT, MBEDTLS_SSL_TRANSPORT_STREAM,
                                  MBEDTLS_SSL_PRESET_DEFAULT);
  if (r) { logTlsErr("config_defaults", r); return CloudErr::Tls; }
  if (!prepareTrust()) { Serial.println("[tls] trust bundle unusable"); return CloudErr::Tls; }
  mbedtls_ssl_conf_rng(&config_, mbedtls_ctr_drbg_random, &drbg_);
#ifdef MBEDTLS_SSL_RENEGOTIATION
  mbedtls_ssl_conf_renegotiation(&config_, MBEDTLS_SSL_RENEGOTIATION_DISABLED);
#endif
  r = mbedtls_ssl_setup(&ssl_, &config_);
  if (r) { logTlsErr("ssl_setup", r); return CloudErr::Tls; }
  r = mbedtls_ssl_set_hostname(&ssl_, host_);
  if (r) { logTlsErr("set_hostname", r); return CloudErr::Tls; }
  mbedtls_ssl_set_bio(&ssl_, this, sendBio, recvBio, nullptr);

  const uint32_t started = millis();
  while (!cancelled() && millis() - started < kHandshakeMs) {
    const int ret = mbedtls_ssl_handshake(&ssl_);
    if (ret == 0) {
      if (roots_) {
        const uint32_t vr = mbedtls_ssl_get_verify_result(&ssl_);
        if (vr) { logVerifyResult(vr); return CloudErr::Tls; }
      }
#ifndef XB_TLS_INSECURE
      else {
        const uint32_t vr = mbedtls_ssl_get_verify_result(&ssl_);
        if (vr) { logVerifyResult(vr); return CloudErr::Tls; }
        if (!datesValid()) return CloudErr::Tls;
      }
#endif
      Serial.printf("[tls] handshake ok in %u ms (%s), heap=%u\n", unsigned(millis() - started),
                    mbedtls_ssl_get_ciphersuite(&ssl_), unsigned(ESP.getFreeHeap()));
      if (cancelled()) break;
      ioStarted_ = millis();
      handshakeDone_ = true;
      return CloudErr::None;
    }
    if (!wantsIo(ret)) {
      if (cancelled()) { Serial.println("[tls] handshake aborted"); return CloudErr::Network; }
      logTlsErr("handshake", ret);
      const uint32_t vr = mbedtls_ssl_get_verify_result(&ssl_);
      if (vr && vr != uint32_t(-1)) logVerifyResult(vr);
      return CloudErr::Tls;
    }
    delay(kPollMs);
  }
  Serial.printf("[tls] handshake %s after %u ms\n", cancelled() ? "aborted" : "timed out", unsigned(millis() - started));
  return CloudErr::Network;
}

int CloudTls::refuse() {
  Serial.printf("[tls] reconnect refused (handshake=%d ended=%d aborted=%d io=%u ms)\n", int(handshakeDone_),
                int(ended_), int(cancelled()), unsigned(handshakeDone_ ? millis() - ioStarted_ : 0));
  return 0;
}

void CloudTls::limitExchange(uint32_t ms) {
  exchangeStart_ = millis();
  exchangeLimit_ = ms;
}

bool CloudTls::withinIoDeadline() const {
  const auto now = millis();
  return handshakeDone_ && !cancelled() && now - ioStarted_ < (roots_ ? kUpdateIdleMs : kIoMs) &&
         (!exchangeLimit_ || now - exchangeStart_ < exchangeLimit_);
}

uint8_t CloudTls::connected() { return withinIoDeadline() && !ended_; }

size_t CloudTls::write(const uint8_t* data, size_t size) {
  size_t sent = 0;
  while (sent < size && connected()) {
    const int ret = mbedtls_ssl_write(&ssl_, data + sent, size - sent);
    if (ret > 0) sent += size_t(ret);
    else if (wantsIo(ret)) delay(kPollMs);
    else { logTlsErr("ssl_write", ret); ended_ = true; }
  }
  if (roots_ && sent) ioStarted_ = millis();
  bytesOut_ += sent;
  if (sent < size) {
    Serial.printf("[tls] write short %u/%u (deadline=%d ended=%d aborted=%d)\n", unsigned(sent), unsigned(size),
                  int(withinIoDeadline()), int(ended_), int(cancelled()));
  }
  if (cancelled()) stop();  // HTTPClient can retry a zero-length write after a short delay
  return sent;
}

int CloudTls::available() {
  if (!withinIoDeadline()) return 0;
  if (pos_ < size_) return size_ - pos_;
  if (ended_) return 0;
  const int ret = mbedtls_ssl_read(&ssl_, buffer_, sizeof buffer_);
  if (ret > 0) {
    pos_ = 0;
    size_ = ret;
    if (roots_) ioStarted_ = millis();
    bytesIn_ += size_t(ret);
    return ret;
  }
  if (!wantsIo(ret)) {
    ended_ = true;
    cleanEof_ = ret == 0 || ret == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY;
    if (cleanEof_) Serial.printf("[tls] peer closed after %u B\n", unsigned(bytesIn_));
    else logTlsErr("ssl_read", ret);
  }
  return 0;
}

bool CloudTls::waitForInput() {
  while (!available()) {
    if (!connected()) return false;
    delay(kPollMs);
  }
  return true;
}

int CloudTls::peek() { return waitForInput() ? buffer_[pos_] : -1; }

int CloudTls::read() { return waitForInput() ? buffer_[pos_++] : -1; }

int CloudTls::read(uint8_t* data, size_t size) {
  if (!size || !waitForInput()) return 0;
  size = std::min(size, size_ - pos_);
  std::memcpy(data, buffer_ + pos_, size);
  pos_ += size;
  return size;
}

size_t CloudTls::readBody(char* data, size_t size) {
  size_t got = 0;
  while (got < size) {
    const int n = read(reinterpret_cast<uint8_t*>(data) + got, size - got);
    if (n <= 0) break;
    got += size_t(n);
  }
  return got;
}

void CloudTls::stop() {
  handshakeDone_ = false;
  if (net_.fd >= 0) {
    lwip_close(net_.fd);
    net_.fd = -1;
  }
  if (active_) {
    radio::setTlsActive(false);
    active_ = false;
  }
}
}  // namespace cloud
