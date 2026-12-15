#pragma once

#include <Arduino.h>

#define MAX_FRAME_SIZE  176   // +4 for transport codes (region scoping)

class BaseSerialInterface {
protected:
  BaseSerialInterface() { }

public:
  virtual void enable() = 0;
  virtual void disable() = 0;
  virtual bool isEnabled() const = 0;

  virtual bool isConnected() const = 0;
  virtual void loop() {};

  virtual bool isWriteBusy() const = 0;
  virtual size_t writeFrame(const uint8_t src[], size_t len) = 0;
  virtual size_t checkRecvFrame(uint8_t dest[]) = 0;

  // Whether the transport carrying the current / most-recent frame is
  // authenticated. A single-transport interface is trusted by definition
  // (physically-connected USB, or a MITM-paired BLE link), so the default is
  // true. Multi-transport wrappers (e.g. MultiSerialInterface) override this to
  // distinguish an unauthenticated local channel (USB) from a paired one, so
  // callers can gate sensitive commands (key export, PIN read/set).
  virtual bool isConnectionSecure() const { return true; }

  // CUSTOM (TeTeHacko): a reply that must go back only over the transport the
  // request came on -- the private key, the BLE PIN. writeFrame() of a
  // multi-transport wrapper sends to every enabled transport, so a key exported
  // over paired BLE also went out on USB. Single transports: the same thing.
  virtual size_t writeReplyFrame(const uint8_t src[], size_t len) { return writeFrame(src, len); }
};
