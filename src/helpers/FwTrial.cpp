#if defined(NRF52_PLATFORM) && defined(FW_ROLLBACK)

#ifndef FW_OTA
#error "FW_ROLLBACK is a part of FW_OTA"
#endif
#ifndef FWR_EXT_FLASH
#error "FW_ROLLBACK drives the external flash on P0.20-25: only boards with -D FWR_EXT_FLASH=1 (their variant platformio.ini)"
#endif

#include "FwTrial.h"

#include "FwExtFlash.h"

#include <SHA256.h>
#include <flash/flash_nrf5x.h>
#include <nrf_soc.h>

static SHA256 s_sha;
extern "C" {
const uint8_t *fwr_int(uint32_t addr) {
  return (const uint8_t *)addr;
}
void fwr_sha_begin(void) {
  s_sha.reset();
}
void fwr_sha_update(const uint8_t *p, uint32_t len) {
  s_sha.update(p, len);
}
void fwr_sha_end(uint8_t out[32]) {
  s_sha.finalize(out, 32);
}

// The confirmation is one word in the settings page, written with sd_flash_write()
// because the SoftDevice may be running. Its completion event would release the
// framework's flash driver (InternalFS, flash_nrf5x.c) from a wait for an operation of
// its own, now or the next time -- so the one event that is ours stops here. Linked
// with -Wl,--wrap=flash_nrf5x_event_cb; without that flag the build fails.
void __real_flash_nrf5x_event_cb(uint32_t event);
static volatile bool s_our_event = false;
void __wrap_flash_nrf5x_event_cb(uint32_t event) {
  if (s_our_event)
    s_our_event = false;
  else
    __real_flash_nrf5x_event_cb(event);
}
}

namespace FwTrial {

static const uint8_t *const SETTINGS = (const uint8_t *)FWR_SETTINGS;

static const fwr_record *record() {
  return fwr_in_page(SETTINGS);
}

static bool isTrial() {
  return fwr_open(SETTINGS) && record()->started != FWR_UNSET;
}

static int8_t s_trial = -1; // -1: not looked yet

bool pending() {
  if (s_trial < 0) s_trial = isTrial();
  return s_trial;
}

void feed() {
  if (!pending()) NRF_WDT->RR[FWR_WDT_CHANNEL] = WDT_RR_RR_Reload;
}

#if FW_OTA_TEST_CRASH && !defined(FW_OTA_TEST_CRASH_DELAY_S)
// Bench only: a trial image that dies before main().
static void __attribute__((constructor(110))) testCrash() {
  if (isTrial()) __builtin_trap();
}
#endif

static void confirm() {
  static uint32_t zero = 0; // RAM: the SoftDevice reads it later
  volatile const uint32_t *word = &record()->confirmed;
  if (*word == 0) {
    s_trial = 0;
    feed();
    Serial.println("fw: trial boot confirmed");
    return;
  }
  if (s_our_event) return; // still being written
  uint8_t sd = 0;
  sd_softdevice_is_enabled(&sd);
  // The event is handed over by a task: it cannot come before the flag is set. Busy
  // with someone else's operation = the next pass tries again.
  vTaskSuspendAll();
  if (sd_flash_write((uint32_t *)word, &zero, 1) == NRF_SUCCESS && sd) s_our_event = true;
  xTaskResumeAll();
}

void tick(bool rx) {
  static bool tracking = false;
  static uint32_t firstRx, lastRx, lastLoop;
  if (!pending()) return;
  uint32_t now = millis();
#if FW_OTA_TEST_CRASH && defined(FW_OTA_TEST_CRASH_DELAY_S)
  static_assert(FW_OTA_TEST_CRASH_DELAY_S > 0 && FW_OTA_TEST_CRASH_DELAY_S < 60,
                "the test crash must precede the confirmation");
  if (now >= FW_OTA_TEST_CRASH_DELAY_S * 1000UL) __builtin_trap();
#endif
#if FW_OTA_TEST_HANG
  for (;;) // Bench only: hangs, but keeps feeding the watchdog as a loop would
    NRF_WDT->RR[0] = WDT_RR_RR_Reload;
#endif
  // The same rule as on the ESP32: a short transmission can leave RX; a stalled loop
  // or a longer interruption starts a fresh minute. 10 s here: with the SoftDevice
  // on, one `set` that saves the prefs was seen to hold the loop for 2 to 5 s.
  if (tracking && (now - lastLoop > 10000 || now - lastRx > 10000)) tracking = false;
  lastLoop = now;
  if (!rx) return;
  lastRx = now;
  if (!tracking) {
    firstRx = now;
    tracking = true;
  }
  if (now - firstRx >= 60000) confirm();
}

// --- backup -----------------------------------------------------------------------------

static const char *s_why = "";  // "" = not looked yet
static uint8_t *s_buf = NULL;   // a backup is running
static uint32_t s_pos;          // next offset; from `size` on, the second pass

const char *unavailable() {
  if (s_why && !*s_why) {
    if (!(fwr_caps_of((const fwr_caps *)FWR_CAPS_ADDR) & FWR_CAP_ROLLBACK)) {
      s_why = "bootloader";
    } else {
      s_why = fwr_ext_open() ? NULL : "no flash chip";
      fwr_ext_close();
    }
  }
  return s_why;
}

void backupStop() {
  if (!s_buf) return;
  fwr_ext_close();
  free(s_buf);
  s_buf = NULL;
}

int backupPercent(uint32_t size) {
  return s_buf ? (int)(s_pos / (2 * size / 100)) : -1;
}

int backup(uint32_t size, const uint8_t sha[32]) {
  uint32_t pages = (size + FWR_PAGE - 1) & ~(FWR_PAGE - 1);
  bool ok = true;
  if (!s_buf) {
    s_buf = (uint8_t *)malloc(FWR_PAGE);
    s_pos = 0;
    if (!s_buf) return -1; // not the chip's fault: the next try may work
    ok = fwr_ext_open();
    fwr_sha_begin();
  }
  if (!ok) {
  } else if (s_pos < pages) {
    ok = fwr_backup_page(s_pos, s_buf); // ~60 ms, reads the page back as well
    s_pos += FWR_PAGE;
  } else {
    // the whole copy once more: a chip smaller than it claims wraps around, which
    // the page by page check does not see
    uint32_t off = s_pos - pages;
    uint32_t n = size - off < FWR_PAGE ? size - off : FWR_PAGE;
    fwr_ext_read(FWR_BACKUP + off, s_buf, n);
    fwr_sha_update(s_buf, n);
    s_pos += FWR_PAGE;
    if (off + n == size) {
      uint8_t h[32];
      fwr_sha_end(h);
      ok = memcmp(h, sha, 32) == 0;
      backupStop();
      if (ok) return 1;
    }
  }
  if (ok) return 0;
  backupStop();
  s_why = "backup failed";
  return -1;
}

// --- what became of the last one ----------------------------------------------------------

bool rolledBack(const uint8_t *new_sha) {
  if (!fwr_present(SETTINGS) || record()->result != FWR_ROLLED_BACK) return false;
  return !new_sha || memcmp(record()->new_sha, new_sha, sizeof(record()->new_sha)) == 0;
}

bool backupWasBad() {
  return fwr_present(SETTINGS) && record()->result == FWR_NO_BACKUP;
}

const char *rolledBackVersion() {
  return record()->new_version; // fwr_fill() leaves a NUL at the end
}

const char *rolledBackReason() {
  if (record()->started == FWR_UNSET) return "apply interrupted";
  uint32_t r = record()->reason;
  if (r & POWER_RESETREAS_DOG_Msk) return "watchdog";
  if (r & POWER_RESETREAS_LOCKUP_Msk) return "lockup";
  if (r & POWER_RESETREAS_SREQ_Msk) return "crash or reboot";
  if (r & POWER_RESETREAS_RESETPIN_Msk) return "reset pin";
  return r & POWER_RESETREAS_OFF_Msk ? "power off" : "power loss";
}

}
#endif
