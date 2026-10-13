#pragma once

// Telemetry from a Chytra Budka (ESP32-S3 bird box) over a one-way UART line.
//
// The budka sends one NMEA-style line every ~30 s (firmware/main/mc_link.h in
// the chytra-budka repo):
//
//   CB1 id=0a1b2c t=21.4 h=63 p=1013.2 v1=5.04 i1=0.221 w1=1.11 wh1=310.75
//       v2=4.96 i2=0.090 w2=0.45 wh2=111.70 mot=3 up=1234*5A\r\n   (one line)
//
// Meter k is the meter's position among the budka's saved BLE devices (sorted
// by id), so it keeps its number while another meter drops out; numbers above
// BUDKA_LINK_METERS are ignored here. The box's
// own sensors (t/h/p/mot) take one LPP channel; meter k gets the k-th channel
// after it.
//
// `*XX` is the XOR of every byte between the leading 'C' and the '*'. A line
// with a bad checksum or an unknown version is dropped whole. Keys the budka
// could not read are simply absent; a value not refreshed for
// BUDKA_LINK_STALE_MS is left out of the telemetry instead of being reported
// stale.
//
// Wiring: budka "mc_tx" pad -> BUDKA_LINK_RX_PIN, plus GND. The UART needs a TX
// pin too, but nothing is ever sent; BUDKA_LINK_TX_PIN defaults to the XIAO's
// LED_GREEN, which idles HIGH (= LED off) like an unused TX line does.

#include "EnvironmentSensorManager.h"

#if ENV_INCLUDE_GPS
  #error "BudkaLinkSensorManager uses Serial1, which the GPS code also claims"
#endif

#ifndef BUDKA_LINK_BAUD
  #define BUDKA_LINK_BAUD 115200
#endif
#ifndef BUDKA_LINK_METERS
  #define BUDKA_LINK_METERS 3
#endif
#ifndef BUDKA_LINK_STALE_MS
  #define BUDKA_LINK_STALE_MS (120UL * 1000UL)
#endif

class BudkaLinkSensorManager : public EnvironmentSensorManager {
public:
  bool begin() override;
  bool querySensors(uint8_t requester_permissions, CayenneLPP& telemetry) override;
  void loop() override;

  // Cumulative PIR count as last reported by the budka (hasMotion() = the
  // budka has a PIR and sent a count), and millis() of the last valid line
  // (0 = none yet) — enough for an app to alert on new motion or a silent
  // budka.
  bool hasMotion() const { return mot_valid; }
  uint32_t motionCount() const { return mot; }
  unsigned long lastLineMillis() const { return last_line_ms; }

private:
  struct Val {
    float v = 0;
    unsigned long at = 0;   // millis() of the last update, 0 = never
  };
  Val t, h, p;
  Val volt[BUDKA_LINK_METERS], amp[BUDKA_LINK_METERS], watt[BUDKA_LINK_METERS], wh[BUDKA_LINK_METERS];
  uint32_t mot = 0;
  bool mot_valid = false;
  unsigned long mot_at = 0;
  unsigned long last_line_ms = 0;

  char line[256];
  size_t len = 0;

  void handleLine();
  bool fresh(const Val& x) const;
};
