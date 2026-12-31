#if defined(FW_OTA) && defined(ESP32_PLATFORM)
#include "FwUpdate.h"

// docs/companion-fw-update.md. FW_STATUS and the command replies are snapshots
// on the mesh task. A lost ACK never advances the receiver a second time.
namespace {
enum Result : uint8_t {
  FW_OK, FW_BUSY, ARG, STATE, AUTH, OFFSET, SPACE, SIGNATURE, TARGET, BASE, OLDER,
  MANIFEST, HASH, IMAGE, BATTERY, STORAGE
};
enum Op : uint8_t { INFO, BEGIN, DATA, FW_STATUS, FW_CANCEL, VERIFY, APPLY };
}

uint8_t FwUpdate::reason() const {
  if (_state == READY && *_apply_err) return BATTERY;
  if (_state != FAILED) return FW_OK;
  if (!strcmp(_err, "bad signature")) return SIGNATURE;
  if (!strcmp(_err, "wrong target")) return TARGET;
  if (!strncmp(_err, "wrong base", 10)) return BASE;
  if (!strcmp(_err, "image too big")) return SPACE;
  if (!strcmp(_err, "blob hash") || !strcmp(_err, "package hash")) return HASH;
  if (!strcmp(_err, "boot selection")) return STORAGE;
  return _manifest_ok ? IMAGE : MANIFEST;
}

uint32_t FwUpdate::limit() const {
  if (_state != RECEIVING || _job != JOB_NONE) return _haveBytes;
  return min(_haveBytes + 160u, _manifest_ok ? _total : (uint32_t)FW_OTA_MANIFEST_SIZE);
}

int FwUpdate::companion(const uint8_t *frame, size_t len, uint8_t *out, bool trusted) {
  uint8_t op = len >= 2 ? frame[1] : 0xff;
  memset(out, 0, 144);
  out[0] = 0x71;
  out[1] = op;
  out[5] = 1;
  if (!trusted) {
    out[2] = AUTH;
    return 32;
  }

  char line[180];
  uint8_t result = FW_OK;
  const bool pending = FwEsp32::pending();
  if (pending) {
    result = FW_BUSY;
  } else if (op == INFO || op == FW_STATUS) {
    if (len != 2) result = ARG;
    else if (!FwEsp32::available()) result = STORAGE;
  } else if (_writing || _apply_at) {
    result = FW_BUSY;
  } else if (op == BEGIN && len == 14) {
    uint32_t total;
    memcpy(&total, frame + 2, 4);
    if (_state != IDLE) {
      if (_total != total || memcmp(_id, frame + 6, 8)) result = STATE;
    } else if (total <= FW_OTA_MANIFEST_SIZE) result = ARG;
    else if (total > FwEsp32::CAPACITY) result = SPACE;
    else {
      char arg[16];
      sprintf(arg, "%lu", (unsigned long)total);
      cmdBegin(0, arg, line);
      if (_state != RECEIVING) result = STORAGE;
      else {
        _companion = true;
        memcpy(_id, frame + 6, 8);
      }
    }
  } else if (op == DATA && len > 6 && len <= 166) {
    uint32_t off;
    memcpy(&off, frame + 2, 4);
    uint32_t n = len - 6;
    if (_state != RECEIVING) result = STATE;
    else if (off > _haveBytes || off % FW_OTA_UNIT || n > _total - off ||
             (n % FW_OTA_UNIT && off + n != _total)) result = OFFSET;
    else if (off < _haveBytes) {
      if (off + n > _haveBytes || memcmp(FwEsp32::stage + off, frame + 6, n)) result = OFFSET;
    } else if (_job != JOB_NONE) result = FW_BUSY;
    else if (off + n > limit() || writeAt(off, frame + 6, n)) result = OFFSET;
    else _haveBytes += n;
  } else if (op == FW_CANCEL && len == 2) {
    handleCommand(0, "fw abort", line);
    _total = _haveBytes = 0;
    memset(_id, 0, sizeof(_id));
  } else if (op == VERIFY && len == 2) {
    if (_job != JOB_NONE) result = FW_BUSY;
    else if (_state != RECEIVING || _haveBytes != _total) result = STATE;
    else cmdVerify(line);
  } else if (op == APPLY && len == 3 && frame[2] <= 3) {
    bool downgrade = frame[2] & 1;
    bool external = frame[2] & 2;
    if (_state != READY || !_companion || (external && reason() != BATTERY)) result = STATE;
    else if (_older && !downgrade) result = OLDER;
    else {
      // Only a trusted link can acknowledge independent power, and only
      // after this verified package has failed the normal voltage gate.
      cmdApply(0, external ? (downgrade ? "force downgrade" : "force") :
                             (downgrade ? "downgrade" : ""), line);
      if (!_apply_at) {
        strcpy(_apply_err, "battery");
        result = BATTERY;
      }
    }
  } else result = ARG;

  out[2] = result;
  out[3] = pending ? 7 : _apply_at ? 6 : _job == JOB_VERIFY ? 5 : _job == JOB_MANIFEST ? 4 : (uint8_t)_state;
  out[4] = reason();
  uint32_t end = limit();
  uint16_t mv = _board.getBattMilliVolts();
  uint32_t capacity = FwEsp32::available() ? FwEsp32::CAPACITY : 0;
  memcpy(out + 6, &_haveBytes, 4);
  memcpy(out + 10, &end, 4);
  memcpy(out + 14, &_total, 4);
  memcpy(out + 18, _id, 8);
  memcpy(out + 26, &mv, 2);
  memcpy(out + 28, &capacity, 4);
  if (op != INFO) return 32;
  uint32_t epoch = FIRMWARE_BUILD_EPOCH;
  memcpy(out + 32, &epoch, 4);
  memcpy(out + 36, baseSha(), 32);
  strncpy((char *)out + 68, FW_OTA_TARGET, 47);
  strncpy((char *)out + 116, FIRMWARE_VERSION, 19);
  memcpy(out + 136, &FwEsp32::size, 4);
  out[140] = capacity ? 31 : 0;
  return 144;
}
#endif
