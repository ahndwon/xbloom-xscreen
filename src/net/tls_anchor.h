// tls_anchor.h — trust-anchor decision for the pinned bundle, used from the mbedTLS verify callback
// (header-only so tools/tls_repro can run exactly this code on a host against a captured chain).
//
// The ESP-IDF bundle verifier only handles the top certificate of the chain the server sent (the one
// mbedTLS marks NOT_TRUSTED): its ISSUER must be a bundle entry. That fails when the server appends a
// cross-signed copy of a current root whose old issuer has been removed from the bundle — e.g.
// client-api.xbloom.com sends "DigiCert Global Root G2" cross-signed by "DigiCert Global Root CA",
// which Mozilla (and so our bundle) no longer trusts. Trust anchors are a name + key (RFC 5280
// §6.1.1): a top certificate whose subject AND public key equal a bundle entry IS that anchor, and
// every certificate below it is already signature-checked by mbedTLS while building the chain.
#pragma once
#include <mbedtls/x509_crt.h>
#include <stdint.h>
#include <stdio.h>

#include "xc_ca_bundle.h"

#ifndef XB_TLS_LOG
#define XB_TLS_LOG(...) ((void)0)
#endif

namespace cloud {

struct AnchorState {
  xc::CertValidity validity{};
  bool seen = false;
  int depth = -1;
};

using BundleVerifyFn = int (*)(void*, mbedtls_x509_crt*, int, uint32_t*);

inline int anchorVerify(const xc::CaBundle& bundle, BundleVerifyFn bundleVerify, void* bundleCtx, AnchorState& st,
                        mbedtls_x509_crt* crt, int depth, uint32_t* flags) {
  char dn[96] = "?";
  mbedtls_x509_dn_gets(dn, sizeof dn, &crt->subject);
  const uint32_t in = *flags;
  const bool untrusted = in & MBEDTLS_X509_BADCERT_NOT_TRUSTED;
  int ret = 0;
  const char* how = "chain";
  xc::CertValidity validity{};
  if (untrusted && bundle.anchorForSubjectKey(crt->subject_raw.p, crt->subject_raw.len, crt->pk_raw.p,
                                              crt->pk_raw.len, validity)) {
    // Pinned root re-issued under another issuer: same name + key as the bundle entry.
    *flags &= ~uint32_t(MBEDTLS_X509_BADCERT_NOT_TRUSTED);
    how = "anchor=subject+key";
  } else if (untrusted && !bundle.validityForIssuer(crt->issuer_raw.p, crt->issuer_raw.len, validity)) {
    XB_TLS_LOG("[tls] d%d %s flags=%08x: issuer not in bundle -> reject\n", depth, dn, unsigned(in));
    return MBEDTLS_ERR_X509_CERT_VERIFY_FAILED;
  } else {
    // ESP-IDF callback: looks up the unique DER issuer and checks this child's signature with the
    // pinned key. Clearing NOT_TRUSTED proves the matching bundle entry was used.
    ret = bundleVerify(bundleCtx, crt, depth, flags);
    if (untrusted) how = (!ret && !(*flags & MBEDTLS_X509_BADCERT_NOT_TRUSTED)) ? "anchor=issuer" : "issuer sig FAILED";
  }
  const bool anchored = untrusted && !ret && !(*flags & MBEDTLS_X509_BADCERT_NOT_TRUSTED);
  if (anchored) {
    if (st.seen) {  // mbedTLS marks only the top of the chain NOT_TRUSTED; two anchors = malformed
      XB_TLS_LOG("[tls] d%d %s: second anchor -> reject\n", depth, dn);
      return MBEDTLS_ERR_X509_CERT_VERIFY_FAILED;
    }
    st.validity = validity;
    st.seen = true;
    st.depth = depth;
  }
  XB_TLS_LOG("[tls] d%d %s flags %08x->%08x %s ret=-0x%04x\n", depth, dn, unsigned(in), unsigned(*flags), how,
             unsigned(-ret));
  return ret;
}

}  // namespace cloud
