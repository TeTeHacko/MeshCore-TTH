#pragma once

// The "variant" of a node role running on the host (see NodeHost.h).
#include <Mesh.h>
#include <helpers/ArduinoHelpers.h>
#include <helpers/KeyValueStore.h>
#include <helpers/SensorManager.h>
#include <helpers/radiolib/RadioLibWrappers.h>

class HostBoard : public mesh::MainBoard {
public:
  uint8_t getStartupReason() const override { return BD_STARTUP_NORMAL; }
  uint16_t getBattMilliVolts() override { return 3800; }
  const char* getManufacturerName() const override { return "host"; }
  void reboot() override {}
  void attachDynamicPrefs(KeyValueStore*) {}
};

class HostRadio : public RadioLibWrapper {
public:
  using RadioLibWrapper::RadioLibWrapper;
  bool isReceivingPacket() override { return false; }
  void setParams(float, float, uint8_t, uint8_t) override {}
  float getCurrentRSSI() override { return -110; }
};

inline PhysicalLayer radio;
inline HostBoard board;
inline HostRadio radio_driver(radio, board);
inline VolatileRTCClock rtc_clock;
inline SensorManager sensors;
