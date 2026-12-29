// CUSTOM (TeTeHacko): `fw apply` rewrites the bootloader settings page. Power
// is cut after every word; the model of the bootloader's boot decision
// (bootloader_app_is_valid, 0.11.0) must never reach its HardFault.

#include "helpers/FwSettings.h"

#include <cstring>
#include <gtest/gtest.h>
#include <utility>
#include <vector>

namespace {

constexpr uint32_t ADDR = 0xFF000;
constexpr uint32_t PAGE = 4096;
constexpr uint32_t APP_REGION = 0xF4000 - 0x27000; // a longer CRC runs off the flash
constexpr uint16_t NEW_CRC = 0x70F5;
constexpr uint32_t NEW_SIZE = 482116;

enum Boot { OLD_APP, DFU, HARDFAULT };

// the application is not touched while the settings page is being written
Boot boot(const uint8_t *page) {
  uint32_t w0, size;
  memcpy(&w0, page, 4);
  memcpy(&size, page + 8, 4);
  uint16_t bank0 = w0 & 0xFFFF, crc = w0 >> 16;
  if (bank0 == 0xFFFF) return OLD_APP; // erased page: the vector table is enough
  if (bank0 != 0x0001) return DFU;
  if (crc == 0) return OLD_APP; // unchecked
  if (size > APP_REGION) return HARDFAULT;
  return DFU; // the old image does not match the new CRC
}

std::vector<uint8_t> new_page() {
  std::vector<uint8_t> p(PAGE, 0xFF);
  uint32_t w0 = 0x0001u | ((uint32_t)NEW_CRC << 16);
  uint32_t w1 = 0xFFFF00FFu, w2 = NEW_SIZE, w3 = 0;
  memcpy(&p[0], &w0, 4);
  memcpy(&p[4], &w1, 4);
  memcpy(&p[8], &w2, 4);
  memcpy(&p[12], &w3, 4);
  return p;
}

std::vector<std::pair<uint32_t, uint32_t>> g_log; // word writes, in order

void record(uint32_t addr, const uint8_t *src, uint32_t len) {
  for (uint32_t i = 0; i < len; i += 4) {
    uint32_t w;
    memcpy(&w, src + i, 4);
    g_log.push_back({ addr + i, w });
  }
}

std::vector<uint8_t> after(size_t words) {
  std::vector<uint8_t> flash(PAGE, 0xFF);
  for (size_t i = 0; i < words; i++)
    memcpy(&flash[g_log[i].first - ADDR], &g_log[i].second, 4);
  return flash;
}

TEST(FwSettings, PowerCutAfterAnyWordNeverBricks) {
  g_log.clear();
  std::vector<uint8_t> page = new_page();
  fwu_write_settings(record, ADDR, page.data(), PAGE);
  ASSERT_EQ(g_log.size(), PAGE / 4); // every word, each once
  for (size_t k = 0; k < g_log.size(); k++)
    ASSERT_EQ(boot(after(k).data()), OLD_APP) << "cut after " << k << " words";
  EXPECT_EQ(boot(after(g_log.size()).data()), DFU);
  EXPECT_EQ(after(g_log.size()), page);
  EXPECT_EQ(g_log.back().first, ADDR); // word 0 last
}

TEST(FwSettings, HalfWrittenWordZeroNeverBricks) {
  std::vector<uint8_t> page = new_page();
  for (uint32_t w0 : { 0xFFFF0001u, ((uint32_t)NEW_CRC << 16) | 0xFFFFu }) {
    memcpy(&page[0], &w0, 4);
    EXPECT_NE(boot(page.data()), HARDFAULT) << std::hex << w0;
  }
}

} // namespace

int main(int argc, char **argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
