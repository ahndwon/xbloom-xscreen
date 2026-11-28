#include "actions.h"

#include "credential_slot.h"
#include "events.h"
#include "favorites.h"
#include "net/recipe_store.h"
#include "settings.h"

namespace actions {

bool requestLogin(const char* email, const char* password) {
  if (!creds::put(email, password)) return false;
  if (!postNet(NetCmdType::Login)) {  // queue full / not created: nothing may stay resident
    creds::wipe();
    return false;
  }
  return true;
}

void logout() {
  settings::logout();
  store::clearAccount();
}

void forgetAll(bool formatFs) {
  creds::wipe();
  settings::forgetEverything();
  favs::clear();  // XS-8: its own namespace "xbfav" (the device restarts right after)
  store::clearAll(formatFs);
}

}  // namespace actions
