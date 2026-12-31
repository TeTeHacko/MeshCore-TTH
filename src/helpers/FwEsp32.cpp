#if defined(FW_OTA) && defined(ESP32_PLATFORM)
#include "FwEsp32.h"
#include <Arduino.h>
#include <SHA256.h>
#include <esp_ota_ops.h>
#include <esp_image_format.h>
#include <esp_timer.h>
#include <atomic>

#ifndef CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE
#error "Signed ESP32 OTA requires bootloader rollback"
#endif

static esp_timer_handle_t deadline;
static bool trial, tracking;
static uint32_t firstRx, lastRx, lastLoop;

// Arduino 2.0.17 otherwise marks the application valid before setup().
extern "C" bool verifyRollbackLater() {
  esp_ota_img_states_t state;
  if (esp_ota_get_state_partition(esp_ota_get_running_partition(), &state) == ESP_OK &&
      state == ESP_OTA_IMG_PENDING_VERIFY) {
    trial = true;
    tracking = false;
    esp_timer_create_args_t timer = {};
    timer.callback = [](void *) { esp_restart(); };
    timer.name = "fw-trial";
    if (esp_timer_create(&timer, &deadline) != ESP_OK ||
        esp_timer_start_once(deadline, 180000000ULL) != ESP_OK) esp_restart();
#if FW_OTA_TEST_CRASH
    // Bench only. Schedule from the trial hook so setup time also counts.
#if FW_OTA_TEST_CRASH_DELAY_S
    static_assert(FW_OTA_TEST_CRASH_DELAY_S > 0 && FW_OTA_TEST_CRASH_DELAY_S < 60,
                  "Test panic must precede trial confirmation");
    esp_timer_handle_t panicTimer;
    timer.callback = [](void *) { abort(); };
    timer.name = "fw-crash";
    if (esp_timer_create(&timer, &panicTimer) != ESP_OK ||
        esp_timer_start_once(panicTimer, FW_OTA_TEST_CRASH_DELAY_S * 1000000ULL) != ESP_OK) abort();
#else
    abort();
#endif
#endif
  }
  return true;
}

namespace FwEsp32 {
uint8_t *stage, *ring;
const uint8_t *base;
uint32_t size;
uint8_t sha[32];
static const esp_partition_t *next;
static TaskHandle_t task;
static void (*work)();
static std::atomic<bool> done;
static bool active, web;
static uint8_t page[4096];
static uint32_t pos, total;
static bool failed;

static bool bootloaderMatches() {
  // espressif32 6.11.0 / XIAO S3, see docs/esp32-ota.md. An app-only
  // install cannot change a different bootloader into a rollback loader.
  static const uint8_t expected[] = {
    0x17,0x76,0xe4,0xdd,0x89,0x6a,0x69,0xd0,0xa5,0xc2,0xe7,0x99,0x57,0xb0,0xe2,0xa8,
    0x8a,0xa4,0x12,0x9b,0x13,0x81,0xd6,0x47,0x86,0x83,0x51,0x5a,0x1f,0x6a,0xf3,0x43
  };
  SHA256 hash;
  for (uint32_t off = 0; off < 15104; off += sizeof(page)) {
    uint32_t n = min((uint32_t)sizeof(page), 15104u - off);
    if (spi_flash_read(off, page, n) != ESP_OK) return false;
    hash.update(page, n);
  }
  uint8_t digest[32];
  hash.finalize(digest, 32);
  return memcmp(expected, digest, 32) == 0;
}

static uint32_t imageSize(const esp_partition_t *partition) {
  esp_image_metadata_t meta = {};
  esp_partition_pos_t loc = {partition->address, partition->size};
  if (esp_image_verify(ESP_IMAGE_VERIFY, &loc, &meta) != ESP_OK || !meta.image.hash_appended) return 0;
  return meta.image_len;
}

static void worker(void *) {
  for (;;) {
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    work();
    done.store(true);
  }
}

void begin() {
  const esp_partition_t *running = esp_ota_get_running_partition();
  if (!running) return;
  next = esp_ota_get_next_update_partition(running);
  if (!next || running->size != SLOT || next->size != SLOT ||
      !((running->address == 0x10000 && next->address == 0x340000) ||
        (running->address == 0x340000 && next->address == 0x10000)) || !bootloaderMatches()) return;
  size = imageSize(running);
  const void *ptr;
  static spi_flash_mmap_handle_t mapping;
  if (!size || esp_partition_mmap(running, 0, SLOT, SPI_FLASH_MMAP_DATA, &ptr, &mapping) != ESP_OK) return;
  base = (const uint8_t *)ptr;
  SHA256 hash;
  hash.update(base, size);
  hash.finalize(sha, 32);
  stage = (uint8_t *)heap_caps_malloc(CAPACITY + WINDOW + BITMAP, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!stage) return;
  ring = stage + CAPACITY;
  if (xTaskCreatePinnedToCore(worker, "fw-write", 8192, nullptr, 1, &task, 0) != pdPASS) task = nullptr;
}

void tick(bool rx) {
  if (!trial) return;
  uint32_t now = millis();
  // A short transmission can leave RX. A stalled loop or a longer
  // interruption starts a fresh observation window, even on return to RX.
  if (tracking && (now - lastLoop > 2000 || now - lastRx > 3000)) tracking = false;
  lastLoop = now;
  if (!rx || !task) return;
  lastRx = now;
  if (!tracking) {
    firstRx = now;
    tracking = true;
  }
  if (now - firstRx >= 60000) {
    if (esp_ota_mark_app_valid_cancel_rollback() != ESP_OK) esp_restart();
    esp_timer_stop(deadline);
    trial = false;
  }
}

bool pending() { return trial; }

// A repeater may otherwise light-sleep for 30 s between two battery
// samples or while the writer is running. A lost session must not keep
// a solar node awake indefinitely.
static uint32_t lastActivity;
void activity() { lastActivity = millis(); }
bool stayAwake() { return trial || (active && (uint32_t)(millis() - lastActivity) < 30000); }
bool available() { return task && !trial && !web; }
bool wifi() {
  if (active || trial) return false;
  web = true;
  return true;
}
bool claim() {
  if (!available()) return false;
  active = true;
  return true;
}
void release() { active = false; }

void submit(void (*job)()) {
  work = job;
  done.store(false);
  xTaskNotifyGive(task);
}
bool finished() { return done.load(); }

void startImage(uint32_t length) {
  pos = 0;
  total = length;
  failed = !length || length > SLOT;
}

void append(void *, const uint8_t *data, uint32_t length) {
  if (failed || length > total - pos) {
    failed = true;
    return;
  }
  while (length) {
    uint32_t used = pos % sizeof(page);
    uint32_t n = min(length, (uint32_t)sizeof(page) - used);
    memcpy(page + used, data, n);
    data += n;
    pos += n;
    length -= n;
    used += n;
    if (used == sizeof(page) || pos == total) {
      // Only internal RAM is accessible when the flash cache is disabled.
      if (esp_partition_erase_range(next, pos - used, sizeof(page)) != ESP_OK ||
          esp_partition_write(next, pos - used, page, used) != ESP_OK) {
        failed = true;
        return;
      }
      vTaskDelay(1);
    }
  }
}

bool finishImage(const uint8_t expected[32]) {
  if (failed || pos != total || imageSize(next) != total) return false;
  SHA256 hash;
  for (uint32_t off = 0; off < total; off += sizeof(page)) {
    uint32_t n = min((uint32_t)sizeof(page), total - off);
    if (esp_partition_read(next, off, page, n) != ESP_OK) return false;
    hash.update(page, n);
    if (!(off % 65536)) vTaskDelay(1);
  }
  uint8_t digest[32];
  hash.finalize(digest, 32);
  return memcmp(digest, expected, 32) == 0;
}

bool select() {
  return active && available() && esp_ota_set_boot_partition(next) == ESP_OK;
}
}
#endif
