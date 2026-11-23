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
// The Net task opens one cancellation scope around each cloud operation, including Wi-Fi
// bring-up and, for a sync, staging the cache. Any task may request cancellation.
class Operation {
 public:
  Operation();
  ~Operation();
  Operation(const Operation&) = delete;
  Operation& operator=(const Operation&) = delete;
};

void abort();
bool aborted();
bool claimCommit();

// Test hook (on-device creds test): true if the login body buffer holds no residue.
bool loginBufferIsZero();

}  // namespace cloud
