// Host replay of the device's certificate verification (tools/tls_repro/README.md).
// Same mbedTLS version as the firmware (2.28.4), the same embedded bundle, a port of the Arduino-ESP32
// bundle callback, and the firmware's anchor logic (src/net/tls_anchor.h) or the previous logic.
#include <mbedtls/pk.h>
#include <mbedtls/md.h>
#include <mbedtls/x509_crt.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vector>

#define XB_TLS_LOG(...) printf(__VA_ARGS__)
#include "../../src/net/tls_anchor.h"

static std::vector<uint8_t> g_bundle;
static std::vector<const uint8_t*> g_crts;

// --- port of esp_crt_bundle.c (Arduino-ESP32 2.0.14), logging removed
static int esp_check_sig(mbedtls_x509_crt* child, const uint8_t* key, size_t keyLen) {
  mbedtls_x509_crt parent;
  mbedtls_x509_crt_init(&parent);
  unsigned char hash[MBEDTLS_MD_MAX_SIZE];
  int ret = mbedtls_pk_parse_public_key(&parent.pk, key, keyLen);
  if (!ret && !mbedtls_pk_can_do(&parent.pk, child->sig_pk)) ret = -1;
  const mbedtls_md_info_t* md = mbedtls_md_info_from_type(child->sig_md);
  if (!ret) ret = mbedtls_md(md, child->tbs.p, child->tbs.len, hash);
  if (!ret) ret = mbedtls_pk_verify_ext(child->sig_pk, child->sig_opts, &parent.pk, child->sig_md, hash,
                                        mbedtls_md_get_size(md), child->sig.p, child->sig.len);
  mbedtls_x509_crt_free(&parent);
  return ret;
}
static int esp_cb(void*, mbedtls_x509_crt* child, int, uint32_t* flags) {
  if ((*flags & ~uint32_t(MBEDTLS_X509_BADCERT_BAD_MD)) != MBEDTLS_X509_BADCERT_NOT_TRUSTED) return 0;
  int start = 0, end = int(g_crts.size()) - 1, middle = (end - start) / 2;
  bool found = false;
  size_t nameLen = 0;
  while (start <= end) {
    nameLen = g_crts[middle][0] << 8 | g_crts[middle][1];
    const int c = memcmp(child->issuer_raw.p, g_crts[middle] + 4, nameLen);
    if (c == 0) { found = true; break; }
    if (c < 0) end = middle - 1; else start = middle + 1;
    middle = (start + end) / 2;
  }
  int ret = MBEDTLS_ERR_X509_FATAL_ERROR;
  if (found) {
    const size_t keyLen = g_crts[middle][2] << 8 | g_crts[middle][3];
    ret = esp_check_sig(child, g_crts[middle] + 4 + nameLen, keyLen);
  }
  if (ret == 0) { *flags = 0; return 0; }
  return MBEDTLS_ERR_X509_FATAL_ERROR;
}

struct Ctx {
  const xc::CaBundle* bundle;
  bool legacy;
  cloud::AnchorState st;
};

// The firmware's verify() before this fix, verbatim apart from the member names.
static int legacyVerify(Ctx& c, mbedtls_x509_crt* crt, int depth, uint32_t* flags) {
  const bool untrusted = *flags & MBEDTLS_X509_BADCERT_NOT_TRUSTED;
  xc::CertValidity validity;
  if (untrusted && !c.bundle->validityForIssuer(crt->issuer_raw.p, crt->issuer_raw.len, validity)) {
    printf("[legacy] d%d issuer not in bundle -> MBEDTLS_ERR_X509_CERT_VERIFY_FAILED\n", depth);
    return MBEDTLS_ERR_X509_CERT_VERIFY_FAILED;
  }
  const int ret = esp_cb(nullptr, crt, depth, flags);
  if (!ret && untrusted && !(*flags & MBEDTLS_X509_BADCERT_NOT_TRUSTED)) {
    if (c.st.seen) return MBEDTLS_ERR_X509_CERT_VERIFY_FAILED;
    c.st.validity = validity;
    c.st.seen = true;
  }
  return ret;
}

static int cb(void* p, mbedtls_x509_crt* crt, int depth, uint32_t* flags) {
  Ctx& c = *static_cast<Ctx*>(p);
  if (c.legacy) return legacyVerify(c, crt, depth, flags);
  return cloud::anchorVerify(*c.bundle, esp_cb, nullptr, c.st, crt, depth, flags);
}

int main(int argc, char** argv) {
  if (argc < 4) { fprintf(stderr, "usage: repro bundle.bin chain.pem host [legacy]\n"); return 2; }
  FILE* f = fopen(argv[1], "rb");
  if (!f) return 2;
  uint8_t buf[4096];
  size_t n;
  while ((n = fread(buf, 1, sizeof buf, f)) > 0) g_bundle.insert(g_bundle.end(), buf, buf + n);
  fclose(f);
  const xc::CaBundle bundle(g_bundle.data(), g_bundle.size());
  if (!bundle.trustSize()) { printf("bundle malformed\n"); return 2; }
  const uint8_t* p = g_bundle.data() + 2;
  for (int i = 0; i < (g_bundle[0] << 8 | g_bundle[1]); ++i) {
    g_crts.push_back(p);
    p += 4 + (p[0] << 8 | p[1]) + (p[2] << 8 | p[3]);
  }
  mbedtls_x509_crt chain, dummy;
  mbedtls_x509_crt_init(&chain);
  mbedtls_x509_crt_init(&dummy);  // as arduino_esp_crt_bundle_attach: empty CA list
  if (mbedtls_x509_crt_parse_file(&chain, argv[2]) != 0) { printf("chain parse failed\n"); return 2; }
  Ctx c{&bundle, argc > 4 && !strcmp(argv[4], "legacy"), {}};
  uint32_t flags = 0;
  const int ret = mbedtls_x509_crt_verify_with_profile(&chain, &dummy, nullptr, &mbedtls_x509_crt_profile_default,
                                                       argv[3], &flags, cb, &c);
  char info[256] = "";
  if (flags) mbedtls_x509_crt_verify_info(info, sizeof info, "  ", flags);
  printf("%s: ret=-0x%04x flags=%08x anchor=%d depth=%d\n%s", c.legacy ? "LEGACY" : "FIXED", unsigned(-ret),
         unsigned(flags), int(c.st.seen), c.st.depth, info);
  const bool ok = ret == 0 && flags == 0 && c.st.seen;
  if (ok) printf("anchor record valid %04d-%02d-%02d .. %04d-%02d-%02d\n", c.st.validity.from.year,
                 c.st.validity.from.mon, c.st.validity.from.day, c.st.validity.to.year, c.st.validity.to.mon,
                 c.st.validity.to.day);
  printf("RESULT %s\n", ok ? "TRUSTED" : "REJECTED");
  return ok ? 0 : 1;
}
