#pragma once

#include <Arduino.h>
#include <helpers/ESP32Board.h>

class XiaoS3Board : public ESP32Board {
public:
  XiaoS3Board() { }

#ifdef FW_OTA
  // Native HWCDC, not a UART whose bool conversion is always true.
  bool isExternalPowered() override { return Serial; }
#endif

  const char* getManufacturerName() const override {
    return "Xiao S3";
  }
};
