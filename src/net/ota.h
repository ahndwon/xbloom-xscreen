// ota.h — wireless update window (XS-10), Net task only. ArduinoOTA (espota protocol) on UDP
// 3232 with challenge-response auth over MD5(code) (app/ota_secret.h), advertised over mDNS as
// xbloom-screen.local (_arduino._tcp) ONLY while the window is open. Opening is refused while the
// machine task holds the radio (staged / armed / brewing); while open, loads are refused and the
// machine link is dropped (same radio rule as web setup). Update.end() checks the MD5 and the
// image; a failed or cut upload leaves the running app as it is. The new app boots "pending
// verify" and is confirmed only after it ran 20 s (markValidIfPending); a crash before that rolls
// the bootloader back to the previous app.
#pragma once
#include <stdint.h>

struct NetSnapshot;

namespace ota {

enum class St : uint8_t { Off, Connecting, Waiting, Receiving, Done, Failed };

constexpr uint32_t kWindowMs = 10UL * 60UL * 1000UL;  // closes by itself after 10 min
constexpr int kMaxAuthFails = 5;                     // then the window closes
constexpr const char* kHost = "xbloom-screen";
constexpr uint16_t kPort = 3232;

void begin();                         // NVS namespace "xbota" (from setup())
// The window is up (connecting / waiting / receiving / restarting). St::Failed is only shown.
void open(void (*publish)(), bool (*pump)());
void close(const char* why);
bool isOpen();
void loop();                          // Net task loop: serves the window, times it out
void regenerate();                    // new code; closes an open window (the Net task reopens it)
void fill(NetSnapshot& s);
// After an OTA boot: confirm the running app once it has run kHealthyMs (UI task tick).
constexpr uint32_t kHealthyMs = 20000;
void markValidIfPending();
void logBootPartition();              // "[ota] running app0 (valid)" at boot
// After a confirmed OTA boot: Wi-Fi on for kAnnounceMs with mDNS _xbloom._tcp, TXT ver / elf (the
// first 8 bytes of the app ELF SHA-256) so the Mac script can tell the NEW build came back.
// Skipped when the machine holds the radio. Nothing listens on the port.
constexpr uint32_t kAnnounceMs = 90000;
bool bootedFromOta();                 // this boot started as "pending verify"
void announce(bool (*pump)());
bool announcing();                    // keeps Wi-Fi on (a sync meanwhile must not switch it off)
void elfShort(char out[17]);

}  // namespace ota
