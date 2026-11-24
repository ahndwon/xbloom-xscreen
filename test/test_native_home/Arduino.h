// Native shim for the UI list test: the bits of Arduino the screens use.
#pragma once
#include <cstdint>
#include <cstdio>
#include <cstdarg>
#include <cstring>
uint32_t millis();
struct XbSerialShim {
  int printf(const char* f, ...) __attribute__((format(printf, 2, 3)));
  void println(const char* s = "") { std::printf("%s\n", s); }
  void print(const char* s) { std::printf("%s", s); }
};
extern XbSerialShim Serial;
