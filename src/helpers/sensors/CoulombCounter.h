// CUSTOM (TeTeHacko): charge counter for an INA in the battery line
// (`sensor set ina.coulomb 1`). Header-only and free of Arduino so the native
// tests cover it (test/test_coulomb_counter).
//
// The INA226 averages the shunt voltage in hardware without gaps (continuous
// mode, (8.244 ms shunt + 0.14 ms bus) x 1024 = one result every ~8.6 s); the firmware picks
// the latest result up once per period and integrates it over the time since
// the previous pick. Sign convention follows the wiring: IN+ on the cells,
// IN- on the board, so current OUT of the battery (the node draws) is positive
// and current INTO it (charging) negative. The two directions are summed
// separately: a solar node's daily balance is out - in, and each alone is
// what the calculator needs (consumption at night, harvest by day).
#pragma once

#include <stdint.h>

struct CoulombCounter {
  // micro-amp-milliseconds; 2^64 uA*ms = 5e9 Ah, no overflow in practice
  uint64_t out_uams = 0, in_uams = 0;
  int32_t last_ua = 0;          // latest averaged current, signed
  uint32_t samples = 0;

  // A gap this long means the reads stopped (bus error, busy loop): the old
  // current is not extrapolated over it, the time is simply not counted.
  static const uint32_t MAX_DT_MS = 60000;

  void add(int32_t current_ua, uint32_t dt_ms) {
    last_ua = current_ua;
    samples++;
    if (dt_ms == 0 || dt_ms > MAX_DT_MS) return;
    if (current_ua >= 0) out_uams += (uint64_t)current_ua * dt_ms;
    else in_uams += (uint64_t)(-(int64_t)current_ua) * dt_ms;
  }
  // charge in micro-amp-hours, saturating (4295 Ah: ~50 years at 10 mA)
  static uint32_t uah(uint64_t uams) {
    uint64_t v = uams / 3600000ULL;
    return v > 0xFFFFFFFFULL ? 0xFFFFFFFFu : (uint32_t)v;
  }
  uint32_t outUah() const { return uah(out_uams); }
  uint32_t inUah() const { return uah(in_uams); }
  void reset() { out_uams = in_uams = 0; last_ua = 0; samples = 0; }
};
