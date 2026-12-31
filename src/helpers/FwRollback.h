// CUSTOM (TeTeHacko): return to the previous firmware on nRF52840, the part the
// application and the bootloader must agree on. Plain C, no hardware access: the
// bootloader fork (src/rollback/) carries a byte-identical copy, and
// test/test_fwrollback runs both sides against a simulated flash.
//
//   application  copies the running image to the external flash, checks the copy,
//                writes a record into the bootloader settings page and overwrites
//                itself (`fw apply`, FwUpdate.cpp)
//   bootloader   starts the new image ONCE, under a watchdog. Any reset before the
//                image confirmed itself, or an overwrite that never finished,
//                copies the old image back.
//
// The record is only valid together with bank_0 == 1, the word fwu_write_settings()
// writes last, so a settings page cut half way never starts a trial.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define FWR_PAGE       4096u
#define FWR_APP        0x27000u  // S140 7.x
#define FWR_MAX_SIZE   0xC4000u  // up to the page journal (0xEB000)
#define FWR_SETTINGS   0xFF000u  // sdk11 bootloader_settings_t
#define FWR_RECORD_OFF 0x400u    // LDFU keeps its token at 0x800, its requests at 0xC00
#define FWR_BACKUP     0x100000u // external flash: the upper half of 2 MB

// What the bootloader can do, at a fixed address in its config area. The version
// string is no help: the locked build does not contain it.
#define FWR_CAPS_ADDR     0xFD900u
#define FWR_CAPS_MAGIC    0x4342434Du // "MCBC"
#define FWR_CAPS_API      1u
#define FWR_CAP_ROLLBACK  1u
#define FWR_CAP_BLE_DFU   2u
#define FWR_CAP_LDFU      4u // radio DFU (LdfuHandover.h), request in flash included
#define FWR_CAP_LOCKED    8u
#define FWR_CAP_CRASHLOOP 16u // reserved: counts crashes outside a trial, too

typedef struct {
  uint32_t magic, api, caps, reserved;
} fwr_caps;

// 0 for a bootloader without the marker.
static inline uint32_t fwr_caps_of(const fwr_caps *c) {
  return c->magic == FWR_CAPS_MAGIC && c->api == FWR_CAPS_API ? c->caps : 0;
}

// The trial watchdog. The bootloader starts it, nothing can stop or change it:
// reload channel 0 is the application's usual feed, channel 7 is fed only once the
// image is confirmed. So the deadline holds in a loop that hangs but keeps feeding,
// and an image that knows nothing of a trial is taken back, too.
#define FWR_WDT_SECONDS 180u
#define FWR_WDT_CRV     (FWR_WDT_SECONDS * 32768u - 1u)
#define FWR_WDT_CHANNEL 7
#define FWR_WDT_RREN    ((1u << FWR_WDT_CHANNEL) | 1u)

#define FWR_MAGIC  0x4252434Du // "MCRB"
#define FWR_LAYOUT 1u
#define FWR_UNSET  0xFFFFFFFFu // erased flash

enum { FWR_ROLLED_BACK = 1, FWR_NO_BACKUP = 2 }; // fwr_record.result

typedef struct {
  uint32_t magic, layout;
  uint32_t old_size, old_crc;
  uint32_t backup; // external flash address
  uint8_t old_sha[32];
  uint8_t new_sha[8];
  char new_version[28];
  uint32_t check; // of everything above
  // Each written once, over erased flash.
  uint32_t started;   // bootloader, right before the first start
  uint32_t confirmed; // application
  uint32_t result;    // bootloader
  uint32_t reason;    // RESETREAS at that moment
} fwr_record;

typedef enum { FWR_NOTHING, FWR_TRIAL, FWR_RESTORE } fwr_action;

// --- what each side provides ---------------------------------------------------------
#ifdef __cplusplus
extern "C" {
#endif
bool fwr_ext_open(void); // false: no usable chip
void fwr_ext_close(void);
void fwr_ext_read(uint32_t addr, uint8_t *dst, uint32_t len);
bool fwr_ext_erase(uint32_t addr);                                     // one 4 kB sector
bool fwr_ext_write(uint32_t addr, const uint8_t *src, uint32_t len);   // within erased flash
const uint8_t *fwr_int(uint32_t addr);                                 // internal flash, mapped
void fwr_int_erase(uint32_t addr);                                     // bootloader only
void fwr_int_write(uint32_t addr, const uint8_t *src, uint32_t len);   // bootloader only
void fwr_feed(void);                                                   // every watchdog channel
void fwr_sha_begin(void);
void fwr_sha_update(const uint8_t *p, uint32_t len);
void fwr_sha_end(uint8_t out[32]);
#ifdef __cplusplus
}
#endif

// --- the record ----------------------------------------------------------------------

static inline uint32_t fwr_check(const fwr_record *r) {
  const uint8_t *p = (const uint8_t *)r;
  uint32_t h = 2166136261u; // FNV-1a
  for (uint32_t i = 0; i < offsetof(fwr_record, check); i++)
    h = (h ^ p[i]) * 16777619u;
  return h;
}

static inline const fwr_record *fwr_in_page(const uint8_t *settings) {
  return (const fwr_record *)(settings + FWR_RECORD_OFF);
}

// A record is there, whatever became of it.
static inline bool fwr_present(const uint8_t *settings) {
  const fwr_record *r = fwr_in_page(settings);
  return settings[0] == 1 && settings[1] == 0 && r->magic == FWR_MAGIC && r->layout == FWR_LAYOUT &&
         r->old_size != 0 && r->old_size <= FWR_MAX_SIZE && r->check == fwr_check(r);
}

// ...and the update it belongs to is still open.
static inline bool fwr_open(const uint8_t *settings) {
  const fwr_record *r = fwr_in_page(settings);
  return fwr_present(settings) && r->confirmed == FWR_UNSET && r->result == FWR_UNSET;
}

// app_ok: the bootloader's own check (bank_0 CRC) of what is in the application area.
static inline fwr_action fwr_decide(const uint8_t *settings, bool app_ok) {
  if (!fwr_open(settings)) return FWR_NOTHING;
  if (app_ok && fwr_in_page(settings)->started == FWR_UNSET) return FWR_TRIAL;
  return FWR_RESTORE;
}

// Fills the record in a RAM copy of the settings page.
static inline void fwr_fill(uint8_t *settings, uint32_t old_size, uint16_t old_crc, const uint8_t old_sha[32],
                            const uint8_t *new_sha, const char *new_version) {
  fwr_record *r = (fwr_record *)(settings + FWR_RECORD_OFF);
  memset(r, 0xFF, sizeof(*r));
  r->magic = FWR_MAGIC;
  r->layout = FWR_LAYOUT;
  r->old_size = old_size;
  r->old_crc = old_crc;
  r->backup = FWR_BACKUP;
  memcpy(r->old_sha, old_sha, 32);
  memcpy(r->new_sha, new_sha, sizeof(r->new_sha));
  memset(r->new_version, 0, sizeof(r->new_version));
  for (uint32_t i = 0; i < sizeof(r->new_version) - 1 && new_version[i]; i++)
    r->new_version[i] = new_version[i];
  r->check = fwr_check(r);
}

// --- application: the backup, one page per call ---------------------------------------

// Copies one page and reads it back. An unchanged sector is left alone.
static inline bool fwr_backup_page(uint32_t off, uint8_t *buf) {
  const uint8_t *src = fwr_int(FWR_APP + off);
  fwr_ext_read(FWR_BACKUP + off, buf, FWR_PAGE);
  if (memcmp(buf, src, FWR_PAGE) == 0) return true;
  if (!fwr_ext_erase(FWR_BACKUP + off) || !fwr_ext_write(FWR_BACKUP + off, src, FWR_PAGE)) return false;
  fwr_ext_read(FWR_BACKUP + off, buf, FWR_PAGE);
  return memcmp(buf, src, FWR_PAGE) == 0;
}

// --- bootloader ------------------------------------------------------------------------

static inline void fwr_mark(uint32_t field, uint32_t value) {
  fwr_int_write(FWR_SETTINGS + FWR_RECORD_OFF + field, (const uint8_t *)&value, 4);
}

static inline bool fwr_hash_is_old(const fwr_record *r, bool internal, uint8_t *buf) {
  uint8_t h[32];
  fwr_sha_begin();
  for (uint32_t off = 0; off < r->old_size; off += FWR_PAGE) {
    uint32_t n = r->old_size - off < FWR_PAGE ? r->old_size - off : FWR_PAGE;
    if (!internal) fwr_ext_read(r->backup + off, buf, n);
    fwr_sha_update(internal ? fwr_int(FWR_APP + off) : buf, n);
    fwr_feed();
  }
  fwr_sha_end(h);
  return memcmp(h, r->old_sha, 32) == 0;
}

// Copies the backup over the application and closes the record. Nothing is erased
// before the whole backup hashed to the image it was taken from. A power cut in here
// repeats it at the next start: the record stays open until the last word.
// false: no good backup, and the record says so -- go on as without one.
// buf: one page, word aligned.
static inline bool fwr_restore(uint8_t *buf, uint32_t reason) {
  const fwr_record *r = fwr_in_page(fwr_int(FWR_SETTINGS));
  bool ok = false;
  for (int attempt = 0; attempt < 3 && !ok; attempt++) {
    if (fwr_ext_open() && fwr_hash_is_old(r, false, buf)) {
      for (uint32_t off = 0; off < r->old_size; off += FWR_PAGE) {
        uint32_t n = r->old_size - off < FWR_PAGE ? r->old_size - off : FWR_PAGE;
        memset(buf, 0xFF, FWR_PAGE);
        fwr_ext_read(r->backup + off, buf, n);
        fwr_feed();
        if (memcmp(buf, fwr_int(FWR_APP + off), n) == 0) continue;
        fwr_int_erase(FWR_APP + off);
        fwr_int_write(FWR_APP + off, buf, FWR_PAGE);
      }
      ok = fwr_hash_is_old(r, true, buf);
    }
    fwr_ext_close();
  }
  if (!ok) {
    fwr_mark(offsetof(fwr_record, reason), reason);
    fwr_mark(offsetof(fwr_record, result), FWR_NO_BACKUP);
    return false;
  }
  memcpy(buf, fwr_int(FWR_SETTINGS), FWR_PAGE);
  fwr_record *w = (fwr_record *)(buf + FWR_RECORD_OFF);
  uint16_t bank0[2] = { 1, (uint16_t)w->old_crc };
  memcpy(buf, bank0, 4);            // bank_0 = valid, bank_0_crc
  memcpy(buf + 8, &w->old_size, 4); // bank_0_size
  w->result = FWR_ROLLED_BACK;
  w->reason = reason;
  fwr_int_erase(FWR_SETTINGS);
  fwr_int_write(FWR_SETTINGS + 4, buf + 4, FWR_PAGE - 4);
  fwr_int_write(FWR_SETTINGS, buf, 4); // last, see fwu_write_settings()
  return true;
}
