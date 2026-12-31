#pragma once

#include "BaseSerialInterface.h"

#ifndef MAX_INTERFACES
  // ble, usb, wifi, ethernet
  #define MAX_INTERFACES 4
#endif

enum class InterfaceType : uint8_t {
  NONE,
  Bluetooth,
  USB,
  WiFi,
  Ethernet,
  HardwareSerial
};

class MultiSerialInterface : public BaseSerialInterface {
private:

  struct RegisteredInterface {
    InterfaceType type = InterfaceType::NONE;
    BaseSerialInterface* instance = nullptr;
  };

  bool _enabled = false;
  RegisteredInterface _interfaces[MAX_INTERFACES] = {};
  int _last_rx = -1;   // CUSTOM (TeTeHacko): slot of the most recent frame's transport

public:
  bool addInterface(InterfaceType type, BaseSerialInterface* iface) {
    // make sure an interface was provided
    if(iface == nullptr){
      return false;
    }

    // put it in the first free slot
    for(int i = 0; i < MAX_INTERFACES; i++){
      if(_interfaces[i].instance == nullptr){
        _interfaces[i].instance = iface;
        _interfaces[i].type = type;
        return true;
      }
    }

    // no free slots available
    return false;
  }

  bool removeInterface(BaseSerialInterface* iface) {
    // make sure an interface was provided
    if(iface == nullptr){
      return false;
    }

    // find and remove interface
    for(int i = 0; i < MAX_INTERFACES; i++){
      if(_interfaces[i].instance == iface){
        _interfaces[i] = {};
        if (_last_rx == i) _last_rx = -1;
        return true;
      }
    }

    // interface not found
    return false;
  }

  void enableBluetooth() {
    for(auto iface : _interfaces){
      if(iface.instance && iface.type == InterfaceType::Bluetooth){
        iface.instance->enable();
      }
    }
  }

  void disableBluetooth() {
    for(auto iface : _interfaces){
      if(iface.instance && iface.type == InterfaceType::Bluetooth){
        iface.instance->disable();
      }
    }
  }

  bool isBluetoothEnabled() {
    for(auto iface : _interfaces){
      if(iface.instance && iface.type == InterfaceType::Bluetooth){
        return iface.instance->isEnabled();
      }
    }
    return false; 
  }

  // enable all interfaces
  void enable() override {
    _enabled = true;
    for(auto iface : _interfaces){
      if(iface.instance){
        iface.instance->enable();
      }
    }
  }

  // disable all interfaces
  void disable() override {
    _enabled = false;
    for(auto iface : _interfaces){
      if(iface.instance){
        iface.instance->disable();
      }
    }
  }

  bool isEnabled() const override { 
    return _enabled; 
  }

  bool isConnected() const override {
    // not connected when disabled
    if(!_enabled){
      return false;
    }
    
    // check if any interface is connected
    for(auto iface : _interfaces){
      if(iface.instance && iface.instance->isConnected()) {
        return true;
      }
    }

    // nothing connected
    return false;
  }

  // loop all interfaces
  void loop() override {
    for(auto iface : _interfaces){
      if(iface.instance){
        iface.instance->loop();
      }
    }
  }

  bool isWriteBusy() const override {
    // not busy when disabled
    if(!_enabled){
      return false;
    }

    // check if any interface is busy
    for(auto iface : _interfaces){
      if(iface.instance && iface.instance->isEnabled() && iface.instance->isWriteBusy()){
        return true;
      }
    }

    // nothing busy
    return false;
  }

  size_t writeFrame(const uint8_t src[], size_t len) override {
    // don't write when disabled or nothing provided
    if(!_enabled || len == 0){
      return 0;
    }

    // write frame to all enabled interfaces
    bool allSuccessful = true;
    for(auto iface : _interfaces){
      if(iface.instance && iface.instance->isEnabled()){
        if(iface.instance->writeFrame(src, len) != len){
          allSuccessful = false;
        }
      }
    }

    // report success if all writes completed successfully
    return allSuccessful ? len : 0; 
  }

  size_t checkRecvFrame(uint8_t dest[]) override {
    // don't read when disabled
    if(!_enabled){
      return 0;
    }

    // try to read a frame from any enabled interface
    for(int i = 0; i < MAX_INTERFACES; i++){
      auto& iface = _interfaces[i];
      if(iface.instance && iface.instance->isEnabled()){
        size_t frameSize = iface.instance->checkRecvFrame(dest);
        if(frameSize > 0){
          _last_rx = i;
          return frameSize; 
        }
      }
    }

    // no frame received
    return 0;
  }

  // CUSTOM (TeTeHacko): only a frame that came over (MITM-paired) Bluetooth is
  // authenticated. USB, a hardware UART, WiFi and Ethernet carry no pairing, so
  // the companion's key-export / PIN gates (89eb71ab) refuse them. Without this
  // override the base class answered `true` for everything: the gates written
  // for SerialDualInterface (since removed) went dead when the v1.17 merge replaced it with
  // this class, and USB could export the key and read or set the BLE PIN.
  // A build with no Bluetooth (USB-only companion) has nothing to pair over, so
  // its one transport stays trusted, as BaseSerialInterface defines it.
  bool isConnectionSecure() const override {
    bool has_ble = false;
    for (const auto& iface : _interfaces) {
      if (iface.instance && iface.type == InterfaceType::Bluetooth) has_ble = true;
    }
    if (!has_ble) return true;
    if (_last_rx < 0) return false;
    const auto& iface = _interfaces[_last_rx];
    return iface.instance && iface.type == InterfaceType::Bluetooth && iface.instance->isConnectionSecure();
  }

#if defined(FW_OTA) && defined(ESP32_PLATFORM)
  bool firmwareLink() const {
    if (_last_rx < 0) return false;
    const auto& iface = _interfaces[_last_rx];
    return iface.instance && (iface.type == InterfaceType::USB ||
        (iface.type == InterfaceType::Bluetooth && iface.instance->isConnected() && isConnectionSecure()));
  }
#endif

  size_t writeReplyFrame(const uint8_t src[], size_t len) override {
    if (!_enabled || len == 0 || _last_rx < 0) return 0;
    auto* iface = _interfaces[_last_rx].instance;
    if (!iface || !iface->isEnabled()) return 0;
    return iface->writeFrame(src, len);
  }

};
