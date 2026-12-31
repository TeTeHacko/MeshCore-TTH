// Compile the actual receiver, writer and trial gate against simulated IDF.
// The Python runner supplies empty SDK headers in its private build directory.
#include <algorithm>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#include <openssl/evp.h>
using std::min;
using std::max;

static uint32_t now;
static int battery, reboots;
static unsigned long millis() { return now; }
static void delay(unsigned n) { now += n; }
namespace mesh {
struct MainBoard {
  uint16_t getBattMilliVolts() { return battery; }
  bool isExternalPowered() { return false; }
  void reboot() { reboots++; }
};
struct Identity {
  uint8_t pub_key[32];
  bool verify(const uint8_t *sig, const uint8_t *data, size_t n) {
    auto key = EVP_PKEY_new_raw_public_key(EVP_PKEY_ED25519, nullptr, pub_key, 32);
    auto ctx = EVP_MD_CTX_new();
    assert(EVP_DigestVerifyInit(ctx, nullptr, nullptr, nullptr, key) == 1);
    bool ok = EVP_DigestVerify(ctx, sig, 64, data, n) == 1;
    EVP_MD_CTX_free(ctx);
    EVP_PKEY_free(key);
    return ok;
  }
};
}
struct SHA256 {
  EVP_MD_CTX *ctx = EVP_MD_CTX_new();
  SHA256() { reset(); }
  ~SHA256() { EVP_MD_CTX_free(ctx); }
  void reset() { EVP_DigestInit_ex(ctx, EVP_sha256(), nullptr); }
  void update(const void *p, size_t n) { EVP_DigestUpdate(ctx, p, n); }
  void finalize(uint8_t *p, size_t) { EVP_DigestFinal_ex(ctx, p, nullptr); }
};

#include "FwEsp32.h"
#define CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE 1
#define ESP_OK 0
#define ESP_IMAGE_VERIFY 0
#define SPI_FLASH_MMAP_DATA 0
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_8BIT 2
#define pdTRUE 1
#define pdPASS 1
#define portMAX_DELAY 0
using TaskHandle_t = void *;
using spi_flash_mmap_handle_t = int;
using esp_timer_handle_t = void *;
struct esp_timer_create_args_t { void (*callback)(void *); const char *name; };
enum esp_ota_img_states_t { NEW, ESP_OTA_IMG_PENDING_VERIFY, VALID, ABORTED };
struct esp_partition_t { uint32_t address, size; };
using esp_partition_pos_t = esp_partition_t;
struct esp_image_metadata_t { struct { bool hash_appended; } image; uint32_t image_len; };
static esp_partition_t oldSlot{0x10000, FwEsp32::SLOT}, newSlot{0x340000, FwEsp32::SLOT};
alignas(4096) static uint8_t original[FwEsp32::SLOT], other[FwEsp32::SLOT];
static uint8_t package[FwEsp32::CAPACITY + FwEsp32::WINDOW + FwEsp32::BITMAP];
static int step, cut, selected, corrupt;
static esp_ota_img_states_t state;
struct Timer {
  void (*callback)(void *);
  uint32_t due;
};
static Timer timeoutTimer, crashTimer;
static int panics;
static void testAbort() { panics++; reboots++; }
static bool fail() { return ++step == cut; }
static int esp_timer_create(esp_timer_create_args_t *t, void **out) {
  Timer *timer = !strcmp(t->name, "fw-trial") ? &timeoutTimer : &crashTimer;
  timer->callback = t->callback;
  *out = timer;
  return 0;
}
static int esp_timer_start_once(void *timer, uint64_t us) {
  static_cast<Timer *>(timer)->due = now + us / 1000;
  return 0;
}
static void esp_timer_stop(void *timer) { static_cast<Timer *>(timer)->callback = nullptr; }
static void esp_restart() { reboots++; }
static esp_partition_t *esp_ota_get_running_partition() { return &oldSlot; }
static esp_partition_t *esp_ota_get_next_update_partition(const esp_partition_t *) { return &newSlot; }
static int esp_ota_get_state_partition(esp_partition_t *, esp_ota_img_states_t *s) { *s = state; return 0; }
static int esp_ota_mark_app_valid_cancel_rollback() {
  if (fail()) return -1;
  state = VALID;
  return 0;
}
static int esp_ota_set_boot_partition(const esp_partition_t *p) {
  assert(p == &newSlot && !selected);
  if (fail() || fail()) return -1; // erase and program alternate otadata record
  selected = 1;
  state = NEW;
  return 0;
}
static int esp_partition_erase_range(const esp_partition_t *p, size_t off, size_t n) {
  assert(p == &newSlot && n == 4096 && off % n == 0 && off + n <= p->size);
  if (fail()) { memset(other + off, 255, n / 2); return -1; }
  memset(other + off, 255, n);
  return 0;
}
static int esp_partition_write(const esp_partition_t *p, size_t off, const void *buf, size_t n) {
  assert(p == &newSlot && off + n <= p->size && off % 4096 == 0);
  if (fail()) { memcpy(other + off, buf, n / 2); return -1; }
  memcpy(other + off, buf, n);
  if (corrupt) other[off] ^= 1;
  return 0;
}
static int esp_partition_read(const esp_partition_t *p, size_t off, void *buf, size_t n) {
  assert(p == &newSlot && off + n <= p->size);
  if (fail()) return -1;
  memcpy(buf, other + off, n);
  return 0;
}
static const uint8_t *bootData;
static size_t bootLength;
static int spi_flash_read(size_t off, void *dst, size_t n) {
  if (off + n > bootLength) return -1;
  memcpy(dst, bootData + off, n);
  return ESP_OK;
}
static int esp_partition_mmap(...) { return -1; }
static void *heap_caps_malloc(size_t, int) { return package; }
static int xTaskCreatePinnedToCore(...) { return -1; }
static void ulTaskNotifyTake(int, int) {}
static void vTaskDelay(int) {}
static void xTaskNotifyGive(void *);
static int esp_image_verify(int, const esp_partition_t *, esp_image_metadata_t *);
#define abort() testAbort()
#include "FwEsp32.cpp"
#undef abort
static int esp_image_verify(int, const esp_partition_t *, esp_image_metadata_t *m) {
  m->image.hash_appended = true;
  m->image_len = FwEsp32::total;
  return fail() ? -1 : 0;
}
static void xTaskNotifyGive(void *) { FwEsp32::work(); FwEsp32::done = true; }
#include "FwUpdate.cpp"
#include "FwCompanion.cpp"

static mesh::MainBoard board;
static FwUpdate fw(board);
extern "C" {
int checkBootloader(const uint8_t *data, size_t n) {
  bootData = data;
  bootLength = n;
  return FwEsp32::bootloaderMatches();
}
void reset(const uint8_t *base, int n, int fault, int flip) {
  assert(n <= (int)sizeof(original));
  fw.~FwUpdate();
  new (&fw) FwUpdate(board);
  memcpy(original, base, n);
  memset(other, 0x55, sizeof(other));
  FwEsp32::stage = package;
  FwEsp32::ring = package + FwEsp32::CAPACITY;
  FwEsp32::task = package;
  FwEsp32::next = &newSlot;
  FwEsp32::base = original;
  FwEsp32::size = n;
  FwEsp32::release();
  SHA256 h;
  h.update(base, n);
  h.finalize(FwEsp32::sha, 32);
  trial = false;
  now = step = selected = reboots = 0;
  battery = 4000;
  corrupt = flip;
  cut = fault;
}
int request(const uint8_t *in, int n, uint8_t *out, int auth) { return fw.companion(in, n, out, auth); }
void command(const char *in, char *out, int remote) { assert(fw.handleCommand(remote, in, out)); }
int binary(const uint8_t *in, int n, uint8_t *out) { return fw.handleBinary(in, n, out, 150); }
void tick(int ms, int mv) { now += ms; battery = mv; fw.loop(); }
int awake() { return FwEsp32::stayAwake(); }
int steps() { return step; }
int chosen() { return selected; }
int matches(const void *data, int n) { return !memcmp(other, data, n); }
void startTrial() {
  reboots = panics = 0;
  state = ESP_OTA_IMG_PENDING_VERIFY;
  assert(verifyRollbackLater() && timeoutTimer.due == now + 180000);
  assert(!FwEsp32::wifi() && !FwEsp32::claim());
}
int panicCount() { return panics; }
int sample(uint32_t ms, int rx) {
  now += ms;
  for (Timer *timer : {&crashTimer, &timeoutTimer}) {
    if (timer->callback && int32_t(now - timer->due) >= 0) timer->callback(nullptr);
  }
  if (!reboots) FwEsp32::tick(rx);
  if (reboots && state == ESP_OTA_IMG_PENDING_VERIFY) state = ABORTED;
  return state;
}
int boot(int rx, int crash) {
  assert(selected && state == NEW);
  startTrial();
  if (crash) esp_restart();
  for (int i = 0; i <= 180 && sample(1000, rx) == ESP_OTA_IMG_PENDING_VERIFY; i++) {}
  return state;
}
}
