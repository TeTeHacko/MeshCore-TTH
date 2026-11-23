#pragma once

#include <stdint.h>

// CUSTOM (TeTeHacko): battery thresholds of a solar node, settable at runtime.
//
// remote-mast (11/2026) faces east and gets no direct sun in winter: -50 mV a day
// with consumption unchanged. Upstream NRF52_POWER_MANAGEMENT only refuses to
// BOOT below a compiled threshold; nothing switches a RUNNING node off, so the
// cell runs down to the brown-out and the panel then restarts the node on a
// cell that cannot hold it. Two thresholds, both in mV, 0 = off:
//
//   bootlock  checked once at boot: below it the node goes to SYSTEMOFF and the
//             board's LPCOMP wakes it when the battery recovers
//   cutoff    checked while running: CUTOFF_SAMPLES readings in a row below it
//             (one every CHECK_MS, so a TX dip cannot trigger it) and the node
//             goes to the same SYSTEMOFF
//
// cutoff must stay below bootlock: a node switched off at the cutoff then only
// starts again once the battery is past bootlock, which is the hysteresis.
// External power (USB) disarms the cutoff, a reading under 1 V is an ADC glitch
// and is ignored. The LPCOMP wake level is hardware (a fraction of VDD), not
// one of these.
//
// Pure logic, no Arduino: driven from NodeMaintenance, tested on the host.
class LowVoltageGuard {
public:
  static constexpr uint16_t MIN_MV = 3000;
  static constexpr uint16_t MAX_MV = 4200;
  static constexpr uint32_t CHECK_MS = 60000;
  static constexpr uint8_t CUTOFF_SAMPLES = 3;
  static constexpr uint16_t GLITCH_MV = 1000;

  void begin(uint32_t now, uint16_t bootlock_mv, uint16_t cutoff_mv) {
    _bootlock = bootlock_mv;
    _cutoff = cutoff_mv;
    _last_check = now;
    _low = 0;
  }

  uint16_t bootlock() const { return _bootlock; }
  uint16_t cutoff() const { return _cutoff; }
  uint8_t lowSamples() const { return _low; }

  // NULL if the pair is acceptable, else the reason (for the CLI reply).
  static const char* validate(uint16_t bootlock_mv, uint16_t cutoff_mv) {
    if (bootlock_mv != 0 && (bootlock_mv < MIN_MV || bootlock_mv > MAX_MV)) return "bootlock out of range";
    if (cutoff_mv != 0 && (cutoff_mv < MIN_MV || cutoff_mv > MAX_MV)) return "cutoff out of range";
    if (cutoff_mv != 0 && bootlock_mv != 0 && cutoff_mv >= bootlock_mv) return "cutoff must be below bootlock";
    return 0;
  }

  bool set(uint16_t bootlock_mv, uint16_t cutoff_mv) {
    if (validate(bootlock_mv, cutoff_mv)) return false;
    _bootlock = bootlock_mv;
    _cutoff = cutoff_mv;
    _low = 0;
    return true;
  }

  // True when poll() would take a reading: read the battery only then (the ADC
  // read is not free on every board -- SenseCAP waits 10 ms for the divider).
  bool due(uint32_t now) const { return (uint32_t)(now - _last_check) >= CHECK_MS; }

  // Returns true when the node should switch off now.
  bool poll(uint32_t now, uint16_t batt_mv, bool external_power) {
    if (!due(now)) return false;
    _last_check = now;
    if (_cutoff == 0 || external_power) { _low = 0; return false; }
    if (batt_mv < GLITCH_MV) return false;   // not a reading, keep the count
    if (batt_mv >= _cutoff) { _low = 0; return false; }
    if (_low < CUTOFF_SAMPLES) _low++;
    return _low >= CUTOFF_SAMPLES;
  }

private:
  uint16_t _bootlock = 0;
  uint16_t _cutoff = 0;
  uint32_t _last_check = 0;
  uint8_t _low = 0;
};
