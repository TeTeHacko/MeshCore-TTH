// LDFU (https://github.com/mesh-cz/LDFU): radio (GFSK) firmware update of
// nRF52840 nodes through the LDFU bootloader and an LDFU updater (ESP32 + SX1262).
// `start ldfu ota [MHz] [token]` hands over to the bootloader: it fills a block in
// RAM the bootloader never initialises, writes the same request to the
// bootloader's settings page (a restart that turns into a power-on or brown-out
// reset clears RAM and GPREGRET, not the flash), sets GPREGRET to 0xA8 (radio DFU)
// and resets. The bootloader then beacons on that frequency and accepts an update
// only from an updater that knows the session token.
//
// Pure helpers (command, frequency, token, hand-over block, reply); the restart is
// in NRF52Board. Layout: PROTOCOL.md section 7 in the LDFU repository, the same
// block as src/ldfu/ldfu_params.h in ldfu-bootloader.
#pragma once

#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

#include "FwRollback.h"

namespace Ldfu {

static const uint32_t PARAMS_ADDR     = 0x20007F80u;   // bootloader NOINIT RAM
static const uint32_t PARAMS_MAGIC    = 0x5546444Cu;   // "LDFU"
static const uint32_t DEFAULT_FREQ_HZ = 869525000u;
static const uint8_t  GPREGRET_RADIO  = 0xA8;          // DFU_MAGIC_OTA_RESET
static const size_t   TOKEN_LEN       = 8;

struct Params {
  uint32_t magic;
  uint32_t freq_hz;             // 0 = bootloader default
  uint8_t  token[TOKEN_LEN];    // session token, shown to the admin
  uint32_t check;               // magic ^ freq_hz ^ token words ^ 0xA5A5A5A5
};

// Request slots (bootloader 1.0.0rc.9+, ldfu_params.h there): 32 slots of 32
// bytes in the bootloader settings page. The firmware writes the first free
// slot (all bytes 0xFF), magic last, and never erases the page; the bootloader
// takes the newest valid request at its next start and marks the slots taken.
static const uint32_t REQUEST_ADDR  = 0x000FF000u + 0xC00u;
static const uint32_t REQUEST_SLOT  = 32;            // bytes
static const uint32_t REQUEST_SLOTS = 32;
static const uint32_t REQUEST_MAGIC = 0x5152444Cu;   // "LDRQ"

struct Request {
  uint32_t magic;
  uint32_t freq_hz;
  uint8_t  token[TOKEN_LEN];
  uint32_t crc;                 // CRC32 of the fields above
};

// Text after "start ldfu ota" (may be empty), or nullptr for another command.
inline const char* commandArgs(const char* command) {
  static const char NAME[] = "start ldfu ota";
  const size_t n = sizeof(NAME) - 1;
  if (strncmp(command, NAME, n) != 0 || (command[n] != 0 && command[n] != ' ')) return nullptr;
  const char* args = command + n;
  while (*args == ' ') args++;
  return args;
}

// Bands the bootloader accepts (PROTOCOL.md section 1).
inline bool freqValid(uint32_t hz) {
  return (hz >= 430000000u && hz <= 440000000u) || (hz >= 863000000u && hz <= 870000000u) ||
         (hz >= 902000000u && hz <= 928000000u);
}

// "869.525" or "869,525" (MHz, at most 3 decimals) -> Hz; empty -> default.
inline bool parseFreq(const char* args, uint32_t* hz) {
  while (*args == ' ') args++;
  if (*args == 0) {
    *hz = DEFAULT_FREQ_HZ;
    return true;
  }
  uint32_t mhz = 0, khz = 0;
  int int_digits = 0, frac_digits = 0;
  const char* p = args;
  for (; *p >= '0' && *p <= '9'; p++) {
    if (++int_digits > 4) return false;
    mhz = mhz * 10 + (uint32_t)(*p - '0');
  }
  if (int_digits == 0) return false;
  if (*p == '.' || *p == ',') {
    for (p++; *p >= '0' && *p <= '9'; p++) {
      if (++frac_digits > 3) return false;
      khz = khz * 10 + (uint32_t)(*p - '0');
    }
    if (frac_digits == 0) return false;
  }
  while (*p == ' ') p++;
  if (*p != 0) return false;
  for (int i = frac_digits; i < 3; i++) khz *= 10;
  const uint32_t value = mhz * 1000000u + khz * 1000u;
  if (!freqValid(value)) return false;
  *hz = value;
  return true;
}

inline int hexDigit(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

enum ArgsResult { ARGS_OK, ARGS_BAD_FREQ, ARGS_BAD_TOKEN };

// Arguments of `start ldfu ota`: [MHz] [token], in any order, each at most
// once. The token is the admin's own (16 hex digits, not all zero): with it a
// reply lost on the way does not matter. A word with a letter or of 16
// characters is taken for a token, any other for the frequency. Without a
// token *has_token is false and the caller makes a random one. hz and token
// change only when the result is ARGS_OK.
inline ArgsResult parseArgs(const char* args, uint32_t* hz, uint8_t token[TOKEN_LEN], bool* has_token) {
  bool has_freq = false, has_tok = false;
  uint32_t freq = DEFAULT_FREQ_HZ;
  uint8_t tok[TOKEN_LEN];
  for (const char* p = args;;) {
    while (*p == ' ') p++;
    if (*p == 0) break;
    const char* end = p;
    bool letter = false;
    while (*end != 0 && *end != ' ') {
      if ((*end >= 'a' && *end <= 'z') || (*end >= 'A' && *end <= 'Z')) letter = true;
      end++;
    }
    const size_t len = (size_t)(end - p);
    if (letter || len == 2 * TOKEN_LEN) {
      if (has_tok || len != 2 * TOKEN_LEN) return ARGS_BAD_TOKEN;
      for (size_t i = 0; i < TOKEN_LEN; i++) {
        const int hi = hexDigit(p[2 * i]), lo = hexDigit(p[2 * i + 1]);
        if (hi < 0 || lo < 0) return ARGS_BAD_TOKEN;
        tok[i] = (uint8_t)(hi << 4 | lo);
      }
      uint8_t any = 0;
      for (size_t i = 0; i < TOKEN_LEN; i++) any |= tok[i];
      if (!any) return ARGS_BAD_TOKEN;   // all zeros means "no token" to the updater
      has_tok = true;
    } else {
      char word[9];
      if (len >= sizeof(word)) return ARGS_BAD_FREQ;
      memcpy(word, p, len);
      word[len] = 0;
      if (has_freq || !parseFreq(word, &freq)) return ARGS_BAD_FREQ;
      has_freq = true;
    }
    p = end;
  }
  *hz = freq;
  *has_token = has_tok;
  if (has_tok) memcpy(token, tok, TOKEN_LEN);
  return ARGS_OK;
}

inline bool isLdfuBootloader(const char* version) {
  return version != nullptr && strncmp(version, "ldfu-", 5) == 0;
}

inline bool tokenUsable(const uint8_t token[TOKEN_LEN]) {   // all zeros means "no token" to the updater
  for (size_t i = 0; i < TOKEN_LEN; i++) if (token[i]) return true;
  return false;
}

inline uint32_t checkOf(const Params& p) {
  const uint32_t t0 = (uint32_t)p.token[0] | ((uint32_t)p.token[1] << 8) | ((uint32_t)p.token[2] << 16) | ((uint32_t)p.token[3] << 24);
  const uint32_t t1 = (uint32_t)p.token[4] | ((uint32_t)p.token[5] << 8) | ((uint32_t)p.token[6] << 16) | ((uint32_t)p.token[7] << 24);
  return p.magic ^ p.freq_hz ^ t0 ^ t1 ^ 0xA5A5A5A5u;
}

inline void fill(Params& p, uint32_t freq_hz, const uint8_t token[TOKEN_LEN]) {
  p.magic = PARAMS_MAGIC;
  p.freq_hz = freq_hz;
  memcpy(p.token, token, TOKEN_LEN);
  p.check = checkOf(p);
}

// CRC32 (IEEE 802.3), as crc32() in the bootloader.
inline uint32_t crc32(const void* data, size_t len) {
  const uint8_t* p = (const uint8_t*)data;
  uint32_t crc = 0xFFFFFFFFu;
  while (len--) {
    crc ^= *p++;
    for (int b = 0; b < 8; b++) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
  }
  return ~crc;
}

inline void fillRequest(Request& r, uint32_t freq_hz, const uint8_t token[TOKEN_LEN]) {
  r.magic = REQUEST_MAGIC;
  r.freq_hz = freq_hz;
  memcpy(r.token, token, TOKEN_LEN);
  r.crc = crc32(&r, offsetof(Request, crc));
}

// First free slot (every word 0xFFFFFFFF) of the request area, or -1.
inline int freeRequestSlot(const uint32_t* area) {
  for (uint32_t s = 0; s < REQUEST_SLOTS; s++) {
    const uint32_t* w = area + s * (REQUEST_SLOT / 4);
    bool empty = true;
    for (uint32_t i = 0; i < REQUEST_SLOT / 4; i++) {
      if (w[i] != 0xFFFFFFFFu) { empty = false; break; }
    }
    if (empty) return (int)s;
  }
  return -1;
}

// Token record (PROTOCOL.md section 7.2): 0x800 in the bootloader settings page.
// While the application is invalid the bootloader's radio DFU asks for this token;
// `fw apply` writes one with the new settings, for a copy that gets cut.
static const uint32_t RECORD_OFFSET = 0x800u;       // in the settings page
static const uint32_t RECORD_ADDR   = 0x000FF000u + RECORD_OFFSET;
static const uint32_t RECORD_MAGIC  = 0x544C444Cu;  // "LDLT"

struct Record {
  uint32_t magic;
  uint32_t freq_hz;             // 0 = bootloader default
  uint8_t  token[TOKEN_LEN];
  uint32_t image_crc;           // the bootloader's own resume bookkeeping
  uint32_t crc;                 // CRC32 of the fields above
};

inline void fillRecord(Record& r, const uint8_t token[TOKEN_LEN]) {
  r.magic = RECORD_MAGIC;
  r.freq_hz = 0;
  memcpy(r.token, token, TOKEN_LEN);
  r.image_crc = 0;
  r.crc = crc32(&r, offsetof(Record, crc));
}

// Arguments of `fw apply` on an LDFU bootloader: `force`, `downgrade`, with
// FW_ROLLBACK `retry` (the only builds that know it), and the
// admin's own session token, in any order. false: a word that is none of them,
// or a second token. token changes only when *has_token is set.
inline bool parseApplyArgs(const char* args, uint8_t token[TOKEN_LEN], bool* has_token) {
  uint8_t tok[TOKEN_LEN];
  *has_token = false;
  for (const char* p = args;;) {
    while (*p == ' ') p++;
    if (*p == 0) break;
    size_t len = 0;
    while (p[len] != 0 && p[len] != ' ') len++;
    if (!(len == 5 && strncmp(p, "force", len) == 0) &&
#ifdef FW_ROLLBACK
        !(len == 5 && strncmp(p, "retry", len) == 0) &&   // an image that was taken back before
#endif
        !(len == 9 && strncmp(p, "downgrade", len) == 0)) {
      if (*has_token || len != 2 * TOKEN_LEN) return false;
      for (size_t i = 0; i < TOKEN_LEN; i++) {
        const int hi = hexDigit(p[2 * i]), lo = hexDigit(p[2 * i + 1]);
        if (hi < 0 || lo < 0) return false;
        tok[i] = (uint8_t)(hi << 4 | lo);
      }
      if (!tokenUsable(tok)) return false;
      *has_token = true;
    }
    p += len;
  }
  if (*has_token) memcpy(token, tok, TOKEN_LEN);
  return true;
}

// True for an LDFU bootloader that takes the request from flash: "ldfu-1.0.0rc.9"
// and newer ("ldfu-1.0.0", "ldfu-1.0.1rc.1", a "+g<commit>" build of those).
inline bool takesFlashRequest(const char* version) {
  if (!isLdfuBootloader(version)) return false;
  const char* p = version + 5;
  uint32_t v[3] = {0, 0, 0};
  for (int i = 0; i < 3; i++) {
    if (*p < '0' || *p > '9') return false;
    for (int d = 0; *p >= '0' && *p <= '9'; d++, p++) {
      if (d >= 4) return false;
      v[i] = v[i] * 10 + (uint32_t)(*p - '0');
    }
    if (i < 2) {
      if (*p != '.') return false;
      p++;
    }
  }
  if (v[0] != 1) return v[0] > 1;
  if (v[1] != 0 || v[2] != 0) return true;
  if (strncmp(p, "rc.", 3) != 0) return true;   // 1.0.0 stable
  p += 3;
  if (*p < '0' || *p > '9') return false;
  return atoi(p) >= 9;
}

// Two kinds of bootloader have radio DFU: LDFU's own (version "ldfu-...", nothing
// but radio and USB) and ours, which says so in its capability marker
// (FwRollback.h) next to BLE DFU. caps: fwr_caps_of(), 0 without a marker;
// version may be nullptr (a locked bootloader does not contain it).
inline bool hasRadioDfu(uint32_t caps, const char* version) {
  return (caps & FWR_CAP_LDFU) || isLdfuBootloader(version);
}
inline bool hasOnlyRadioDfu(uint32_t caps, const char* version) {
  return isLdfuBootloader(version) && !(caps & FWR_CAP_BLE_DFU);
}
inline bool takesFlashRequest(uint32_t caps, const char* version) {
  return (caps & FWR_CAP_LDFU) || takesFlashRequest(version);
}

// "OK: LDFU id 1A2B3C4D f 869.525 token 7F3A9C01D2E4B5F6" - id as in the beacons
// (FICR DEVICEADDR[0]), the token is typed into the LDFU web page.
inline void formatReply(char* out, size_t cap, uint32_t id, uint32_t freq_hz, const uint8_t token[TOKEN_LEN]) {
  snprintf(out, cap, "OK: LDFU id %08lX f %lu.%03lu token %02X%02X%02X%02X%02X%02X%02X%02X", (unsigned long)id,
           (unsigned long)(freq_hz / 1000000u), (unsigned long)((freq_hz / 1000u) % 1000u), token[0], token[1], token[2],
           token[3], token[4], token[5], token[6], token[7]);
}

}  // namespace Ldfu
