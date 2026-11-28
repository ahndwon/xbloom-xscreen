// events.h — everything that crosses a task boundary, by value (PLAN.md §3).
// There is no start / commit / pause / resume message anywhere (§0).
#pragma once
#include <freertos/FreeRTOS.h>
#include <freertos/message_buffer.h>
#include <freertos/queue.h>
#include <stdint.h>

#include "xb_machine_fsm.h"
#include "xb_notify.h"
#include "xb_tracker.h"

// ---------------- UI -> Machine
// Refresh: Home pull-down - drop the link if it is up and reconnect (scan, connect, 8100, state).
// LeaveCancel (XS-6 follow-up 2): the user navigated back from detail / progress - cancel OUR
// armed, unstarted recipe (or abort our load before it arms); never a running / paused brew.
// Connect: a SYSTEM reconnect (setup portal / OTA window closed) - never clears a user pause.
// UserDisconnect / UserReconnect (XS-11, xb_userpause.h): the user's pause for the phone app.
enum class MachineCmdType : uint8_t { Connect, Disconnect, LoadRecipe, Cancel, RefreshInfo, Forget, Acknowledge, Refresh,
                                      LeaveCancel, UserDisconnect, UserReconnect };
struct MachineCmd {
  MachineCmdType type;
  uint32_t recipeId;  // LoadRecipe
  bool bypassAcknowledged;  // only meaningful with XB_ALLOW_BYPASS_ACK
  uint32_t fingerprint;     // LoadRecipe: xb::recipeFingerprint of the recipe shown on Detail
  bool noGrind;             // LoadRecipe: one-shot send with the grinder off (stored recipe unchanged)
  bool replace;             // LoadRecipe (XS-6): replace the armed, unstarted recipe (user confirmed)
};

// ---------------- UI / portal / machine -> Net
enum class NetCmdType : uint8_t {
  WifiConnect, StartPortal, StopPortal, Login, SyncRecipes, ImportShare,
  Logout, ForgetWifi, ForgetAll, WebSetup, WebSetupOff,
  WifiScan,  // on-device network picker; arg "1" = ignore the 15 s cache
  OtaOpen, OtaClose, OtaNewCode,  // XS-10 wireless update window (net/ota.h)
  UpdateCheck, UpdateConfirm,     // user-triggered GitHub update, arg is the UI ticket
  OtaAnnounce,                    // after a confirmed OTA boot: advertise the new build briefly
};
struct NetCmd {
  NetCmdType type;
  char arg[72];  // ImportShare: share id / URL. Login carries NO credentials (CredentialSlot).
};

// ---------------- -> UI
enum class AppEvtType : uint8_t {
  LinkChanged, MachineState, InfoUpdated, LoadStep, LoadArmed, LoadFailed, LoadAmbiguous, LoadNotLoaded,
  BrewStarted, BrewTerminal, CancelConfirmed, CancelNotConfirmed, CancelLinkLost,
  SyncStarted, SyncDone, SyncFailed, LoginOk, LoginFailed, ImportDone, ImportFailed,
  PortalUp, PortalDown, WifiUp, WifiDown, RecipesChanged, Busy, Toast,
};
struct AppEvent {
  AppEvtType type;
  uint8_t arg;
  int16_t n;
  char text[64];
};

enum class LinkUi : uint8_t { Off, Scanning, Connecting, Ready, Unsupported, NotFound, NoStatus,
                              Paused };  // XS-11: disconnected by the user, no scan until Reconnect

// Published by the Machine task at <= 10 Hz (xQueueOverwrite, length 1).
struct MachineSnapshot {
  LinkUi link;
  int8_t rssi;
  uint16_t mtu;
  bool stateKnown;
  uint8_t state;
  bool canLoad;
  uint8_t loadBlock;      // xb::LoadFail why canLoad is false
  bool canCancel;
  xb::LoadState load;
  xb::LoadFail lastFail;
  int8_t loadStep;
  xb::CancelState cancel;
  xb::BrewView brew;
  xb::MachineInfo info;
  bool infoFresh;
  bool waterLowReported;  // tank flag or warning on the current connection
  uint32_t loadedRecipeId;
  xb::TerminalResult terminal;   // latest outcome; the UI navigates on terminal.seq changes
  uint32_t rxOverflow, rxBad, txRejected, txSent;
  uint32_t nowMs;
  uint32_t rxFrames;              // frames received on this connection
  char machineName[24];           // clean adv name or "xBloom ABCD"
  bool asleep;                    // 8009 seen and nothing since: the cached state is only a hint
  bool refreshing;                // a pull-down refresh is in progress
  bool reconnecting;              // the link was dropped on purpose (stale / refresh / pre-send)
  bool preparingSend;             // a SEND is waiting for the link / a woken machine
  uint32_t rxAgeMs;               // since the latest frame on this link
  bool canOverride;               // XS-6: armed 0x1F, nothing started: SEND becomes REPLACE
  bool overriding;                // XS-6: cancelling the armed recipe before the new load
  bool userPaused;                // XS-11: the user disconnected the machine (RAM, until Reconnect)
};

enum class WifiUi : uint8_t { Off, Connecting, Up, Failed, Portal };
struct NetSnapshot {
  WifiUi wifi;
  bool haveWifiCreds;
  bool loggedIn;
  bool sessionSuspect;
  char emailMasked[64];
  bool syncing;
  uint32_t lastSyncEpoch;
  uint8_t lastErr;           // xc::CloudErr
  char lastErrText[64];
  char portalSsid[33];
  char portalPass[17];
  char staIp[16];
  bool webSetup;
  char webPin[7];
  // XS-10 wireless update window (ota::St): code shown only while waiting / receiving
  uint8_t otaState;
  uint8_t otaPct;
  uint16_t otaLeftS;
  char otaCode[10];  // "ABCD-EFGH"
  char otaMsg[48];
  uint32_t updateTicket, updateSize;
  uint8_t updateState, updatePct;
  bool updateUnordered;
  char updateTag[32], updateMsg[64];
  uint16_t recipeCount;
  uint32_t storeVersion;
};

struct Queues {
  QueueHandle_t machineCmd;
  QueueHandle_t netCmd;
  QueueHandle_t appEvt;
  QueueHandle_t machineSnap;  // length 1
  QueueHandle_t netSnap;      // length 1
  MessageBufferHandle_t bleRx;
};
extern Queues g_q;

void postAppEvent(AppEvtType t, uint8_t arg = 0, int16_t n = 0, const char* text = nullptr);
bool postNet(NetCmdType t, const char* arg = nullptr);
bool postMachine(MachineCmdType t, uint32_t recipeId = 0, bool bypassAck = false, uint32_t fingerprint = 0,
                 bool noGrind = false, bool replace = false);
