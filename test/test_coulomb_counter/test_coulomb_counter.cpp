// CUSTOM (TeTeHacko): CoulombCounter (INA226 charge counter, `sensor set ina.coulomb 1`)
#include <gtest/gtest.h>

#include "helpers/sensors/CoulombCounter.h"

TEST(CoulombCounter, SplitsDrawnAndCharged) {
  CoulombCounter c;
  // 9 mA drawn for one hour in ~8.6 s steps, then 200 mA charging for 30 min
  for (int i = 0; i < 3600000 / 8600; i++) c.add(9000, 8600);
  for (int i = 0; i < 1800000 / 8600; i++) c.add(-200000, 8600);
  EXPECT_NEAR(9000, (int)c.outUah(), 100);      // ~9 mAh, the last partial step not reached
  EXPECT_NEAR(100000, (int)c.inUah(), 1000);    // ~100 mAh
  EXPECT_EQ(-200000, c.last_ua);
}

TEST(CoulombCounter, GapIsNotExtrapolated) {
  CoulombCounter c;
  c.add(10000, 3600000);   // an hour without reads: not counted
  EXPECT_EQ(0u, c.outUah());
  c.add(10000, 0);         // first sample after start
  EXPECT_EQ(0u, c.outUah());
  c.add(3600000, 1000);    // 3.6 A for 1 s = 1000 uAh
  EXPECT_EQ(1000u, c.outUah());
}

TEST(CoulombCounter, AYearAtTenMilliampsAndSaturation) {
  CoulombCounter c;
  for (long i = 0; i < 365L * 24 * 3600 / 9; i++) c.add(10000, 9000);   // a year, 10 mA
  EXPECT_NEAR(87600.0e3, (double)c.outUah(), 100.0e3);                   // 87.6 Ah
  c.out_uams = 0xFFFFFFFFFFFFULL * 3600000ULL;                            // far past 4295 Ah
  EXPECT_EQ(0xFFFFFFFFu, c.outUah());
}

TEST(CoulombCounter, Reset) {
  CoulombCounter c;
  c.add(5000, 8600);
  c.reset();
  EXPECT_EQ(0u, c.outUah());
  EXPECT_EQ(0u, c.samples);
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
