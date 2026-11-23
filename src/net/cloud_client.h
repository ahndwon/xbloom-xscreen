// cloud_client.h — HTTPS I/O for the unofficial xBloom cloud (PLAN.md §5). Read-only calls only.
// TLS is validated against the embedded CA bundle and needs wall-clock time.
#pragma once
#include "xc_map.h"

namespace cloud {

struct Result {
  xc::CloudErr err = xc::CloudErr::None;
  int http = 0;
  char info[96] = {0};
};

bool clockValid();
// Builds the plain-JSON login body in one fixed buffer, sends it, zeroizes the buffer and the
// caller's password on every path.
Result login(char* email, char* password, xc::Session& out);
Result listPage(const xc::Session& s, int adaptedModel, int page, xc::RecipeSink sink, void* ctx,
                xc::PageResult& pr);
Result detail(const char* shareId, xb::Recipe& out);
void abort();       // request: the current sync stops at its next page (any task may call)
void clearAbort();

}  // namespace cloud
