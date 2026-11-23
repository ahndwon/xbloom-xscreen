// secrets.example.h — copy to include/secrets.h (gitignored) for DEVELOPMENT ONLY.
// Only the [env:dev] build reads it (-D XB_DEV_SEED) to seed Wi-Fi into NVS when NVS has none.
// An env:dev image contains this Wi-Fi password: never distribute it.
// There is deliberately no xBloom email/password here: log in through the portal or the keyboard.
#pragma once
#define XB_WIFI_SSID "your-ssid"
#define XB_WIFI_PASS "your-wifi-password"
