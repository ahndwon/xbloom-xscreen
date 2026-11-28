// tools/fw_version.py sets XB_FW_VERSION for PlatformIO firmware builds.
#pragma once

#ifndef XB_FW_VERSION
#define XB_FW_VERSION "dev"
#endif

namespace xbver {

constexpr int kMaxLen = 31;

// Printable, short, no spaces / quotes: what the script emits and what a tag may carry.
constexpr bool okChar(char c) {
  return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '.' || c == '-' ||
         c == '+' || c == '_';
}
constexpr bool wellFormed(const char* v, int i = 0) {
  return v && (v[i] == 0 ? i > 0 : (i < kMaxLen && okChar(v[i]) && wellFormed(v, i + 1)));
}

}  // namespace xbver
