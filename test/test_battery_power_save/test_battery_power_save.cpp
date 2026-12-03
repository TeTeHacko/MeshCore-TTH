#include <gtest/gtest.h>
#include "helpers/BatteryPowerSave.h"

using S = BatteryPowerSave;

TEST(BatteryPowerSave, OffNeverChanges) {
  S s;
  s.begin(0, 0, 0, 0, 0);
  for (int i = 0; i < 20; i++) {
    EXPECT_EQ(s.step(3000, false), 0);
  }
  EXPECT_FALSE(s.rxgainActive());
  EXPECT_FALSE(s.rxpsActive());
}

TEST(BatteryPowerSave, ActivatesAndRestoresWithHysteresis) {
  S s;
  s.begin(0, 3600, 3750, 3700, 3850);

  // Two samples below 3600: not yet active
  EXPECT_EQ(s.step(3550, false), 0);
  EXPECT_EQ(s.step(3550, false), 0);
  EXPECT_FALSE(s.rxgainActive());
  EXPECT_FALSE(s.rxpsActive());

  // Third sample: both activate
  EXPECT_EQ(s.step(3550, false), S::CHANGED_RXGAIN | S::CHANGED_RXPS);
  EXPECT_TRUE(s.rxgainActive());
  EXPECT_TRUE(s.rxpsActive());

  // Inside hysteresis bands: stay active
  for (int i = 0; i < 5; i++) {
    EXPECT_EQ(s.step(3749, false), 0);
  }
  EXPECT_TRUE(s.rxgainActive());
  EXPECT_TRUE(s.rxpsActive());

  // Above rxgain high (3750) but below rxps high (3850): only rxgain restores after 3 samples
  EXPECT_EQ(s.step(3760, false), 0);
  EXPECT_EQ(s.step(3760, false), 0);
  EXPECT_EQ(s.step(3760, false), S::CHANGED_RXGAIN);
  EXPECT_FALSE(s.rxgainActive());
  EXPECT_TRUE(s.rxpsActive());

  // Above rxps high (3850): rxps restores after 3 samples
  EXPECT_EQ(s.step(3850, false), 0);
  EXPECT_EQ(s.step(3850, false), 0);
  EXPECT_EQ(s.step(3850, false), S::CHANGED_RXPS);
  EXPECT_FALSE(s.rxpsActive());
}

TEST(BatteryPowerSave, SingleSampleResetPreventsChatter) {
  S s;
  s.begin(0, 3600, 3750, 0, 0);

  EXPECT_EQ(s.step(3500, false), 0);
  EXPECT_EQ(s.step(3500, false), 0);
  EXPECT_EQ(s.rxgainCount(), 2);

  // One reading at/above low_mv resets the streak
  EXPECT_EQ(s.step(3600, false), 0);
  EXPECT_EQ(s.rxgainCount(), 0);
  EXPECT_FALSE(s.rxgainActive());

  // Need full SAMPLES again
  EXPECT_EQ(s.step(3500, false), 0);
  EXPECT_EQ(s.step(3500, false), 0);
  EXPECT_EQ(s.step(3500, false), S::CHANGED_RXGAIN);
  EXPECT_TRUE(s.rxgainActive());

  // Same for restore: one dip resets restore streak
  EXPECT_EQ(s.step(3800, false), 0);
  EXPECT_EQ(s.step(3800, false), 0);
  EXPECT_EQ(s.step(3740, false), 0);
  EXPECT_EQ(s.rxgainCount(), 0);
  EXPECT_TRUE(s.rxgainActive());
}

TEST(BatteryPowerSave, AdcGlitchAndNoCell3v3PinIgnored) {
  S s;
  s.begin(0, 3600, 3750, 3700, 3850);

  // Board powered via 3V3 pin with no cell attached (~120-150 mV) or ADC glitch (<2500 mV)
  for (int i = 0; i < 10; i++) {
    EXPECT_EQ(s.step(120, false), 0);
    EXPECT_EQ(s.step(150, false), 0);
    EXPECT_EQ(s.step(2499, false), 0);
  }
  EXPECT_FALSE(s.rxgainActive());
  EXPECT_FALSE(s.rxpsActive());
  EXPECT_EQ(s.rxgainCount(), 0);

  // Glitch mid-streak neither counts nor resets the streak
  EXPECT_EQ(s.step(3500, false), 0);
  EXPECT_EQ(s.step(0, false), 0);
  EXPECT_EQ(s.step(120, false), 0);
  EXPECT_EQ(s.rxgainCount(), 1);
  EXPECT_EQ(s.step(3500, false), 0);
  EXPECT_EQ(s.step(3500, false), S::CHANGED_RXGAIN | S::CHANGED_RXPS);
  EXPECT_TRUE(s.rxgainActive());
}

TEST(BatteryPowerSave, ExternalPowerImmediatelyReleasesSaving) {
  S s;
  s.begin(0, 3600, 3750, 3700, 3850);

  for (int i = 0; i < S::SAMPLES; i++) s.step(3500, false);
  EXPECT_TRUE(s.rxgainActive());
  EXPECT_TRUE(s.rxpsActive());

  // Plugging in USB releases both stages on the very first poll
  EXPECT_EQ(s.step(3500, true), S::CHANGED_RXGAIN | S::CHANGED_RXPS);
  EXPECT_FALSE(s.rxgainActive());
  EXPECT_FALSE(s.rxpsActive());
  EXPECT_EQ(s.step(3500, true), 0);
}

TEST(BatteryPowerSave, DisablingActiveStageReportsChange) {
  S s;
  s.begin(0, 3600, 3750, 3700, 3850);

  for (int i = 0; i < S::SAMPLES; i++) s.step(3500, false);
  EXPECT_TRUE(s.rxgainActive());
  EXPECT_TRUE(s.rxpsActive());

  EXPECT_EQ(s.setRxgain(0, 0), S::CHANGED_RXGAIN);
  EXPECT_FALSE(s.rxgainActive());
  EXPECT_TRUE(s.rxpsActive());

  // Disabling again is a no-op
  EXPECT_EQ(s.setRxgain(0, 0), 0);

  EXPECT_EQ(s.setRxps(0, 0), S::CHANGED_RXPS);
  EXPECT_FALSE(s.rxpsActive());
}

TEST(BatteryPowerSave, PollRespectsCheckMsAndMillisWrap) {
  S s;
  uint32_t start = 0xFFFFFFFFu - S::CHECK_MS;
  s.begin(start, 3600, 3750, 0, 0);

  // Not due yet
  EXPECT_EQ(s.poll(start + S::CHECK_MS - 1, 3500, false), 0);
  EXPECT_EQ(s.rxgainCount(), 0);

  // Three intervals across uint32_t wrap
  EXPECT_EQ(s.poll(start + 1 * S::CHECK_MS, 3500, false), 0);
  EXPECT_EQ(s.poll(start + 2 * S::CHECK_MS, 3500, false), 0);
  EXPECT_EQ(s.poll(start + 3 * S::CHECK_MS, 3500, false), S::CHANGED_RXGAIN);
  EXPECT_TRUE(s.rxgainActive());
}

TEST(BatteryPowerSave, ValidateAndDefaultHigh) {
  EXPECT_EQ(S::validate(0, 0), nullptr);
  EXPECT_EQ(S::validate(3600, 3750), nullptr);
  EXPECT_EQ(S::validate(3600, 3650), nullptr);   // exact MIN_HYST_MV
  EXPECT_NE(S::validate(3600, 0), nullptr);      // missing high
  EXPECT_NE(S::validate(0, 3750), nullptr);      // missing low
  EXPECT_NE(S::validate(3600, 3649), nullptr);   // hysteresis too small
  EXPECT_NE(S::validate(3600, 3600), nullptr);
  EXPECT_NE(S::validate(2999, 3200), nullptr);
  EXPECT_NE(S::validate(3600, 4201), nullptr);

  EXPECT_EQ(S::defaultHigh(0), 0);
  EXPECT_EQ(S::defaultHigh(3600), 3750);
  EXPECT_EQ(S::defaultHigh(4100), 4200);
  EXPECT_EQ(S::validate(4100, S::defaultHigh(4100)), nullptr);
  EXPECT_NE(S::validate(4160, S::defaultHigh(4160)), nullptr);  // clamped gap < 50 mV
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
