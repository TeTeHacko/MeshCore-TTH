#pragma once

#include <CayenneLPP.h>
#include <stdio.h>
#include "sensors/LocationProvider.h"

#define TELEM_PERM_BASE         0x01   // 'base' permission includes battery
#define TELEM_PERM_LOCATION     0x02
#define TELEM_PERM_ENVIRONMENT  0x04   // permission to access environment sensors

#define TELEM_CHANNEL_SELF   1   // LPP data channel for 'self' device

// GPS duty cycle (`gps duty`, gps_enabled == 2). A repeater that runs GPS only
// for the clock does not need a continuous fix: the receiver is powered just
// long enough to sync the RTC, then cut. On a solar node this is the single
// biggest lever there is -- an L76K draws 25-35 mA, an order of magnitude more
// than the whole radio + MCU budget it is being spent next to.
#ifndef GPS_DUTY_SYNC_INTERVAL_SECS
  // Once a day. The LF crystal (USE_LFXO) is +-20 ppm, plus ~40 ppm at -10 C:
  // ~5 s/day, far below what the mesh notices (replay window, login
  // timestamps). A reboot syncs at once regardless (setSettingValue "2").
  // 30 min (upstream's TIME_SYNC_INTERVAL) cost 0.25-0.75 mA for nothing.
  #define GPS_DUTY_SYNC_INTERVAL_SECS   86400
#endif
#ifndef GPS_DUTY_MAX_AWAKE_SECS
  // Cap on one sync attempt: a blocked sky must not turn duty cycle back into
  // "always on". A cold fix is tens of seconds, so this is deliberately loose.
  #define GPS_DUTY_MAX_AWAKE_SECS       300
#endif
#ifndef GPS_DUTY_RETRY_SECS
  // Backoff after a window that produced no fix (antenna, snow, indoors).
  // Each failed window is MAX_AWAKE at 46 mA: hourly that was 3.8 mA, ~16 %
  // of a mast node, exactly when snow covers the dome; 6 h makes it 0.64 mA.
  #define GPS_DUTY_RETRY_SECS           21600
#endif

class SensorManager {
public:
  double node_lat, node_lon;  // modify these, if you want to affect Advert location
  double node_altitude;       // altitude in meters

  SensorManager() { node_lat = 0; node_lon = 0; node_altitude = 0; }
  virtual bool begin() { return false; }
  virtual bool querySensors(uint8_t requester_permissions, CayenneLPP& telemetry) { return false; }
  virtual void loop() { }
  virtual int getNumSettings() const { return 0; }
  virtual const char* getSettingName(int i) const { return NULL; }
  virtual const char* getSettingValue(int i) const { return NULL; }
  virtual bool setSettingValue(const char* name, const char* value) { return false; }
  virtual LocationProvider* getLocationProvider() { return NULL; }
  virtual bool isGPSDetected() const { return false; }

  // Asked for when someone with LOCATION permission requests telemetry, so a
  // duty-cycled receiver does not answer with a position that is up to
  // GPS_DUTY_SYNC_INTERVAL_SECS old for the rest of that window.
  //
  // It deliberately does NOT wait for the fix -- the reply is assembled and
  // sent synchronously (BaseChatMesh.cpp), while a warm fix measured on a
  // T1000-E took ~65 s. So this request answers with what is known and pulls
  // the next window forward; the FOLLOWING request gets the fresh position.
  // With a periodic collector that costs one cycle and needs no scheduling.
  virtual void requestLocationRefresh() { }

  // CUSTOM (TeTeHacko): the INA shunt (mOhm) from prefs back into the driver
  // after boot; 0 = keep the build's value. A no-op without an INA chip.
  void applyInaShunt(float mohm) {
    if (mohm <= 0) return;
    char v[16];
    snprintf(v, sizeof(v), "%.3f", mohm);
    setSettingValue("ina.shunt", v);
  }

  // CUSTOM (TeTeHacko): `sensor set ina.coulomb 1` from prefs after boot.
  void applyInaCoulomb(uint8_t on) {
    if (on) setSettingValue("ina.coulomb", "1");
  }
  // CUSTOM (TeTeHacko): the battery-line charge counter (CoulombCounter.h), since
  // boot: uAh out of / into the battery and the latest averaged current (uA,
  // positive = drawn). false = no INA226 counting.
  virtual bool getCharge(uint32_t* out_uah, uint32_t* in_uah, int32_t* ua) const {
    (void)out_uah; (void)in_uah; (void)ua;
    return false;
  }

  // Live I2C scan, written into dest as text. Returns the number of devices
  // that answered, or -1 when the platform has no bus to scan.
  //
  // begin() already scans the bus, but only into a MESH_DEBUG log nobody has on
  // a deployed node -- so "is that sensor actually there?" was answerable only
  // by inference from telemetry, and inference is what produced a build flag
  // pointing INA226 at 0x40 to dodge a false detect at 0x44 (SHT41's address).
  virtual int scanI2C(char* dest, size_t max_len) { (void)dest; (void)max_len; return -1; }

  // Helper functions to manage setting by keys (useful in many places ...)
  const char* getSettingByKey(const char* key) {
    int num = getNumSettings();
    for (int i = 0; i < num; i++) {
      if (strcmp(getSettingName(i), key) == 0) {
        return getSettingValue(i);
      }
    }
    return NULL;
  }
};
