#pragma once
// CUSTOM (TeTeHacko): argument parsing for the `set pwr.*` commands of
// NodeMaintenance (#49). Pure functions, no Arduino: tested on the host
// (test/test_pwr_args).
//
// Stricter than cli_args::parseInt on purpose: a battery threshold is digits
// and nothing else -- no sign, no white space inside, no trailing text. A
// threshold that atoi() turned into 0 switched a protection OFF ("abc"), and
// one past 65535 wrapped in a uint16_t into a valid-looking value (69000 ->
// 3464 mV). Range checks stay with the owners (LowVoltageGuard::validate,
// BatteryPowerSave::validate).

#include <stdint.h>
#include <string.h>

#include "BatteryPowerSave.h"

namespace pwr_args {

// Digits only, value 0..65535.
inline bool parseU16(const char* s, uint16_t* out) {
  if (!s || *s == 0) return false;
  uint32_t val = 0;
  while (*s) {
    if (*s < '0' || *s > '9') return false;
    val = val * 10u + (uint32_t)(*s - '0');
    if (val > 65535u) return false;
    s++;
  }
  *out = (uint16_t)val;
  return true;
}

// `set pwr.bootlock|pwr.cutoff <mV|off>`: "off" is 0, otherwise parseU16.
inline bool parseGuardMv(const char* s, uint16_t* out) {
  if (s && strcmp(s, "off") == 0) {
    *out = 0;
    return true;
  }
  return parseU16(s, out);
}

// `set pwr.rxgain|pwr.rxps <low_mv> [high_mv] | off`. "off"/"0" = both 0; a
// single value takes the default hysteresis for the high one. Leading spaces
// and spaces between the two values are allowed, nothing else.
inline bool parseSavePair(const char* arg, uint16_t* lo, uint16_t* hi) {
  if (!arg) return false;
  while (*arg == ' ') arg++;
  if (strcmp(arg, "off") == 0 || strcmp(arg, "0") == 0) {
    *lo = 0;
    *hi = 0;
    return true;
  }
  const char* sp = strchr(arg, ' ');
  if (!sp) {
    if (!parseU16(arg, lo) || *lo == 0) return false;
    *hi = BatteryPowerSave::defaultHigh(*lo);
    return true;
  }
  char first[12];
  size_t len = (size_t)(sp - arg);
  if (len == 0 || len >= sizeof(first)) return false;
  memcpy(first, arg, len);
  first[len] = 0;
  while (*sp == ' ') sp++;
  return parseU16(first, lo) && parseU16(sp, hi);
}

// Which adaptive stages a manual radio command could undo, as
// BatteryPowerSave::CHANGED_* bits. `set radio.rxgain on` while the battery
// stage holds boosted gain off would otherwise switch it back on until the
// battery recovers and drops again (an inventory re-run does exactly that);
// NodeMaintenance re-applies an active stage after such a command. The pref
// itself is saved as usual: it is what the stage restores when the battery
// is back above its high threshold.
inline uint8_t touchesAdaptive(const char* command) {
  if (!command) return 0;
  if (strncmp(command, "set radio.rxgain ", 17) == 0) return BatteryPowerSave::CHANGED_RXGAIN;
  if (strncmp(command, "set radio.rxps ", 15) == 0) return BatteryPowerSave::CHANGED_RXPS;
  return 0;
}

}  // namespace pwr_args
