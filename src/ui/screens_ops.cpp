// Screen table: build / update / event / leave hooks and whether swipe-right / BOOT = back.
#include "ui.h"

namespace ui {

void bootBuild(lv_obj_t*);
void homeBuild(lv_obj_t*);
void homeUpdate();
void statusBuild(lv_obj_t*);
void statusUpdate();
void statusEvent(const AppEvent&);
void settingsBuild(lv_obj_t*, Scr);
void settingsEvent(const AppEvent&);
void settingsUpdate();
void recipesBuild(lv_obj_t*);
void recipesUpdate();
void categoriesBuild(lv_obj_t*);
void categoriesUpdate();
void detailBuild(lv_obj_t*);
void detailUpdate();
void approveBuild(lv_obj_t*);
void approveUpdate();
void approveLeave();
void approveEvent(const AppEvent&);
void brewBuild(lv_obj_t*);
void brewUpdate();
void doneBuild(lv_obj_t*);
void doneUpdate();
void setupBuild(lv_obj_t*);
void setupUpdate();
void setupEvent(const AppEvent&);
void setupLeave();
void keyboardBuild(lv_obj_t*);
void keyboardLeave();
void keyboardUpdate();
void replaceBuild(lv_obj_t*);
void replaceUpdate();
void otaBuild(lv_obj_t*);
void otaUpdate();
void otaLeave();
void updateBuild(lv_obj_t*);
void updateRefresh();
void updateLeave();

const ScreenOps& ops(Scr s) {
  static const ScreenOps kOps[] = {
      /* Boot     */ {bootBuild, nullptr, nullptr, nullptr, false},
      /* Setup    */ {setupBuild, setupUpdate, setupEvent, setupLeave, true},
      /* Keyboard */ {keyboardBuild, keyboardUpdate, nullptr, keyboardLeave, true},
      /* Home     */ {homeBuild, homeUpdate, nullptr, nullptr, false},
      /* Recipes  */ {recipesBuild, recipesUpdate, nullptr, nullptr, true},
      /* Detail   */ {detailBuild, detailUpdate, nullptr, nullptr, true},
      /* Approve  */ {approveBuild, approveUpdate, approveEvent, approveLeave, true},
      /* Brew     */ {brewBuild, brewUpdate, nullptr, nullptr, false},  // only the explicit Cancel control
      /* Done     */ {doneBuild, doneUpdate, nullptr, nullptr, true},
      /* Status   */ {statusBuild, statusUpdate, statusEvent, nullptr, true},
      /* Settings */ {[](lv_obj_t* s) { settingsBuild(s, Scr::Settings); }, settingsUpdate, settingsEvent, nullptr, true},
      /* Categories */ {categoriesBuild, categoriesUpdate, nullptr, nullptr, true},
      /* Replace  */ {replaceBuild, replaceUpdate, nullptr, nullptr, true},  // '<' / swipe right = cancel
      /* Ota      */ {otaBuild, otaUpdate, nullptr, otaLeave, true},  // leaving closes the window
      /* Update   */ {updateBuild, updateRefresh, nullptr, updateLeave, true},
      {[](lv_obj_t* s) { settingsBuild(s, Scr::SettingsMachine); }, settingsUpdate, settingsEvent, nullptr, true},
      {[](lv_obj_t* s) { settingsBuild(s, Scr::SettingsNetwork); }, settingsUpdate, settingsEvent, nullptr, true},
      {[](lv_obj_t* s) { settingsBuild(s, Scr::SettingsDisplay); }, settingsUpdate, settingsEvent, nullptr, true},
      {[](lv_obj_t* s) { settingsBuild(s, Scr::SettingsUpdate); }, settingsUpdate, settingsEvent, nullptr, true},
      {[](lv_obj_t* s) { settingsBuild(s, Scr::SettingsMore); }, settingsUpdate, settingsEvent, nullptr, true},
  };
  return kOps[int(s)];
}

}  // namespace ui
