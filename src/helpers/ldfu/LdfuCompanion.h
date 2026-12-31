// SPDX-License-Identifier: MIT
// The companion protocol side of the LDFU sender (docs/ldfu-companion.md).
#pragma once

#include "../BaseSerialInterface.h"
#include "LdfuSX1262.h"
#include "LdfuSender.h"

// Far from the sequential upstream numbers (CMD 66, RESP 29, PUSH 0x90 and the
// open PRs after them) and from MeshCore-Solo's 0x7B-0x7E.
#define CMD_LDFU        0x70
#define RESP_CODE_LDFU  0x70
#define PUSH_CODE_LDFU  0xB0

#define LDFU_SUB_BEGIN   1
#define LDFU_SUB_DATA    2
#define LDFU_SUB_STATUS  3
#define LDFU_SUB_CANCEL  4

#define LDFU_RESULT_OK          0
#define LDFU_RESULT_BUSY        1
#define LDFU_RESULT_BAD_ARG     2
#define LDFU_RESULT_NOT_ACTIVE  3
#define LDFU_RESULT_NOT_SECURE  4
#define LDFU_RESULT_OFFSET      5   // DATA ahead of `have`: send again from there

#define LDFU_STATUS_LEN  43

class LdfuCompanion {
public:
  // a session is running: the radio is the sender's (or about to be)
  bool active() const { return _sender.active(); }

  void handleCommand(const uint8_t* frame, size_t len, BaseSerialInterface& serial);

  // Runs the session. Returns true while the radio is in GFSK mode and the mesh
  // must not touch it. `mesh_idle`: the mesh is not transmitting.
  bool loop(BaseSerialInterface& serial, bool mesh_idle, int8_t tx_power_dbm);

  // true once after a session: set the radio up for the mesh again
  bool takeRadioRestore() { bool r = _restore; _restore = false; return r; }

private:
  void writeStatus(uint8_t code, uint8_t sub, uint8_t result, uint8_t* out);
  void reply(BaseSerialInterface& serial, uint8_t sub, uint8_t result);
  uint8_t begin(const uint8_t* frame, size_t len);

  ldfu::Sender _sender;
  ldfu::SX1262Radio _radio;
  uint32_t _freq = 0, _size = 0;
  uint32_t _t_begin = 0, _last_host = 0;
  bool _owns_radio = false, _restore = false;
};
