// Host probe: the device's TLS setup (mbedTLS 2.28.4, nonblocking socket, bundle anchor logic) then
// the HTTPClient call sequence: connected() -> available() -> ssl_read right after the handshake.
// Sends the login request with DUMMY credentials only.
#include <mbedtls/ctr_drbg.h>
#include <mbedtls/entropy.h>
#include <mbedtls/error.h>
#include <mbedtls/net_sockets.h>
#include <mbedtls/ssl.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

int main() {
  const char* host = "client-api.xbloom.com";
  mbedtls_net_context net; mbedtls_ssl_context ssl; mbedtls_ssl_config cfg;
  mbedtls_ctr_drbg_context drbg; mbedtls_entropy_context ent;
  mbedtls_net_init(&net); mbedtls_ssl_init(&ssl); mbedtls_ssl_config_init(&cfg);
  mbedtls_ctr_drbg_init(&drbg); mbedtls_entropy_init(&ent);
  mbedtls_ctr_drbg_seed(&drbg, mbedtls_entropy_func, &ent, nullptr, 0);
  if (mbedtls_net_connect(&net, host, "443", MBEDTLS_NET_PROTO_TCP)) { puts("connect failed"); return 1; }
  mbedtls_net_set_nonblock(&net);
  mbedtls_ssl_config_defaults(&cfg, MBEDTLS_SSL_IS_CLIENT, MBEDTLS_SSL_TRANSPORT_STREAM, MBEDTLS_SSL_PRESET_DEFAULT);
  mbedtls_ssl_conf_authmode(&cfg, MBEDTLS_SSL_VERIFY_NONE);  // trust is covered by repro.cpp
  mbedtls_ssl_conf_rng(&cfg, mbedtls_ctr_drbg_random, &drbg);
  mbedtls_ssl_setup(&ssl, &cfg); mbedtls_ssl_set_hostname(&ssl, host);
  mbedtls_ssl_set_bio(&ssl, &net, mbedtls_net_send, mbedtls_net_recv, nullptr);
  int r;
  while ((r = mbedtls_ssl_handshake(&ssl)) == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE) usleep(10000);
  printf("handshake %d %s\n", r, mbedtls_ssl_get_ciphersuite(&ssl));
  unsigned char buf[1024];
  for (int i = 0; i < 3; ++i) {
    r = mbedtls_ssl_read(&ssl, buf, sizeof buf);
    char e[100] = ""; mbedtls_strerror(r, e, sizeof e);
    printf("post-handshake ssl_read #%d -> %d (-0x%04x %s)\n", i, r, unsigned(r < 0 ? -r : 0), e);
    usleep(200000);
  }
  const char* body = "{\"email\":\"nobody@example.invalid\",\"password\":\"x\",\"jpushId\":\"\",\"interfaceVersion\":20240918,"
                     "\"skey\":\"testskey\",\"phoneType\":\"Android\",\"clientType\":2,\"languageType\":1}";
  char req[1024];
  snprintf(req, sizeof req, "POST /tMemberLogin.thtml HTTP/1.0\r\nHost: %s\r\nUser-Agent: probe\r\nConnection: close\r\n"
           "Content-Type: application/json\r\nReferer: https://share-h5.xbloom.com/\r\nContent-Length: %zu\r\n\r\n%s",
           host, strlen(body), body);
  size_t off = 0, n = strlen(req);
  while (off < n) { r = mbedtls_ssl_write(&ssl, (const unsigned char*)req + off, n - off); if (r > 0) off += r; else if (r != MBEDTLS_ERR_SSL_WANT_WRITE && r != MBEDTLS_ERR_SSL_WANT_READ) { printf("write %d\n", r); return 1; } }
  for (int t = 0; t < 1000; ++t) {
    r = mbedtls_ssl_read(&ssl, buf, sizeof buf - 1);
    if (r > 0) { buf[r] = 0; printf("--- %d bytes\n%.*s\n", r, 60, buf); continue; }
    if (r == MBEDTLS_ERR_SSL_WANT_READ) { usleep(10000); continue; }
    printf("read end %d\n", r); break;
  }
}
