#pragma once

// Just enough of a companion's board, radio and sensors for
// examples/companion_radio/MyMesh.cpp to be compiled and run on the host.

#include <strings.h>

#include <Arduino.h>
#include <Mesh.h>
#include <helpers/SensorManager.h>

struct TestBoard {
  int reboots = 0;
  int power_offs = 0;

  void reboot() { reboots++; }
  void powerOff() { power_offs++; }
  uint16_t getBattMilliVolts() { return 4000; }
  float getMCUTemperature() { return 20.0f; }
  const char* getManufacturerName() const { return "test"; }
  bool setAdcMultiplier(float) { return false; }
  float getAdcMultiplier() const { return 0.0f; }
  template <class T> void attachDynamicPrefs(T*) { }
  bool handleCommand(const char*, uint32_t, char*) { return false; }
};

struct TestRadioDriver {
  void setParams(float, float, uint8_t, uint8_t) { }
  void setTxPower(int8_t) { }
  bool setRxBoostedGainMode(bool) { return false; }
  bool getRxBoostedGainMode() const { return false; }
  float getLastRSSI() const { return -80.0f; }
  float getLastSNR() const { return 5.0f; }
  uint32_t getPacketsRecv() const { return 0; }
  uint32_t getPacketsSent() const { return 0; }
  uint32_t getPacketsRecvErrors() const { return 0; }
};

struct TestSerial : public Stream {
  template <class... A> void print(A...) { }
  template <class... A> void println(A...) { }
  template <class... A> void printf(A...) { }
};

extern TestBoard board;
extern TestRadioDriver radio_driver;
extern SensorManager sensors;
extern TestSerial Serial;

mesh::LocalIdentity radio_new_identity();
