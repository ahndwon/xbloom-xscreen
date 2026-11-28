#pragma once

#include <strings.h>

#include "xb_update.h"

namespace upd {

struct HttpHeaders {
  int code = 0;
  uint32_t length = 0;
  size_t locationLength = 0;
  bool lengthSeen = false;
  bool chunked = false;

  bool redirect() const { return code == 301 || code == 302 || code == 307 || code == 308; }

  template<class Stream>
  const char* read(Stream& stream, char (&line)[kMaxUrl + 32], char (&location)[kMaxUrl + 1]) {
    const Line statusLine = readLine(stream, line);
    if (!statusLine.complete || statusLine.size >= sizeof line)
      return statusLine.size ? "HTTP status line truncated" : "Update network error";
    const View status(line);
    if ((!starts(status, "HTTP/1.1 ") && !starts(status, "HTTP/1.0 ")) || status.size() < 12 ||
        !digit(status[9]) || !digit(status[10]) || !digit(status[11]) ||
        (status.size() > 12 && status[12] != ' ')) return "Invalid release response";
    code = (status[9] - '0') * 100 + (status[10] - '0') * 10 + status[11] - '0';
    if (code != 200 && !redirect()) return "GitHub HTTP error";

    while (true) {
      const Line header = readLine(stream, line);
      if (header.complete && !header.size) {
        if (redirect()) return locationLength ? nullptr : "Redirect Location missing";
        return chunked && lengthSeen ? "Invalid release response" : nullptr;
      }
      View value(line);
      const bool hasColon = value.find(':') != View::npos;
      const auto key = take(value, ':');
      const bool isLocation = redirect() && hasColon && equalKey(key, "Location");
      const bool isLength = code == 200 && hasColon && equalKey(key, "Content-Length");
      const bool isTransfer = code == 200 && hasColon && equalKey(key, "Transfer-Encoding");
      const bool isEncoding = code == 200 && hasColon && equalKey(key, "Content-Encoding");

      if (isLocation && header.complete && header.valueLength > kMaxUrl) {
        locationLength = header.valueLength;
        return "Redirect too long";
      }
      if (!header.complete || header.size >= sizeof line) {
        if (isLocation) return "Redirect Location truncated";
        if (isLength || isTransfer || isEncoding) return "HTTP header truncated";
        if (!header.complete) return "Update network error";
        continue;
      }
      if (!hasColon) return "Invalid release response";
      while (!value.empty() && whitespace(value.front())) value.remove_prefix(1);
      while (!value.empty() && whitespace(value.back())) value.remove_suffix(1);

      if (isLocation && !value.empty()) {
        if (locationLength) return "Invalid release redirect";
        copy(value, location, sizeof location);
        locationLength = value.size();
      }
      if (isTransfer) {
        if (chunked || !equalKey(value, "chunked")) return "Invalid release response";
        chunked = true;
      }
      if (isEncoding && !equalKey(value, "identity")) return "Invalid release response";
      if (isLength) {
        if (lengthSeen || !decimal(value, length)) return "Invalid release response";
        lengthSeen = true;
      }
    }
  }

 private:
  struct Line {
    size_t size = 0;
    size_t valueLength = 0;
    bool complete = false;
  };

  static bool whitespace(char c) { return c == ' ' || c == '\t'; }

  static bool equalKey(View key, const char* name) {
    return key.size() == strlen(name) && strncasecmp(key.data(), name, key.size()) == 0;
  }

  static bool decimal(View text, uint32_t& out) {
    if (text.empty() || text.size() > 10) return false;
    uint64_t value = 0;
    for (char c : text) {
      if (!digit(c)) return false;
      value = value * 10 + c - '0';
    }
    if (value > UINT32_MAX) return false;
    out = uint32_t(value);
    return true;
  }

  template<class Stream, size_t Capacity>
  static Line readLine(Stream& stream, char (&line)[Capacity]) {
    Line result;
    bool colonSeen = false;
    size_t valueStart = View::npos;
    // Keep the prefix for header identification, then drain through CRLF.
    // The transport's exchange deadline also applies while draining.
    while (true) {
      const int c = stream.read();
      if (c == '\r') {
        result.complete = stream.read() == '\n';
        break;
      }
      if (c < 0 || (c < ' ' && c != '\t') || c == 127) break;
      if (result.size < Capacity - 1) line[result.size] = char(c);
      if (colonSeen && !whitespace(char(c))) {
        if (valueStart == View::npos) valueStart = result.size;
        result.valueLength = result.size - valueStart + 1;
      }
      colonSeen |= c == ':';
      ++result.size;
    }
    line[std::min(result.size, Capacity - 1)] = 0;
    return result;
  }
};

}  // namespace upd
