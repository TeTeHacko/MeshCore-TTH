#pragma once

#include <stdint.h>

// CUSTOM (TeTeHacko): adaptive battery-voltage power saving (#47).
//
// Two independent hysteresis stages driven by the same 60 s battery poll as
// LowVoltageGuard (so we pay for the SenseCAP divider read only once):
//
//   rxgain   below low_mv for SAMPLES readings -> disable SX126x RX boosted gain
//            at/above high_mv for SAMPLES readings -> restore user preference
//   rxps     below low_mv for SAMPLES readings -> enable RXPS balanced (if the
//            user did not configure RXPS manually)
//            at/above high_mv for SAMPLES readings -> restore continuous RX
//
// External power (USB) immediately releases both stages and clears the counters.
// Readings below GLITCH_MV are ignored as ADC glitches without resetting counts.
// Pure logic, no Arduino: driven from NodeMaintenance, tested on the host.
class BatteryPowerSave {
public:
  static constexpr uint16_t MIN_MV = 3000;
  static constexpr uint16_t MAX_MV = 4200;
  static constexpr uint16_t MIN_HYST_MV = 50;
  static constexpr uint16_t DEFAULT_HYST_MV = 150;
  static constexpr uint32_t CHECK_MS = 60000;
  static constexpr uint8_t SAMPLES = 3;
  // Below 2.5 V is either an ADC glitch or a board powered via 3V3 with no cell
  // attached (~120-150 mV on XIAO): ignore so a bench board does not trip.
  static constexpr uint16_t GLITCH_MV = 2500;

  static constexpr uint8_t CHANGED_RXGAIN = 0x01;
  static constexpr uint8_t CHANGED_RXPS   = 0x02;

  struct Stage {
    uint16_t low_mv = 0;
    uint16_t high_mv = 0;
    bool active = false;
    uint8_t count = 0;

    bool enabled() const { return low_mv != 0; }

    bool step(uint16_t batt_mv, bool external_power) {
      if (!enabled() || external_power) {
        count = 0;
        if (active) {
          active = false;
          return true;
        }
        return false;
      }
      if (batt_mv < GLITCH_MV) return false;   // ADC glitch: ignore, keep count
      if (!active) {
        if (batt_mv < low_mv) {
          if (++count >= SAMPLES) {
            active = true;
            count = 0;
            return true;
          }
        } else {
          count = 0;
        }
      } else {
        if (batt_mv >= high_mv) {
          if (++count >= SAMPLES) {
            active = false;
            count = 0;
            return true;
          }
        } else {
          count = 0;
        }
      }
      return false;
    }

    bool set(uint16_t lo, uint16_t hi) {
      low_mv = lo;
      high_mv = hi;
      count = 0;
      if (lo == 0 && active) {
        active = false;
        return true;
      }
      return false;
    }
  };

  void begin(uint32_t now, uint16_t rxgain_low, uint16_t rxgain_high,
             uint16_t rxps_low, uint16_t rxps_high) {
    _rxgain = Stage{};
    _rxps = Stage{};
    _last_check = now;
    if (!validate(rxgain_low, rxgain_high)) {
      _rxgain.low_mv = rxgain_low;
      _rxgain.high_mv = rxgain_high;
    }
    if (!validate(rxps_low, rxps_high)) {
      _rxps.low_mv = rxps_low;
      _rxps.high_mv = rxps_high;
    }
  }

  bool due(uint32_t now) const { return (uint32_t)(now - _last_check) >= CHECK_MS; }

  uint8_t poll(uint32_t now, uint16_t batt_mv, bool external_power) {
    if (!due(now)) return 0;
    _last_check = now;
    return step(batt_mv, external_power);
  }

  static uint16_t defaultHigh(uint16_t low_mv) {
    if (low_mv == 0) return 0;
    uint32_t h = (uint32_t)low_mv + DEFAULT_HYST_MV;
    return (h > MAX_MV) ? MAX_MV : (uint16_t)h;
  }

  // NULL if the pair is acceptable, else the reason (for the CLI reply).
  static const char* validate(uint16_t low_mv, uint16_t high_mv) {
    if (low_mv == 0 && high_mv == 0) return 0;
    if (low_mv == 0 || high_mv == 0) return "both low and high thresholds are required";
    if (low_mv < MIN_MV || low_mv > MAX_MV) return "low threshold out of range";
    if (high_mv < MIN_MV || high_mv > MAX_MV) return "high threshold out of range";
    if (high_mv < low_mv + MIN_HYST_MV) return "high must be at least 50 mV above low";
    return 0;
  }

  // Returns CHANGED_RXGAIN if the stage was active and got disabled.
  uint8_t setRxgain(uint16_t low_mv, uint16_t high_mv) {
    if (validate(low_mv, high_mv)) return 0;
    return _rxgain.set(low_mv, high_mv) ? CHANGED_RXGAIN : 0;
  }

  // Returns CHANGED_RXPS if the stage was active and got disabled.
  uint8_t setRxps(uint16_t low_mv, uint16_t high_mv) {
    if (validate(low_mv, high_mv)) return 0;
    return _rxps.set(low_mv, high_mv) ? CHANGED_RXPS : 0;
  }

  // Feed one battery reading (called at LowVoltageGuard::CHECK_MS cadence).
  // Returns bitmask of CHANGED_RXGAIN | CHANGED_RXPS.
  uint8_t step(uint16_t batt_mv, bool external_power) {
    uint8_t changed = 0;
    if (_rxgain.step(batt_mv, external_power)) changed |= CHANGED_RXGAIN;
    if (_rxps.step(batt_mv, external_power))   changed |= CHANGED_RXPS;
    return changed;
  }

  uint16_t rxgainLow() const { return _rxgain.low_mv; }
  uint16_t rxgainHigh() const { return _rxgain.high_mv; }
  bool rxgainActive() const { return _rxgain.active; }
  uint8_t rxgainCount() const { return _rxgain.count; }

  uint16_t rxpsLow() const { return _rxps.low_mv; }
  uint16_t rxpsHigh() const { return _rxps.high_mv; }
  bool rxpsActive() const { return _rxps.active; }
  uint8_t rxpsCount() const { return _rxps.count; }

private:
  Stage _rxgain;
  Stage _rxps;
  uint32_t _last_check = 0;
};
