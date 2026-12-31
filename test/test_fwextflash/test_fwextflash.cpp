// CUSTOM (TeTeHacko): the software SPI driver of the external flash (FwExtFlash.h)
// against a model of the chip that sees nothing but the pins: commands, address order,
// write enable, page wrap, busy time, deep power-down.

#include <cstdint>
#include <cstring>
#include <gtest/gtest.h>
#include <vector>

#define GPIO_PIN_CNF_DIR_Output       1u
#define GPIO_PIN_CNF_DIR_Pos          0
#define GPIO_PIN_CNF_INPUT_Connect    0u
#define GPIO_PIN_CNF_INPUT_Disconnect 1u
#define GPIO_PIN_CNF_INPUT_Pos        1
#define GPIO_PIN_CNF_PULL_Pullup      3u
#define GPIO_PIN_CNF_PULL_Pos         2

namespace {

enum { SCK = 21, CS = 25, MOSI = 20, MISO = 24, WP = 22, HOLD = 23 };

struct Chip { // P25Q16H, SPI mode 0
  std::vector<uint8_t> mem = std::vector<uint8_t>(0x200000, 0xFF);
  bool present = true, asleep = false, write_enabled = false;
  int busy = 0; // status reads until ready
  int bit = 0, count = 0;
  uint8_t in = 0, out = 0xFF, cmd = 0;
  uint32_t addr = 0;
  std::vector<uint8_t> page;
  bool miso = true;

  void select() { bit = count = 0; page.clear(); out = 0xFF; }
  void deselect() {
    if (count == 0 || bit != 0) return;
    if (asleep) { if (cmd == 0xAB) asleep = false; return; }
    if (busy) { ADD_FAILURE_IF(cmd != 0x05); return; }
    if (cmd == 0xB9) asleep = true;
    if (cmd == 0x06) write_enabled = true;
    if (cmd == 0x20 && count == 4 && write_enabled) {
      memset(&mem[addr & 0x1FF000], 0xFF, 4096);
      busy = 40; write_enabled = false;
    }
    if (cmd == 0x02 && count > 4 && write_enabled) {
      for (size_t i = 0; i < page.size(); i++) // wraps inside the 256 B page
        mem[(addr & 0x1FFF00) | ((addr + i) & 0xFF)] &= page[i];
      busy = 10; write_enabled = false;
    }
  }
  static void ADD_FAILURE_IF(bool x) { EXPECT_FALSE(x) << "command while busy"; }
  void byteDone() {
    uint8_t b = in;
    if (count == 0) { cmd = b; addr = 0; }
    else if (count <= 3) addr = addr << 8 | b;
    else if (cmd == 0x02) page.push_back(b);
    count++;
    // what the chip answers during the next byte
    static const uint8_t id[3] = { 0x85, 0x60, 0x15 };
    out = 0xFF;
    if (asleep) return;
    if (cmd == 0x9F && count <= 3) out = id[count - 1];
    if (cmd == 0x05) { out = busy ? 1 : 0; if (busy) busy--; }
    if (cmd == 0x03 && count >= 4) out = mem[(addr + count - 4) & 0x1FFFFF];
  }
  void rise(bool mosi) {
    in = in << 1 | mosi;
    if (++bit == 8) { bit = 0; byteDone(); fresh = true; }
  }
  bool fresh = false;
  void fall() { // the output changes on the falling edge
    miso = out >> 7 & 1;
    out = out << 1 | 1;
  }
} g_chip;

uint32_t g_pins;

void drive(uint32_t next) {
  uint32_t was = g_pins;
  g_pins = next;
  auto high = [](uint32_t v, int p) { return (v >> p & 1) != 0; };
  if (high(was, CS) && !high(next, CS)) g_chip.select();
  if (!high(was, CS) && high(next, CS)) g_chip.deselect();
  if (high(next, CS)) return;
  EXPECT_TRUE(high(next, WP) && high(next, HOLD));
  if (!high(was, SCK) && high(next, SCK)) g_chip.rise(high(next, MOSI));
  if (high(was, SCK) && !high(next, SCK)) g_chip.fall();
}

struct Port {
  struct Set { void operator=(uint32_t m) { drive(g_pins | m); } } OUTSET;
  struct Clear { void operator=(uint32_t m) { drive(g_pins & ~m); } } OUTCLR;
  struct In { operator uint32_t() const { return (g_chip.present ? g_chip.miso : 1) ? 1u << MISO : 0; } } IN;
  uint32_t PIN_CNF[32];
} g_port;

} // namespace

#define NRF_P0 (&g_port)
#include "helpers/FwExtFlash.h"

namespace {

class ExtFlash : public ::testing::Test {
protected:
  void SetUp() override {
    g_chip = Chip();
    g_pins = 1u << CS;
    memset(g_port.PIN_CNF, 0, sizeof(g_port.PIN_CNF));
  }
};

TEST_F(ExtFlash, FindsTheChipEvenAsleep) {
  g_chip.asleep = true;
  EXPECT_TRUE(fwr_ext_open());
  EXPECT_FALSE(g_chip.asleep);
}

TEST_F(ExtFlash, MissingChip) {
  g_chip.present = false;
  EXPECT_FALSE(fwr_ext_open());
}

TEST_F(ExtFlash, CloseSleepsAndReleasesThePins) {
  ASSERT_TRUE(fwr_ext_open());
  fwr_ext_close();
  EXPECT_TRUE(g_chip.asleep);
  EXPECT_TRUE(g_pins >> CS & 1);
  EXPECT_EQ(g_port.PIN_CNF[CS] & 1, 1u); // still driven
  for (int p : { SCK, MOSI, MISO, WP, HOLD })
    EXPECT_EQ(g_port.PIN_CNF[p], 2u) << p; // input, disconnected: the reset value
}

TEST_F(ExtFlash, WritesAcrossPagesAndReadsBack) {
  ASSERT_TRUE(fwr_ext_open());
  std::vector<uint8_t> data(4096), back(4096);
  for (size_t i = 0; i < data.size(); i++)
    data[i] = (uint8_t)(i * 7 + (i >> 8));
  memset(&g_chip.mem[0x123000], 0x00, 4096);
  ASSERT_TRUE(fwr_ext_erase(0x123000));
  EXPECT_EQ(g_chip.mem[0x123FFF], 0xFF);
  ASSERT_TRUE(fwr_ext_write(0x123000, data.data(), 4096));
  EXPECT_EQ(memcmp(&g_chip.mem[0x123000], data.data(), 4096), 0);
  fwr_ext_read(0x123000, back.data(), 4096);
  EXPECT_EQ(back, data);
  // unaligned: split at the page border, no wrap
  ASSERT_TRUE(fwr_ext_erase(0x124000));
  ASSERT_TRUE(fwr_ext_write(0x1240F0, data.data(), 300));
  EXPECT_EQ(memcmp(&g_chip.mem[0x1240F0], data.data(), 300), 0);
}

TEST_F(ExtFlash, ChipThatNeverGetsReady) {
  ASSERT_TRUE(fwr_ext_open());
  g_chip.busy = 1 << 30;
  EXPECT_FALSE(fwx_ready());
}

} // namespace

int main(int argc, char **argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
