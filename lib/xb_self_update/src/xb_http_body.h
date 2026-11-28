#pragma once

#include "xb_update.h"

namespace upd {

// The stream blocks until data, EOF, or its idle deadline. Positive reads may be short.
enum class Framing { Length, Close, Chunked };

class HttpBody {
 public:
  HttpBody(Framing framing = Framing::Close, size_t length = 0)
      : framing_(framing), remaining_(length) {}

  template<class Stream>
  int read(Stream& stream, uint8_t* out, size_t capacity) {
    if (done_ || !capacity) return 0;
    if (framing_ == Framing::Close) {
      const int n = stream.read(out, capacity);
      return n > 0 ? n : stream.cleanEof() ? 0 : -1;
    }
    if (!remaining_ && framing_ == Framing::Chunked) {
      if (chunkRead_ && (stream.read() != '\r' || stream.read() != '\n')) return -1;
      char line[256];
      if (!readLine(stream, line, sizeof line, 256)) return -1;
      View sizeLine(line);
      const auto digits = take(sizeLine, ';');
      if (digits.empty() || digits.size() > 8) return -1;
      for (char c : digits) {
        const int value = hex(c);
        if (value < 0) return -1;
        remaining_ = remaining_ * 16 + value;
      }
      if (!remaining_) {
        size_t budget = 2048;
        while (budget && readLine(stream, line, sizeof line, budget)) {
          if (!line[0]) {
            done_ = true;
            return 0;
          }
          if (!strchr(line, ':')) break;
          budget -= strlen(line) + 2;
        }
        return -1;
      }
      chunkRead_ = true;
    }
    if (!remaining_) return 0;
    const int n = stream.read(out, std::min(capacity, remaining_));
    if (n <= 0) return -1;
    remaining_ -= n;
    return n;
  }

 private:
  template<class Stream>
  static bool readLine(Stream& stream, char* line, size_t capacity, size_t budget) {
    for (size_t n = 0; n + 1 < capacity && budget >= 2; ++n, --budget) {
      const int c = stream.read();
      if (c == '\r') {
        line[n] = 0;
        return stream.read() == '\n';
      }
      if (c < ' ' && c != '\t') return false;
      line[n] = char(c);
    }
    return false;
  }

  Framing framing_;
  size_t remaining_;
  bool chunkRead_ = false, done_ = false;
};

enum class BodyResult { Complete, Oversized, Truncated };

// The caller supplies cap + 1 bytes, so an unknown-length body's final byte can be probed.
template<class Reader>
BodyResult readBounded(Reader& reader, uint8_t* out, size_t cap, size_t& got) {
  got = 0;
  while (got <= cap) {
    const int n = reader.read(out + got, cap + 1 - got);
    if (n < 0) return BodyResult::Truncated;
    if (!n) return BodyResult::Complete;
    got += n;
  }
  return BodyResult::Oversized;
}

}  // namespace upd
