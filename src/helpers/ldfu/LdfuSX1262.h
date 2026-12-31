// SPDX-License-Identifier: MIT
// The companion's SX1262 in GFSK mode with the LDFU link parameters.
// Parameters and set-up order as in the LDFU updater 1.2.2, src/radio.cpp
// (https://github.com/mesh-cz/ldfu-updater, MIT License,
// Copyright (c) 2026 MeshCore Czech (mesh-cz)).
#pragma once

#include "LdfuSender.h"

namespace ldfu {

class SX1262Radio : public Radio {
public:
  static bool validFreq(uint32_t hz);

  // Takes the radio over: a chip reset and GFSK. leave() only quiets it, the
  // caller then sets LoRa up again (radio_init() and the node's settings).
  bool enter(uint32_t freq_hz, int8_t power_dbm);
  void leave();

  bool send(const uint8_t* frame, size_t len) override;
  bool sendDone() override;
  void sendAbort() override;
  int receive(uint8_t* buf, size_t cap, int8_t* rssi) override;
  int channelRssi() override;
  uint32_t random(uint32_t min, uint32_t max) override;
  void hmac(const uint8_t key[TOKEN_LEN], const uint8_t* msg, size_t len, uint8_t out[MAC_LEN]) override;

private:
  void listen();          // a frame is on air: finish it and receive
  bool _sent = false;     // already done inside send()
  uint32_t _quiet_at = 0; // end of the last frame on air, either way
};

}  // namespace ldfu
