// xc_forms.h — request bodies and response classification for the xBloom cloud (PLAN.md §5.1, §5.3).
// Unofficial, reverse-engineered API; read-only calls only (login, list, public detail).
#pragma once
#include <ArduinoJson.h>

#include <cstddef>
#include <cstdint>
#include <string>

namespace xc {

constexpr const char* kBaseUrl = "https://client-api.xbloom.com/";
constexpr const char* kHost = "client-api.xbloom.com";
constexpr const char* kEpLogin = "tMemberLogin.thtml";
constexpr const char* kEpList = "tuMyTeaRecipeCreated.tuhtml";
constexpr const char* kEpDetail = "RecipeDetail.html";
constexpr const char* kReferer = "https://share-h5.xbloom.com/";
constexpr const char* kUserAgent =
    "Mozilla/5.0 (iPhone; CPU iPhone OS 17_0 like Mac OS X) AppleWebKit/605.1.15 "
    "(KHTML, like Gecko) Version/17.0 Mobile/15E148 Safari/604.1";
constexpr long kInterfaceVersion = 20240918;
constexpr long kPublicInterfaceVersion = 19700101;
constexpr const char* kSkey = "testskey";  // static app key, not a secret of the user
constexpr int kPageSize = 100;
constexpr int kPageCap = 20;

constexpr size_t kTokenMax = 384;

// Certificate validity check done in our code, because the pinned SDK's mbedTLS is built without
// MBEDTLS_HAVE_TIME_DATE (review #17). Times are UTC broken-down fields (year 4-digit, mon 1-12).
struct CertTime {
  int year, mon, day, hour, min, sec;
};
// true if from <= now <= to.
bool certTimeValid(const CertTime& from, const CertTime& to, const CertTime& now);

struct Session {
  uint32_t memberId = 0;
  char token[kTokenMax + 1] = {0};  // stored and sent VERBATIM (contains literal %2F sequences)
  bool valid() const { return memberId != 0 && token[0] != 0; }
};

enum class CloudErr : uint8_t { None, Time, Network, Tls, Http, Format, Rejected, Shape, NoMemory };
const char* cloudErrText(CloudErr e);

// Escapes `s` as JSON string content into out (no quotes). Returns false if it does not fit.
bool jsonEscapeInto(char* out, size_t cap, size_t& pos, const char* s);

// Login body in ONE caller-owned fixed buffer (wiped by the caller after sending). Plain JSON,
// not encrypted (live-verified form). Returns the length, 0 if it does not fit.
size_t buildLoginJson(char* buf, size_t cap, const char* email, const char* password);

// Compact JSON of the authenticated list form (to be encrypted).
std::string buildListForm(const Session& s, int pageNumber, int countPerPage, int adaptedModel);

// Public detail body (plain JSON).
std::string buildDetailBody(const char* shareId);

// Accepts "https://share-h5.xbloom.com/?id=XXX&..." or a bare id. URL-decodes once.
bool parseShareId(const char* in, char* out, size_t cap);

// Envelope: HTTP 2xx AND parseable JSON AND result == "success".
struct Envelope {
  CloudErr err = CloudErr::None;
  int http = 0;
  char info[96] = {0};
};
// httpStatus <= 0 means a transport-level failure classified by the caller.
Envelope classify(int httpStatus, bool jsonOk, JsonVariantConst root);

// Login response: token (string) + member.tableId (int). Missing either -> Shape.
CloudErr parseLogin(JsonVariantConst root, Session& out);
// Best effort: a country / area code in the login response ("member" object or top level), for
// the UI's "Auto (region)" language. The response shape for this is undocumented, so several
// plausible keys are tried; false when none is present. Never reads token/password fields.
bool regionFromLogin(JsonVariantConst root, char* cc, size_t cap);

}  // namespace xc
