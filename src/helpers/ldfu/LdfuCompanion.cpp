// SPDX-License-Identifier: MIT
// See LdfuCompanion.h and docs/ldfu-companion.md.
#include "LdfuCompanion.h"

#include <Arduino.h>

#define TAKEOVER_WAIT_MS  10000   // for a mesh transmission in flight to finish
#define HOST_SILENT_MS    60000   // no command at all while the image is not all here

static uint32_t rd32(const uint8_t* p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static void wr32(uint8_t* p, uint32_t v) {
  p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}
static void wr16(uint8_t* p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }

void LdfuCompanion::writeStatus(uint8_t code, uint8_t sub, uint8_t result, uint8_t* out) {
  ldfu::Progress p = _sender.progress(millis());
  out[0] = code;
  out[1] = sub;
  out[2] = result;
  out[3] = _sender.state();
  out[4] = _sender.reason();
  out[5] = _sender.nodeStatus();
  wr32(&out[6], _sender.have());
  wr32(&out[10], _sender.limit());
  wr16(&out[14], p.base);
  wr16(&out[16], p.total);
  out[18] = (uint8_t)p.rssi;
  out[19] = (uint8_t)p.rrssi;
  wr16(&out[20], p.board);
  wr32(&out[22], p.bl_version);
  out[26] = p.beacon_flags;
  wr32(&out[27], p.tx_frames);
  wr32(&out[31], p.data_frames);
  wr32(&out[35], p.tx_airtime_ms);
  wr32(&out[39], p.elapsed_ms);
  wr16(&out[43], p.acks);
  wr16(&out[45], p.timeouts);
}

void LdfuCompanion::reply(BaseSerialInterface& serial, uint8_t sub, uint8_t result) {
  uint8_t out[LDFU_STATUS_LEN];
  writeStatus(RESP_CODE_LDFU, sub, result, out);
  serial.writeReplyFrame(out, sizeof(out));
}

// [0]=CMD_LDFU [1]=BEGIN [2]=flags (0) [3]=freq Hz (0 = default) [7]=node id
// [11]=token (8) [19]=image size [23]=CRC32 [27]=SHA-256 (32) [59]=n [60]=init packet
uint8_t LdfuCompanion::begin(const uint8_t* frame, size_t len) {
  if (_sender.active() || _owns_radio) return LDFU_RESULT_BUSY;
  if (len < 60 || frame[59] > ldfu::INIT_MAX || len != 60u + frame[59] || frame[2] != 0) return LDFU_RESULT_BAD_ARG;

  uint32_t freq = rd32(&frame[3]);
  if (freq == 0) freq = ldfu::DEFAULT_FREQ_HZ;
  if (!ldfu::SX1262Radio::validFreq(freq)) return LDFU_RESULT_BAD_ARG;

  ldfu::Params p;
  memset(&p, 0, sizeof(p));
  p.target = rd32(&frame[7]);
  memcpy(p.token, &frame[11], ldfu::TOKEN_LEN);
  p.size = rd32(&frame[19]);
  p.crc32 = rd32(&frame[23]);
  memcpy(p.sha256, &frame[27], ldfu::SHA_LEN);
  p.init_len = frame[59];
  memcpy(p.init, &frame[60], p.init_len);

  bool good = _sender.begin(&_radio, p, millis());
  memset(p.token, 0, sizeof(p.token));
  if (!good) return LDFU_RESULT_BAD_ARG;
  _freq = freq;
  _size = p.size;
  _t_begin = millis();
  return LDFU_RESULT_OK;
}

void LdfuCompanion::handleCommand(const uint8_t* frame, size_t len, BaseSerialInterface& serial) {
  uint8_t sub = len >= 2 ? frame[1] : 0;
  uint8_t result = LDFU_RESULT_OK;

  if (sub == LDFU_SUB_STATUS) {
    _last_host = millis();
  } else if (!serial.isConnectionSecure()) {
    result = LDFU_RESULT_NOT_SECURE;   // as for the other sensitive commands
  } else {
    _last_host = millis();
    if (sub == LDFU_SUB_BEGIN) {
      result = begin(frame, len);
    } else if (sub == LDFU_SUB_DATA && len > 6) {
      if (!_sender.active()) result = LDFU_RESULT_NOT_ACTIVE;
      else if (_sender.feed(rd32(&frame[2]), &frame[6], len - 6) < 0) result = LDFU_RESULT_OFFSET;
    } else if (sub == LDFU_SUB_CANCEL) {
      if (!_sender.active()) result = LDFU_RESULT_NOT_ACTIVE;
      else _sender.cancel();
    } else {
      result = LDFU_RESULT_BAD_ARG;
    }
  }
  reply(serial, sub, result);
}

bool LdfuCompanion::loop(BaseSerialInterface& serial, bool mesh_idle, int8_t tx_power_dbm) {
  uint32_t now = millis();

  if (_sender.active()) {
    if (!_owns_radio) {
      if (!mesh_idle && now - _t_begin < TAKEOVER_WAIT_MS) return false;
      _owns_radio = true;
      if (!_radio.enter(_freq, tx_power_dbm)) _sender.stop(ldfu::RADIO_ERROR);
    }
    if (_sender.have() < _size && millis() - _last_host > HOST_SILENT_MS) _sender.stop(ldfu::HOST_TIMEOUT);
    _sender.loop(millis());
  }

  if (_owns_radio && !_sender.active()) {
    _radio.leave();
    _owns_radio = false;
    _restore = true;
  }
  if (_sender.takeUpdate()) {
    uint8_t out[LDFU_STATUS_LEN];
    writeStatus(PUSH_CODE_LDFU, 0, LDFU_RESULT_OK, out);
    serial.writeFrame(out, sizeof(out));
  }
  return _owns_radio;
}
