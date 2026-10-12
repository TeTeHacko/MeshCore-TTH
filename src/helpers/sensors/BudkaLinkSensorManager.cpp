// Compiled only into envs that wire a budka in (-D BUDKA_LINK_RX_PIN=<pin>);
// every other sensor env globs helpers/sensors too and must not see it.
#ifdef BUDKA_LINK_RX_PIN

#include "BudkaLinkSensorManager.h"

#include <stdlib.h>
#include <string.h>

#ifndef BUDKA_LINK_TX_PIN
  #define BUDKA_LINK_TX_PIN LED_GREEN
#endif

bool BudkaLinkSensorManager::begin() {
  bool ok = EnvironmentSensorManager::begin();
  Serial1.setPins(BUDKA_LINK_RX_PIN, BUDKA_LINK_TX_PIN);
  Serial1.begin(BUDKA_LINK_BAUD);
  MESH_DEBUG_PRINTLN("budka link: RX on pin %d at %d baud", BUDKA_LINK_RX_PIN, BUDKA_LINK_BAUD);
  return ok;
}

bool BudkaLinkSensorManager::fresh(const Val& x) const {
  return x.at != 0 && (millis() - x.at) < BUDKA_LINK_STALE_MS;
}

void BudkaLinkSensorManager::loop() {
  EnvironmentSensorManager::loop();
  while (Serial1.available()) {
    char c = (char)Serial1.read();
    if (c == '\n' || c == '\r') {
      if (len > 0) {
        line[len] = 0;
        handleLine();
      }
      len = 0;
    } else if (len < sizeof(line) - 1) {
      line[len++] = c;
    } else {
      len = 0;  // overlong = garbage on the wire; resync on the next newline
    }
  }
}

static int hexval(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  return -1;
}

void BudkaLinkSensorManager::handleLine() {
  if (strncmp(line, "CB1 ", 4) != 0) return;
  char* star = strrchr(line, '*');
  if (!star || strlen(star) != 3) return;
  int hi = hexval(star[1]), lo = hexval(star[2]);
  if (hi < 0 || lo < 0) return;
  uint8_t cs = 0;
  for (char* q = line + 1; q < star; q++) cs ^= (uint8_t)*q;
  if (cs != (uint8_t)((hi << 4) | lo)) {
    MESH_DEBUG_PRINTLN("budka link: checksum mismatch, line dropped");
    return;
  }
  *star = 0;

  unsigned long now = millis();
  if (now == 0) now = 1;  // 0 means "never"
  for (char* tok = strtok(line + 4, " "); tok; tok = strtok(NULL, " ")) {
    char* eq = strchr(tok, '=');
    if (!eq) continue;
    *eq = 0;
    const char* k = tok;
    const char* v = eq + 1;
    Val* dst = NULL;
    if (!strcmp(k, "t")) dst = &t;
    else if (!strcmp(k, "h")) dst = &h;
    else if (!strcmp(k, "p")) dst = &p;
    else if (!strcmp(k, "v")) dst = &volt;
    else if (!strcmp(k, "i")) dst = &amp;
    else if (!strcmp(k, "w")) dst = &watt;
    else if (!strcmp(k, "wh")) dst = &wh;
    else if (!strcmp(k, "mot")) {
      mot = strtoul(v, NULL, 10);
      mot_valid = true;
      mot_at = now;
    }
    if (dst) {
      dst->v = strtof(v, NULL);
      dst->at = now;
    }
  }
  last_line_ms = now;
}

bool BudkaLinkSensorManager::querySensors(uint8_t requester_permissions, CayenneLPP& telemetry) {
  EnvironmentSensorManager::querySensors(requester_permissions, telemetry);
  if (!(requester_permissions & TELEM_PERM_ENVIRONMENT)) return true;

  // Everything from the budka shares one channel: the first one after the
  // on-board sensors. CayenneLPP allows one value per (channel, type).
  uint8_t ch = next_available_channel;
  bool any = false;
  if (fresh(t)) { telemetry.addTemperature(ch, t.v); any = true; }
  if (fresh(h)) { telemetry.addRelativeHumidity(ch, h.v); any = true; }
  if (fresh(p)) { telemetry.addBarometricPressure(ch, p.v); any = true; }
  if (fresh(volt)) { telemetry.addVoltage(ch, volt.v); any = true; }
  if (fresh(amp)) { telemetry.addCurrent(ch, amp.v); any = true; }
  // LPP_POWER is whole watts, unsigned — useless for a ~1 W box. Analog input
  // carries 0.01 resolution.
  if (fresh(watt)) { telemetry.addAnalogInput(ch, watt.v); any = true; }
  if (fresh(wh)) { telemetry.addEnergy(ch, wh.v / 1000.0f); any = true; }  // LPP energy is kWh
  if (mot_valid && (millis() - mot_at) < BUDKA_LINK_STALE_MS) {
    telemetry.addGenericSensor(ch, (float)mot);
    any = true;
  }
  if (any) next_available_channel++;
  return true;
}

#endif  // BUDKA_LINK_RX_PIN
