#include <cstdio>

#include "app/version.h"
#include "i18n.h"
#include "update_ui.h"

namespace ui {

namespace detail {
lv_obj_t* quietButton(lv_obj_t* parent, const char* text, lv_event_cb_t cb, void* ud);
}

namespace {
using UpdateState = upd::State;
lv_obj_t *s_title, *s_versions, *s_info, *s_action, *s_cancel, *s_rim;
float s_frac = -1;
uint32_t s_confirmed = 0;

UpdateState state() {
  return g.n.updateTicket == upd::ticket.latest() ? UpdateState(g.n.updateState) : UpdateState::Checking;
}

void action(lv_event_t*) {
  const auto id = upd::ticket.latest();
  if (state() == UpdateState::Ready && s_confirmed != id && upd::ticket.pending(id)) {
    if (postUpdate(NetCmdType::UpdateConfirm, id)) s_confirmed = id;
  } else if (state() == UpdateState::Failed) {
    startUpdateCheck();
  }
}

lv_obj_t* centered(lv_obj_t* scr, const lv_font_t* font, lv_color_t color, int y, int lines) {
  lv_obj_t* item = fitLabel(scr, "", font, color, 310, lines, 0);
  lv_obj_set_style_text_align(item, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_align(item, LV_ALIGN_CENTER, 0, y);
  return item;
}
}  // namespace

void updateRefresh();

void updateBuild(lv_obj_t* scr) {
  s_title = centered(scr, theme::sans28(), theme::text(), -117, 2);
  s_versions = centered(scr, theme::sans20(), theme::text(), -45, 3);
  s_info = centered(scr, theme::sans20(), theme::muted(), 13, 2);
  s_action = pill(scr, i18n::tr("Update"), theme::text(), theme::onAccent(), 240, 64, action, nullptr);
  lv_obj_align(s_action, LV_ALIGN_CENTER, 0, 77);
  s_cancel = detail::quietButton(scr, "Cancel", [](lv_event_t*) { back(); }, nullptr);
  lv_obj_align(s_cancel, LV_ALIGN_CENTER, 0, 143);
  s_rim = rimArc(scr);
  s_frac = -1;
  updateRefresh();
}

void updateRefresh() {
  const auto st = state();
  const char* title = "Check for update";
  const char* info = "";
  char versions[128] = "", detail[64];
  bool showVersions = false;
  switch (st) {
    case UpdateState::Off:
    case UpdateState::Checking: title = "Checking for update"; break;
    case UpdateState::Ready: title = "Update available"; showVersions = true; break;
    case UpdateState::Current: title = "Up to date"; showVersions = true; break;
    case UpdateState::Ahead: title = "Already on a newer version"; showVersions = true; break;
    case UpdateState::Downloading:
      title = "Downloading update";
      showVersions = true;
      snprintf(detail, sizeof detail, i18n::tr("Receiving %u%%"), unsigned(g.n.updatePct));
      info = detail;
      break;
    case UpdateState::Verifying: title = "Verifying update"; showVersions = true; break;
    case UpdateState::Done: title = "Updated · restarting"; break;
    case UpdateState::Failed: title = "Update failed"; info = g.n.updateMsg; break;
  }
  if (showVersions) {
    constexpr char running[] = XB_FW_VERSION;
    const char* v = g.n.updateUnordered || running[0] == 'v' ? "" : "v";
    snprintf(versions, sizeof versions, i18n::tr("Current %s%s → New %s"), v, running, g.n.updateTag);
  }
  if (st == UpdateState::Ready) {
    const auto kib = (g.n.updateSize + 512) / 1024;
    snprintf(detail, sizeof detail, i18n::tr(g.n.updateUnordered ? "%lu KiB · Unversioned build" : "%lu KiB"),
             static_cast<unsigned long>(kib));
    info = detail;
  }
  setText(s_title, title);
  setText(s_versions, versions);
  setText(s_info, info);
  const bool actionable = (st == UpdateState::Ready && s_confirmed != upd::ticket.latest()) || st == UpdateState::Failed;
  setHidden(s_action, !actionable);
  if (actionable) setText(lv_obj_get_child(s_action, 0), st == UpdateState::Failed ? "Try again" : "Update");
  setHidden(s_cancel, st == UpdateState::Done);
  setText(lv_obj_get_child(s_cancel, 0), st == UpdateState::Current || st == UpdateState::Ahead || st == UpdateState::Failed ? "Close" : "Cancel");
  const float fraction = st == UpdateState::Downloading ? g.n.updatePct / 100.0f
                       : st == UpdateState::Verifying || st == UpdateState::Done ? 1.0f : 0.0f;
  if (s_frac != fraction) {
    const RimSeg seg{1.0f, theme::text(), false};
    rimSet(s_rim, &seg, 1, fraction, -1, -1, theme::text());
    s_frac = fraction;
  }
}

void updateLeave() { upd::ticket.cancel(upd::ticket.latest()); }

}  // namespace ui
