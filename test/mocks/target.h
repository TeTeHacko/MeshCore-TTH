#pragma once
#include <stdint.h>
// The variant's radio, as far as CommonRadioPrefs needs it.
struct MockRadioDriver {
  bool getRxBoostedGainMode() const { return false; }
  bool setRxBoostedGainMode(bool) { return true; }
  void setTxPower(int8_t) { }
};
inline MockRadioDriver radio_driver;
