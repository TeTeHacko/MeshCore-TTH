// SPDX-License-Identifier: MIT
// See LdfuSX1262.h.
// Parameters and set-up order from the LDFU updater 1.2.2, src/radio.cpp
// (MIT License, Copyright (c) 2026 MeshCore Czech (mesh-cz)).
#include "LdfuSX1262.h"

#include <Arduino.h>
#include <SHA256.h>
#include <target.h>

#ifndef USE_SX1262
  #error "WITH_LDFU_SENDER needs an SX1262"
#endif

extern RADIO_CLASS radio;   // variants/<board>/target.cpp

// The node needs a moment between frames: to read one out, and to receive again
// after its answer (it answers >= 5 ms after our frame for the same reason). The
// updater gets this from its TCXO starting before every frame; ours stays on.
#define FRAME_GAP_MS  8

#ifndef SX126X_DIO3_TCXO_VOLTAGE
  #define SX126X_DIO3_TCXO_VOLTAGE 1.6f
#endif

namespace ldfu {

static volatile bool s_irq;

static void onDio1() {
  s_irq = true;
}

static bool ok(int16_t st) {
  return st == RADIOLIB_ERR_NONE;
}

bool SX1262Radio::validFreq(uint32_t hz) {   // the bands the bootloader accepts
  return (hz >= 430000000u && hz <= 440000000u) || (hz >= 863000000u && hz <= 870000000u) ||
         (hz >= 902000000u && hz <= 928000000u);
}

bool SX1262Radio::enter(uint32_t freq_hz, int8_t power_dbm) {
  // 50 kbps, deviation 12.5 kHz, RX bandwidth 117.3 kHz, 32 bit preamble
  if (!ok(radio.beginFSK(freq_hz / 1e6f, 50.0f, 12.5f, 117.3f, power_dbm, 32, SX126X_DIO3_TCXO_VOLTAGE, false))) {
    return false;
  }
  // sync "LD", BT 0.5, CRC16 CCITT not inverted, whitening seed 0x0100
  uint8_t sync[2] = { 0x4C, 0x44 };
  bool good = ok(radio.setSyncWord(sync, 2)) &&
              ok(radio.setDataShaping(RADIOLIB_SHAPING_0_5)) &&
              ok(radio.setCRC(2, 0x1D0F, 0x1021, false)) &&
              ok(radio.setWhitening(true, 0x0100)) &&
              ok(radio.setDio2AsRfSwitch(true)) &&
              ok(radio.setCurrentLimit(140)) &&
              ok(radio.setRxBoostedGainMode(true));
#ifdef SX126X_RXEN
  radio.setRfSwitchPins(SX126X_RXEN, RADIOLIB_NC);
#endif
  // The TCXO stays on for the session: the node answers within a few
  // milliseconds, too soon for a receiver that starts from STDBY_RC.
  if (!good || !ok(radio.setStandbyXOSC(true))) return false;

  radio.setPacketReceivedAction(onDio1);
  s_irq = false;
  return ok(radio.startReceive());
}

void SX1262Radio::leave() {
  radio.setStandbyXOSC(false);   // kept by the driver object, not only the chip
  radio.standby();
  radio.clearPacketReceivedAction();
  s_irq = false;
}

bool SX1262Radio::send(const uint8_t* frame, size_t len) {
  while (millis() - _quiet_at < FRAME_GAP_MS) yield();
  radio.standby();
  s_irq = false;
  _sent = false;
  board.onBeforeTransmit();
  if (!ok(radio.startTransmit((uint8_t*)frame, len))) {
    sendAbort();
    return false;
  }
  // All frames but plain DATA are answered at once: wait here (< 45 ms on air)
  // and turn round, instead of leaving that to the next pass of loop().
  if (frame[0] != T_DATA) {
    uint32_t t0 = millis();
    while (!s_irq && millis() - t0 < 100) yield();
    if (s_irq) {
      listen();
      _sent = true;
    }
  }
  return true;
}

void SX1262Radio::listen() {
  _quiet_at = millis();
  s_irq = false;
  radio.finishTransmit();
  board.onAfterTransmit();
  radio.startReceive();
}

bool SX1262Radio::sendDone() {
  if (_sent) {
    _sent = false;
    return true;
  }
  if (!s_irq) return false;
  listen();
  return true;
}

void SX1262Radio::sendAbort() {
  _sent = false;
  radio.standby();
  board.onAfterTransmit();
  s_irq = false;
  radio.startReceive();
}

int SX1262Radio::receive(uint8_t* buf, size_t cap, int8_t* rssi) {
  if (!s_irq) return 0;
  s_irq = false;
  _quiet_at = millis();
  size_t len = radio.getPacketLength();
  int16_t st = RADIOLIB_ERR_UNKNOWN;
  if (len > 0 && len <= cap) st = radio.readData(buf, len);
  if (rssi) *rssi = (int8_t)radio.getRSSI(true);
  radio.startReceive();
  return ok(st) ? (int)len : 0;
}

int SX1262Radio::channelRssi() {
  return (int)radio.getRSSI(false);
}

uint32_t SX1262Radio::random(uint32_t min, uint32_t max) {
  return ::random(min, max);
}

void SX1262Radio::hmac(const uint8_t key[TOKEN_LEN], const uint8_t* msg, size_t len, uint8_t out[MAC_LEN]) {
  SHA256 sha;
  sha.resetHMAC(key, TOKEN_LEN);
  sha.update(msg, len);
  sha.finalizeHMAC(key, TOKEN_LEN, out, MAC_LEN);
}

}  // namespace ldfu
