#include "events.h"

#include <string.h>

Queues g_q = {};

void postAppEvent(AppEvtType t, uint8_t arg, int16_t n, const char* text) {
  if (!g_q.appEvt) return;
  AppEvent e = {};
  e.type = t;
  e.arg = arg;
  e.n = n;
  if (text) strlcpy(e.text, text, sizeof e.text);
  xQueueSend(g_q.appEvt, &e, 0);  // UI events only; never a BLE frame
}

bool postNet(NetCmdType t, const char* arg) {
  if (!g_q.netCmd) return false;
  NetCmd c = {};
  c.type = t;
  if (arg) strlcpy(c.arg, arg, sizeof c.arg);
  return xQueueSend(g_q.netCmd, &c, 0) == pdTRUE;
}

bool postMachine(MachineCmdType t, uint32_t recipeId, bool bypassAck, uint32_t fingerprint, bool noGrind,
                 bool replace) {
  if (!g_q.machineCmd) return false;
  MachineCmd c = {};
  c.type = t;
  c.recipeId = recipeId;
  c.bypassAcknowledged = bypassAck;
  c.fingerprint = fingerprint;
  c.noGrind = noGrind;
  c.replace = replace;
  return xQueueSend(g_q.machineCmd, &c, 0) == pdTRUE;
}
