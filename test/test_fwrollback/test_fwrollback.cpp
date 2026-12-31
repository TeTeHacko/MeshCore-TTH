// CUSTOM (TeTeHacko): firmware rollback on nRF52840, both sides of it (the application's
// `fw apply` and the bootloader) on a simulated internal and external flash. Power is cut
// at every flash operation, also in the middle of one, and again during the recovery.
// The settings page, the record, the decision, the backup and the restore are the real
// code (helpers/FwRollback.h, helpers/FwSettings.h); the boot sequence around them is a
// model of the bootloader fork's main.c.

#define FW_ROLLBACK 1 // `retry` in Ldfu::parseApplyArgs()
#include "helpers/FwRollback.h"
#include "helpers/FwSettings.h"
#include "helpers/LdfuHandover.h"

#include <SHA256.h>
#include <cstdlib>
#include <gtest/gtest.h>
#include <vector>

namespace {

struct PowerCut {};

constexpr uint32_t INT_SIZE = 0x100000, EXT_SIZE = 0x200000;
constexpr uint32_t OLD_SIZE = 5 * FWR_PAGE + 1234, NEW_SIZE = 6 * FWR_PAGE + 77;

alignas(4) uint8_t g_int[INT_SIZE];
alignas(4) uint8_t g_ext[EXT_SIZE];
bool g_chip;           // the external flash answers
int g_stuck_sector;    // this external sector does not erase, -1 = none
long g_ops, g_cut_at;  // operation to cut the power at, -1 = never
int g_opens, g_closes; // the chip must be put back to sleep
SHA256 g_sha;

// true: the power goes in the middle of this very operation
bool cut() { return g_cut_at >= 0 && g_ops++ == g_cut_at; }

uint16_t crc16(const uint8_t *p, uint32_t len) { // Nordic crc16_compute
  uint16_t crc = 0xFFFF;
  for (uint32_t i = 0; i < len; i++) {
    crc = (uint16_t)((crc >> 8) | (crc << 8));
    crc ^= p[i];
    crc ^= (uint16_t)((crc & 0xFF) >> 4);
    crc ^= (uint16_t)((crc << 8) << 4);
    crc ^= (uint16_t)(((crc & 0xFF) << 4) << 1);
  }
  return crc;
}

} // namespace

// --- the hardware FwRollback.h asks for ------------------------------------------------
extern "C" {
bool fwr_ext_open(void) {
  g_opens++;
  return g_chip;
}
void fwr_ext_close(void) { g_closes++; }
void fwr_ext_read(uint32_t a, uint8_t *d, uint32_t n) {
  ASSERT_LE(a + n, EXT_SIZE);
  if (g_chip) memcpy(d, g_ext + a, n);
  else memset(d, 0xFF, n);
}
bool fwr_ext_erase(uint32_t a) {
  EXPECT_EQ(a % FWR_PAGE, 0u);
  EXPECT_GE(a, FWR_BACKUP);
  if (!g_chip) return false;
  if ((int)(a / FWR_PAGE) == g_stuck_sector) return true; // as the chip reports it
  if (cut()) {
    memset(g_ext + a, 0xFF, FWR_PAGE / 2);
    throw PowerCut();
  }
  memset(g_ext + a, 0xFF, FWR_PAGE);
  return true;
}
bool fwr_ext_write(uint32_t a, const uint8_t *s, uint32_t n) {
  if (!g_chip) return false;
  for (uint32_t i = 0; i < n; i += 256) { // page programs
    uint32_t m = n - i < 256 ? n - i : 256;
    bool c = cut();
    for (uint32_t k = 0; k < (c ? m / 2 : m); k++)
      g_ext[a + i + k] &= s[i + k];
    if (c) throw PowerCut();
  }
  return true;
}
const uint8_t *fwr_int(uint32_t a) { return g_int + a; }
void fwr_int_erase(uint32_t a) {
  ASSERT_EQ(a % FWR_PAGE, 0u);
  if (cut()) {
    memset(g_int + a, 0xFF, FWR_PAGE / 2);
    throw PowerCut();
  }
  memset(g_int + a, 0xFF, FWR_PAGE);
}
void fwr_int_write(uint32_t a, const uint8_t *s, uint32_t n) {
  // whole words, never twice; cut points: every word of a short write or of the settings
  // page's first 2 kB, every 64th elsewhere
  ASSERT_EQ(a % 4, 0u);
  for (uint32_t i = 0; i < n; i += 4) {
    uint8_t w[4] = { 0xFF, 0xFF, 0xFF, 0xFF };
    memcpy(w, s + i, n - i < 4 ? n - i : 4);
    uint32_t was;
    memcpy(&was, g_int + a + i, 4);
    ASSERT_EQ(was, 0xFFFFFFFFu) << std::hex << a + i << " written over non-erased flash";
    bool fine = n <= 4 || (a >= FWR_SETTINGS && a + i < FWR_SETTINGS + 0x800) || i % 256 == 0;
    if (fine && cut()) throw PowerCut();
    memcpy(g_int + a + i, w, 4);
  }
}
void fwr_feed(void) {}
void fwr_sha_begin(void) { g_sha = SHA256(); }
void fwr_sha_update(const uint8_t *p, uint32_t n) { g_sha.update(p, n); }
void fwr_sha_end(uint8_t out[32]) { g_sha.finalize(out, 32); }
}

namespace {

// --- images ------------------------------------------------------------------------------
enum Health { GOOD, CRASHES, HANGS, SILENT_OLD_BUILD }; // SILENT...: knows no trial, never confirms

std::vector<uint8_t> image(uint32_t size, uint8_t seed) {
  std::vector<uint8_t> v(size);
  uint32_t x = seed * 2654435761u + 1;
  for (auto &b : v) {
    x = x * 1664525u + 1013904223u;
    b = x >> 24;
  }
  uint32_t vec[2] = { 0x20040000u, FWR_APP + 0x201 };
  memcpy(&v[0], vec, 8);
  return v;
}

std::vector<uint8_t> g_old, g_new;
Health g_old_health, g_new_health;

void sha(const std::vector<uint8_t> &v, uint8_t out[32]) {
  SHA256 s;
  s.update(v.data(), v.size());
  s.finalize(out, 32);
}

bool holds(const std::vector<uint8_t> &v) { return memcmp(g_int + FWR_APP, v.data(), v.size()) == 0; }
const fwr_record *record() { return fwr_in_page(g_int + FWR_SETTINGS); }

void install(const std::vector<uint8_t> &v) { // over USB: settings without a CRC
  memset(g_int + FWR_APP, 0xFF, 0xEB000 - FWR_APP);
  memcpy(g_int + FWR_APP, v.data(), v.size());
  memset(g_int + FWR_SETTINGS, 0xFF, FWR_PAGE);
  uint32_t w[3] = { 1, 0x000000FE, (uint32_t)v.size() };
  memcpy(g_int + FWR_SETTINGS, w, 12);
}

// --- the application's half, as FwUpdate.cpp does it ----------------------------------------
enum ApplyResult { APPLIED, BACKUP_FAILED };

// token: on an LDFU bootloader
ApplyResult update(const std::vector<uint8_t> &from, const std::vector<uint8_t> &to, bool rollback = true,
                   const uint8_t *token = nullptr) {
  alignas(4) static uint8_t buf[FWR_PAGE];
  uint8_t old_sha[32], new_sha[32], h[32];
  sha(from, old_sha);
  sha(to, new_sha);
  if (rollback) {
    bool ok = fwr_ext_open();
    for (uint32_t off = 0; ok && off < from.size(); off += FWR_PAGE)
      ok = fwr_backup_page(off, buf);
    if (ok) {
      fwr_sha_begin();
      for (uint32_t off = 0; off < from.size(); off += FWR_PAGE) {
        uint32_t n = std::min<uint32_t>(FWR_PAGE, from.size() - off);
        fwr_ext_read(FWR_BACKUP + off, buf, n);
        fwr_sha_update(buf, n);
      }
      fwr_sha_end(h);
      ok = memcmp(h, old_sha, 32) == 0;
    }
    fwr_ext_close();
    if (!ok) return BACKUP_FAILED;
  }
  memcpy(buf, g_int + FWR_SETTINGS, FWR_PAGE);
  uint16_t s16[3] = { 1, crc16(to.data(), to.size()), 0x00FF };
  uint32_t size = to.size();
  memcpy(buf, s16, 6);
  memcpy(buf + 8, &size, 4);
  if (token) {
    Ldfu::Record rec;
    Ldfu::fillRecord(rec, token);
    memcpy(buf + Ldfu::RECORD_OFFSET, &rec, sizeof(rec));
  }
  memset(buf + FWR_RECORD_OFF, 0xFF, sizeof(fwr_record));
  if (rollback) fwr_fill(buf, from.size(), crc16(from.data(), from.size()), old_sha, new_sha, "v2-new");
  fwr_int_erase(FWR_SETTINGS);
  fwu_write_settings([](uint32_t a, const uint8_t *s, uint32_t n) { fwr_int_write(a, s, n); }, FWR_SETTINGS,
                     buf, FWR_PAGE);
  for (uint32_t off = 0; off < to.size(); off += FWR_PAGE) {
    fwr_int_erase(FWR_APP + off);
    fwr_int_write(FWR_APP + off, &to[off], std::min<uint32_t>(FWR_PAGE, to.size() - off));
  }
  return APPLIED;
}

// --- the bootloader fork's main() -------------------------------------------------------------
bool app_is_valid() { // bootloader_app_is_valid()
  uint32_t vec[2], w[3];
  memcpy(vec, g_int + FWR_APP, 8);
  memcpy(w, g_int + FWR_SETTINGS, 12);
  uint16_t bank0 = w[0] & 0xFFFF, crc = w[0] >> 16;
  if (bank0 == 1) return crc == 0 || crc16(g_int + FWR_APP, w[2]) == crc;
  if (bank0 == 0xFFFF) return vec[0] == 0x20040000u && (vec[1] & 1) && vec[1] > FWR_APP && vec[1] < 0xF4000;
  return false;
}

enum Boot { DFU, STARTED_OLD, STARTED_NEW, STARTED_GARBAGE };

Boot boot(uint32_t reason = 0) {
  alignas(4) static uint8_t buf[FWR_PAGE];
  const uint8_t *settings = g_int + FWR_SETTINGS;
  if (fwr_decide(settings, app_is_valid()) == FWR_RESTORE) fwr_restore(buf, reason);
  if (!app_is_valid()) return DFU;
  if (fwr_decide(settings, true) == FWR_TRIAL) fwr_mark(offsetof(fwr_record, started), 0);
  return holds(g_new) ? STARTED_NEW : holds(g_old) ? STARTED_OLD : STARTED_GARBAGE;
}

// Boots until something runs for good. A cut hits wherever g_cut_at says, once.
Boot settle(int *starts_of_new = nullptr) {
  for (int i = 0; i < 12; i++) {
    try {
      Boot b = boot(4 /* SREQ */);
      if (b == STARTED_NEW && starts_of_new) ++*starts_of_new;
      Health h = b == STARTED_NEW ? g_new_health : g_old_health;
      if (b == DFU || b == STARTED_GARBAGE) return b;
      bool trial = fwr_open(g_int + FWR_SETTINGS);
      if (h == GOOD) {
        if (trial) fwr_mark(offsetof(fwr_record, confirmed), 0);
        return b;
      }
      if (h != CRASHES && !trial) return b; // no deadline any more
      // crash, or the 180 s watchdog: next start
    } catch (PowerCut &) {
    }
  }
  return g_old_health == CRASHES && holds(g_old) ? STARTED_OLD : DFU;
}

class Rollback : public ::testing::Test {
protected:
  void SetUp() override {
    g_old = image(OLD_SIZE, 1);
    g_new = image(NEW_SIZE, 2);
    g_old_health = GOOD;
    g_new_health = GOOD;
    reset();
  }
  void reset() {
    install(g_old);
    memset(g_ext, 0xA5, EXT_SIZE);
    g_chip = true;
    g_stuck_sector = -1;
    g_cut_at = -1;
    g_ops = 0;
    g_opens = g_closes = 0;
  }
  // the whole update with a cut at operation n; false = n is past the end
  bool cutAt(long n, Boot *end, int *starts = nullptr) {
    g_ops = 0;
    g_cut_at = n;
    try {
      update(g_old, g_new);
    } catch (PowerCut &) {
    }
    *end = settle(starts);
    return g_ops > n;
  }
};

TEST_F(Rollback, GoodImageIsConfirmedAndStays) {
  ASSERT_EQ(update(g_old, g_new), APPLIED);
  EXPECT_EQ(settle(), STARTED_NEW);
  EXPECT_FALSE(fwr_open(g_int + FWR_SETTINGS));
  for (int i = 0; i < 5; i++)
    EXPECT_EQ(boot(), STARTED_NEW);
  EXPECT_EQ(g_opens, 1); // no start after that wakes the chip
  EXPECT_EQ(g_closes, 1);
}

TEST_F(Rollback, CrashHangAndOldBuildGoBackAfterOneStart) {
  for (Health h : { CRASHES, HANGS, SILENT_OLD_BUILD }) {
    reset();
    g_new_health = h;
    int starts = 0;
    ASSERT_EQ(update(g_old, g_new), APPLIED);
    EXPECT_EQ(settle(&starts), STARTED_OLD);
    EXPECT_EQ(starts, 1);
    EXPECT_TRUE(app_is_valid());
    EXPECT_EQ(record()->result, (uint32_t)FWR_ROLLED_BACK);
    EXPECT_EQ(record()->reason, 4u);
    EXPECT_STREQ(record()->new_version, "v2-new");
    EXPECT_EQ(g_opens, g_closes);
  }
}

TEST_F(Rollback, OldImageThatCrashesTooDoesNotPingPong) {
  g_new_health = g_old_health = CRASHES;
  int starts = 0;
  update(g_old, g_new);
  EXPECT_EQ(settle(&starts), STARTED_OLD);
  EXPECT_EQ(starts, 1);
}

// Every single cut: the node always ends in a complete image, never in DFU, and an
// image that does not confirm itself never stays.
TEST_F(Rollback, PowerCutAnywhere) {
  for (Health h : { GOOD, CRASHES }) {
    g_new_health = h;
    long n = 0;
    int old_runs = 0, new_runs = 0;
    for (Boot end;; n++) {
      reset();
      int starts = 0;
      bool hit = cutAt(n, &end, &starts);
      ASSERT_TRUE(end == STARTED_OLD || end == STARTED_NEW) << "cut " << n << " health " << h << " -> " << end;
      ASSERT_TRUE(app_is_valid());
      ASSERT_LE(starts, 2) << "cut " << n;
      if (h == CRASHES) ASSERT_EQ(end, STARTED_OLD) << "cut " << n;
      (end == STARTED_OLD ? old_runs : new_runs)++;
      if (!hit) break;
    }
    printf("[          ] %ld cut points, ends: old %d, new %d\n", n, old_runs, new_runs);
    EXPECT_GT(n, 500);
    if (h == GOOD) EXPECT_GT(new_runs, 0);
  }
}

// ...and a second one during the recovery from the first.
TEST_F(Rollback, SecondPowerCutDuringRecovery) {
  g_new_health = CRASHES;
  g_ops = 0;
  g_cut_at = 1L << 40; // count only
  update(g_old, g_new);
  long total = g_ops, pairs = 0;
  for (long first = 0; first <= total; first += 37) {
    for (long second = 0;; second += 11) {
      reset();
      g_cut_at = first;
      try {
        update(g_old, g_new);
      } catch (PowerCut &) {
      }
      g_ops = 0;
      g_cut_at = second;
      ASSERT_EQ(settle(), STARTED_OLD) << "cuts " << first << ", " << second;
      ASSERT_TRUE(app_is_valid());
      pairs++;
      if (g_ops <= second) break;
    }
  }
  printf("[          ] %ld pairs of cuts\n", pairs);
}

TEST_F(Rollback, NoChipOrBadSectorRefusesBeforeAnythingChanges) {
  std::vector<uint8_t> before(g_int, g_int + INT_SIZE);
  g_chip = false;
  EXPECT_EQ(update(g_old, g_new), BACKUP_FAILED);
  g_chip = true;
  g_stuck_sector = FWR_BACKUP / FWR_PAGE + 3;
  EXPECT_EQ(update(g_old, g_new), BACKUP_FAILED);
  EXPECT_EQ(memcmp(before.data(), g_int, INT_SIZE), 0);
  EXPECT_EQ(boot(), STARTED_OLD);
}

// Without a rollback everything is as before this feature: a crash loop, or DFU.
TEST_F(Rollback, WithoutRollbackAsBefore) {
  ASSERT_EQ(update(g_old, g_new, false), APPLIED);
  EXPECT_EQ(boot(), STARTED_NEW);
  EXPECT_EQ(boot(), STARTED_NEW);
  EXPECT_EQ(g_opens, 0);
  reset();
  g_cut_at = 530; // past the settings page
  EXPECT_THROW(update(g_old, g_new, false), PowerCut);
  g_cut_at = -1;
  EXPECT_EQ(boot(), DFU);
}

// The backup goes bad, or the chip dies, after the update.
TEST_F(Rollback, BadBackupIsNeverRestored) {
  for (int how = 0; how < 2; how++) {
    for (bool interrupted : { false, true }) {
      reset();
      g_new_health = CRASHES;
      ASSERT_EQ(update(g_old, g_new), APPLIED);
      if (interrupted) memset(g_int + FWR_APP + 2 * FWR_PAGE, 0xFF, FWR_PAGE);
      if (how == 0) g_ext[FWR_BACKUP + 3 * FWR_PAGE + 5] ^= 0x10;
      else g_chip = false;
      std::vector<uint8_t> app(g_int + FWR_APP, g_int + FWR_APP + NEW_SIZE);
      if (interrupted) {
        EXPECT_EQ(boot(), DFU);
      } else {
        EXPECT_EQ(boot(), STARTED_NEW); // trial
        EXPECT_EQ(boot(), STARTED_NEW); // crashed, nothing to go back to: as today
      }
      EXPECT_EQ(record()->result, (uint32_t)FWR_NO_BACKUP);
      EXPECT_EQ(memcmp(app.data(), g_int + FWR_APP, NEW_SIZE), 0);
      int opens = g_opens;
      EXPECT_EQ(boot(), interrupted ? DFU : STARTED_NEW);
      EXPECT_EQ(g_opens, opens); // and it is not tried at every start
    }
  }
}

TEST_F(Rollback, RepeatedUpdates) {
  std::vector<uint8_t> cur = g_old;
  for (int i = 0; i < 12; i++) {
    g_old = cur;
    g_new = image(4 * FWR_PAGE + 100 + i * 1111, 10 + i);
    g_new_health = i % 3 == 1 ? CRASHES : i % 3 == 2 ? HANGS : GOOD;
    ASSERT_EQ(update(g_old, g_new), APPLIED) << i;
    Boot end = settle();
    ASSERT_EQ(end, g_new_health == GOOD ? STARTED_NEW : STARTED_OLD) << i;
    if (end == STARTED_NEW) cur = g_new;
  }
}

// DFU (USB, BLE) and UF2 rewrite the settings page: whatever was open is closed.
TEST_F(Rollback, DfuClosesTheRecord) {
  g_new_health = CRASHES;
  update(g_old, g_new);
  EXPECT_EQ(boot(), STARTED_NEW);
  std::vector<uint8_t> third = image(7 * FWR_PAGE, 3);
  install(third);
  g_new = third;
  EXPECT_EQ(boot(), STARTED_NEW);
  EXPECT_EQ(boot(), STARTED_NEW);
  EXPECT_EQ(g_opens, 1);
}

// A build without rollback copies the settings page with whatever record is in it.
TEST_F(Rollback, StaleRecordStaysClosed) {
  update(g_old, g_new);
  ASSERT_EQ(settle(), STARTED_NEW);
  alignas(4) uint8_t page[FWR_PAGE];
  memcpy(page, g_int + FWR_SETTINGS, FWR_PAGE);
  EXPECT_TRUE(fwr_present(page));
  EXPECT_EQ(fwr_decide(page, true), FWR_NOTHING);
  EXPECT_EQ(fwr_decide(page, false), FWR_NOTHING);
}

TEST_F(Rollback, DamagedRecordIsIgnored) {
  update(g_old, g_new);
  for (uint32_t i = 0; i < offsetof(fwr_record, started); i++) {
    alignas(4) uint8_t page[FWR_PAGE];
    memcpy(page, g_int + FWR_SETTINGS, FWR_PAGE);
    page[FWR_RECORD_OFF + i] ^= 1;
    ASSERT_EQ(fwr_decide(page, false), FWR_NOTHING) << i;
  }
}

// --- one settings page for the rollback record and the LDFU bootloader's own --------------

const uint8_t TOKEN_A[8] = { 1, 2, 3, 4, 5, 6, 7, 8 }, TOKEN_B[8] = { 0xB1, 0xB2, 0xB3, 0xB4, 0xB5, 0xB6, 0xB7, 0xB8 };

Ldfu::Record tokenRecord() {
  Ldfu::Record r;
  memcpy(&r, g_int + Ldfu::RECORD_ADDR, sizeof(r));
  return r;
}

// as the bootloader reads it
bool asksFor(const uint8_t token[8]) {
  Ldfu::Record r = tokenRecord();
  return r.magic == Ldfu::RECORD_MAGIC && r.crc == Ldfu::crc32(&r, offsetof(Ldfu::Record, crc)) &&
         memcmp(r.token, token, 8) == 0;
}

// NRF52Board::begin() of the image that runs: over the flash, no erase
void appBegin() {
  bool trial = fwr_open(g_int + FWR_SETTINGS) && record()->started != FWR_UNSET; // FwTrial::pending()
  if (!trial && tokenRecord().magic == Ldfu::RECORD_MAGIC) memset(g_int + Ldfu::RECORD_ADDR, 0, 4);
}

// `start ldfu ota`: the first free slot, over the flash
void putRequest(const uint8_t token[8]) {
  int slot = Ldfu::freeRequestSlot((const uint32_t *)(g_int + Ldfu::REQUEST_ADDR));
  ASSERT_GE(slot, 0);
  Ldfu::Request r;
  Ldfu::fillRequest(r, 869525000u, token);
  memcpy(g_int + Ldfu::REQUEST_ADDR + slot * Ldfu::REQUEST_SLOT, &r, sizeof(r));
}

TEST_F(Rollback, RecordsDoNotOverlapInTheSettingsPage) {
  EXPECT_LE(FWR_RECORD_OFF + sizeof(fwr_record), Ldfu::RECORD_OFFSET);
  EXPECT_EQ(Ldfu::RECORD_ADDR, FWR_SETTINGS + Ldfu::RECORD_OFFSET);
  EXPECT_LE(Ldfu::RECORD_ADDR + sizeof(Ldfu::Record), Ldfu::REQUEST_ADDR);
  EXPECT_LE(Ldfu::REQUEST_ADDR + Ldfu::REQUEST_SLOTS * Ldfu::REQUEST_SLOT, FWR_SETTINGS + FWR_PAGE);
}

// `fw apply` replaces both records of the last update and leaves the requests alone.
TEST_F(Rollback, ApplyReplacesBothOldRecordsAndKeepsTheRequests) {
  putRequest(TOKEN_A);
  ASSERT_EQ(update(g_old, g_new, true, TOKEN_A), APPLIED);
  ASSERT_EQ(settle(), STARTED_NEW); // confirmed: closed record, the token still there
  std::vector<uint8_t> requests(g_int + Ldfu::REQUEST_ADDR, g_int + FWR_SETTINGS + FWR_PAGE);
  const std::vector<uint8_t> third = image(4 * FWR_PAGE + 5, 7);

  ASSERT_EQ(update(g_new, third, true, TOKEN_B), APPLIED);
  EXPECT_TRUE(fwr_open(g_int + FWR_SETTINGS));
  EXPECT_EQ(record()->old_size, g_new.size());
  EXPECT_EQ(record()->started, FWR_UNSET);
  EXPECT_EQ(record()->confirmed, FWR_UNSET); // nothing of the confirmed one
  EXPECT_TRUE(asksFor(TOKEN_B));
  EXPECT_EQ(memcmp(requests.data(), g_int + Ldfu::REQUEST_ADDR, requests.size()), 0);
  EXPECT_EQ(Ldfu::freeRequestSlot((const uint32_t *)(g_int + Ldfu::REQUEST_ADDR)), 1);

  // no backup possible: the old rollback record must not outlive the image it describes
  ASSERT_EQ(update(third, g_old, false, TOKEN_A), APPLIED);
  EXPECT_FALSE(fwr_present(g_int + FWR_SETTINGS));
  EXPECT_TRUE(asksFor(TOKEN_A));
}

// The token goes at the first start that is not a trial, and never touches the other record.
TEST_F(Rollback, TokenLivesThroughTheTrialAndGoesAfterIt) {
  for (Health h : { GOOD, CRASHES }) {
    reset();
    ASSERT_EQ(update(g_old, g_new, true, TOKEN_A), APPLIED);
    ASSERT_EQ(boot(), STARTED_NEW);
    appBegin();
    EXPECT_TRUE(asksFor(TOKEN_A)); // the application may still be rewritten
    EXPECT_TRUE(fwr_open(g_int + FWR_SETTINGS));
    if (h == GOOD) fwr_mark(offsetof(fwr_record, confirmed), 0);
    ASSERT_EQ(boot(4), h == GOOD ? STARTED_NEW : STARTED_OLD);
    EXPECT_TRUE(asksFor(TOKEN_A)); // the restore copies the page as it is
    const fwr_record before = *record();
    appBegin();
    EXPECT_EQ(tokenRecord().magic, 0u);
    EXPECT_EQ(memcmp(&before, record(), sizeof(before)), 0);
    EXPECT_TRUE(fwr_present(g_int + FWR_SETTINGS));
    EXPECT_FALSE(fwr_open(g_int + FWR_SETTINGS));
  }
}

// Power cut anywhere after the settings are written: an invalid application never waits
// in radio DFU without the token (the backup is made useless, so DFU is where it ends).
TEST_F(Rollback, CutRewriteWithoutABackupAsksForTheToken) {
  int dfu = 0;
  for (long n = 0;; n++) {
    reset();
    g_ops = 0;
    g_cut_at = n;
    try {
      update(g_old, g_new, true, TOKEN_A);
    } catch (PowerCut &) {
    }
    bool hit = g_ops > n;
    g_cut_at = -1;
    g_ext[FWR_BACKUP + 3 * FWR_PAGE + 5] ^= 0x10;
    uint16_t bank0;
    memcpy(&bank0, g_int + FWR_SETTINGS, 2);
    if (boot() == DFU && bank0 == 1) {
      dfu++;
      ASSERT_TRUE(asksFor(TOKEN_A)) << "cut " << n;
    }
    if (!hit) break;
  }
  EXPECT_GT(dfu, 50);
}

TEST(LdfuApplyArgs, KnowsRetryInARollbackBuild) {
  uint8_t token[8] = {};
  bool own = true;
  EXPECT_TRUE(Ldfu::parseApplyArgs("retry", token, &own));
  EXPECT_FALSE(own);
  EXPECT_TRUE(Ldfu::parseApplyArgs("retry 0102030405060708 force downgrade", token, &own));
  EXPECT_TRUE(own);
  EXPECT_EQ(memcmp(token, TOKEN_A, 8), 0);
  EXPECT_FALSE(Ldfu::parseApplyArgs("retr", token, &own));
  EXPECT_FALSE(Ldfu::parseApplyArgs("retry2", token, &own));
}

} // namespace

int main(int argc, char **argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
