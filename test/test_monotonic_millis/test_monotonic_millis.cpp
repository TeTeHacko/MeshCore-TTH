// MonotonicMillis (upstream PR #3595): on the Adafruit nRF52 core millis() is
// tick2ms() of a 32-bit tick counter at 1024 Hz, so it wraps at 4,194,304,000 ms
// (48.5 days), not at 2^32 ms. Elapsed time measured as a uint32 difference of
// millis() gains 100,663,296 ms (27 h 57 m 43 s) at that wrap.

#include <gtest/gtest.h>
#include <cstdint>

#define NRF52_PLATFORM 1
#define NO_RETAINED_CLOCK 1
#define configTICK_RATE_HZ 1024

static uint32_t g_ticks = 0;
static uint32_t xTaskGetTickCount() { return g_ticks; }
// What the Adafruit core does: tick2ms() in 64 bits, truncated to uint32_t.
static uint32_t nrfMillis() { return (uint32_t)(((uint64_t)g_ticks * 1000) / configTICK_RATE_HZ); }

// StdRNG in the same header wants the Arduino RNG API.
static void randomSeed(long) {}
static long random(long lo, long) { return lo; }

#include "helpers/ArduinoHelpers.h"

namespace {

const uint64_t PHANTOM_MS = 100663296ULL;   // 2^32 - 4,194,304,000

void advance(uint64_t ticks, MonotonicMillis& m, uint64_t& old_acc, uint32_t& old_prev) {
  // step in loop()-sized chunks, as the firmware calls update()/tick()
  while (ticks) {
    uint32_t step = ticks > 1024 * 60 ? 1024 * 60 : (uint32_t)ticks;
    g_ticks += step;
    ticks -= step;
    m.update();
    uint32_t now = nrfMillis();          // the old code: uptime_millis += now - last_millis
    old_acc += (uint32_t)(now - old_prev);
    old_prev = now;
  }
}

}  // namespace

TEST(MonotonicMillis, OldArithmeticGainsAPhantom28HoursAtTheTickWrap) {
  g_ticks = 0xFFFF0000u;   // 64 s worth of ticks before the 32-bit tick wrap
  MonotonicMillis m;
  uint64_t old_acc = 0;
  uint32_t old_prev = nrfMillis();
  advance(0x20000u, m, old_acc, old_prev);   // 128 s, across the wrap

  EXPECT_EQ(m.getMillis(), 128000u);
  EXPECT_EQ(old_acc, 128000u + PHANTOM_MS);   // the bug being fixed, reproduced
}

TEST(MonotonicMillis, ExactOverFiftyDaysFromBoot) {
  g_ticks = 0;
  MonotonicMillis m;
  uint64_t old_acc = 0;
  uint32_t old_prev = nrfMillis();
  uint64_t fifty_days = 50ull * 86400ull * 1024ull;   // 4.42e9 ticks: crosses the millis() wrap at 48.5 d
  advance(fifty_days, m, old_acc, old_prev);

  EXPECT_EQ(m.getMillis(), 50ull * 86400ull * 1000ull);
}

TEST(MonotonicMillis, ResetStartsFromZero) {
  g_ticks = 12345;
  MonotonicMillis m;
  g_ticks += 2048; m.update();
  EXPECT_EQ(m.getMillis(), 2000u);
  m.reset();
  g_ticks += 1024; m.update();
  EXPECT_EQ(m.getMillis(), 1000u);
}

TEST(VolatileRTCClock, DoesNotJumpAcrossTheTickWrap) {
  g_ticks = 0xFFFF0000u;
  VolatileRTCClock clk;
  clk.setCurrentTime(1765000000);
  for (int i = 0; i < 128; i++) { g_ticks += 1024; clk.tick(); }
  EXPECT_EQ(clk.getCurrentTime(), 1765000000u + 128u);
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
