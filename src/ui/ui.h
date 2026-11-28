// ui.h — UI task internals. Only the UI task touches LVGL (PLAN.md §3); everything else talks to it
// through queues and snapshots by value. No screen, gesture, button or setting starts a brew.
#pragma once
#include <lvgl.h>

#include "app/events.h"
#include "app/ota_gate.h"
#include "widgets.h"
#include "xb_recipe.h"

namespace ui {

enum class Scr : uint8_t { Boot, Setup, Keyboard, Home, Recipes, Detail, Approve, Brew, Done, Status, Settings, Categories,
                           Replace,  // Replace (XS-6): confirm replacing the armed, unstarted recipe
                           Ota, Update, SettingsMachine, SettingsNetwork, SettingsDisplay, SettingsUpdate, SettingsMore };

constexpr bool isSettingsScreen(Scr s) {
  return s == Scr::Settings || (s >= Scr::SettingsMachine && s <= Scr::SettingsMore);
}

struct State {
  MachineSnapshot m;
  NetSnapshot n;
  bool haveM = false, haveN = false;
  uint32_t selectedId = 0;     // recipe on Detail / Approve / Brew
  xb::Recipe recipe;           // copy of the selected recipe
  bool haveRecipe = false;
  bool sendNoGrind = false;    // the current send is a one-shot "No Grind" copy
  uint8_t lastTerminal = 0;    // xb::BrewPhase of the last outcome
  xb::TerminalResult terminal; // frozen outcome shown on Done (from the snapshot, by seq)
  uint32_t terminalSeqSeen = 0;
  uint8_t lastLoadFail = 0;
  bool ambiguous = false;
  bool booted = false;
};
extern State g;

struct ScreenOps {
  void (*build)(lv_obj_t* scr);
  void (*update)();                      // ~10 Hz while visible
  void (*event)(const AppEvent& e);      // app events while visible (may be null)
  void (*leave)();                       // before the screen is deleted (may be null)
  bool backAllowed;
};
const ScreenOps& ops(Scr s);
// Adds the shared left-edge '<' (widgets.h backChevron) as the LAST child of `scr`, after the
// screen built its content (above lists, rims, scroll arcs): Home -> Categories (same as its left
// swipe); every backAllowed screen -> back() (same as the right-swipe back gesture); none on the
// other screens (Boot, Brew). Also binds the right-swipe gesture where back is allowed.
void attachBackChevron(lv_obj_t* scr, Scr s);

// XS-6 follow-up 2: a back / home navigation FROM these screens cancels our armed, unstarted
// recipe (MachineCmdType::LeaveCancel). Not from Replace: its 취소 declines the replace and keeps
// the armed recipe.
constexpr bool backCancelsArmed(Scr from) { return from == Scr::Approve || from == Scr::Detail; }

// XS-10: whether the wireless update window may open now (from the snapshots; the Net task
// re-checks the radio / portal when it opens).
otagate::Refuse otaGateNow();

void go(Scr s);          // push + build + load
void replace(Scr s);     // replace the current screen (no history)
void back();
void home();
Scr current();
void relanguage();       // rebuild the current screen after a language change

void start();            // creates the UI task
void bootStep(int step, const char* label);  // from setup() before the UI task runs

void toast(const char* msg);
// Display power (display_cfg.h): re-apply the active level after a settings change, and log
// "[disp] brightness N standby N timeout Ns".
void applyDisplay();
void logDisplay(const char* why);
void overlay(const char* headline, const char* body, bool danger);
bool loadRecipe(uint32_t id);  // copy into g.recipe

// Formatting helpers
void fmtTime(char* out, size_t n, uint32_t ms, bool valid);
void fmtRatio(char* out, size_t n, uint32_t totalMl, uint8_t dose);
lv_color_t recipeAccent(const xb::Recipe& r);
const char* cupName(uint8_t cupType);
const char* stateWord();

}  // namespace ui
