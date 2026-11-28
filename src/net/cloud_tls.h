#pragma once

#include <WiFiClient.h>
#include <mbedtls/ctr_drbg.h>
#include <mbedtls/entropy.h>
#include <mbedtls/net_sockets.h>
#include <mbedtls/ssl.h>

#include "xc_ca_bundle.h"
#include "xc_forms.h"

namespace cloud {

// A single verified connection. HTTPClient gets a WiFiClient facade with reconnect disabled.
class CloudTls : public WiFiClient {
 public:
  CloudTls();
  ~CloudTls() override;
  xc::CloudErr open();
  // The release updater supplies its own PEM roots and cancellation/deadline predicate.
  xc::CloudErr openVerified(const char* host, const char* roots, bool (*stop)());
  void limitExchange(uint32_t ms);
  bool cleanEof() const { return cleanEof_; }

  // HTTPClient only calls these if the verified connection is gone: never reconnect unverified.
  int connect(IPAddress, uint16_t) override { return refuse(); }
  int connect(IPAddress, uint16_t, int32_t) override { return refuse(); }
  int connect(const char*, uint16_t) override { return refuse(); }
  int connect(const char*, uint16_t, int32_t) override { return refuse(); }
  int setTimeout(uint32_t) override { return 0; }
  size_t write(uint8_t byte) override { return write(&byte, 1); }
  size_t write(const uint8_t* data, size_t size) override;
  int available() override;
  int read() override;
  int read(uint8_t* data, size_t size) override;
  size_t readBody(char* data, size_t size);
  int peek() override;
  void flush() override { pos_ = size_ = 0; }
  void stop() override;
  uint8_t connected() override;
  size_t bytesIn() const { return bytesIn_; }   // TLS application bytes (headers + body)
  size_t bytesOut() const { return bytesOut_; }

 private:
  xc::CloudErr openConnection();
  bool cancelled() const;
  static int verifyDates(void*, mbedtls_x509_crt*, int, uint32_t*);
  int refuse();
  bool prepareTrust();
  bool datesValid();
  static int verify(void* ctx, mbedtls_x509_crt* crt, int depth, uint32_t* flags);
  static int sendBio(void* ctx, const unsigned char* data, size_t size);
  static int recvBio(void* ctx, unsigned char* data, size_t size);
  bool waitForInput();
  bool withinIoDeadline() const;

  const char* host_ = nullptr;
  const char* roots_ = nullptr;
  bool (*stopRequested_)() = nullptr;
  mbedtls_x509_crt pemRoots_{};
  mbedtls_net_context net_{};
  mbedtls_ssl_context ssl_{};
  mbedtls_ssl_config config_{};
  mbedtls_ctr_drbg_context drbg_{};
  mbedtls_entropy_context entropy_{};
  xc::CertValidity anchor_{};
  bool anchorSeen_ = false;
  bool handshakeDone_ = false;
  bool active_ = false;
  bool ended_ = false;
  bool cleanEof_ = false;
  uint32_t ioStarted_ = 0, exchangeStart_ = 0, exchangeLimit_ = 0;
  uint8_t buffer_[1024];
  size_t pos_ = 0;
  size_t size_ = 0;
  size_t bytesIn_ = 0;
  size_t bytesOut_ = 0;
  int (*bundleVerify_)(void*, mbedtls_x509_crt*, int, uint32_t*) = nullptr;
  void* bundleCtx_ = nullptr;
};

}  // namespace cloud
