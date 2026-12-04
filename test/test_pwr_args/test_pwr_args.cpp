#include <gtest/gtest.h>
#include "helpers/PwrArgs.h"

using S = BatteryPowerSave;

TEST(PwrArgs, U16AcceptsDigitsOnly) {
  uint16_t v = 1;
  EXPECT_TRUE(pwr_args::parseU16("0", &v));
  EXPECT_EQ(v, 0);
  EXPECT_TRUE(pwr_args::parseU16("3300", &v));
  EXPECT_EQ(v, 3300);
  EXPECT_TRUE(pwr_args::parseU16("65535", &v));
  EXPECT_EQ(v, 65535);
  v = 7;
  for (const char* bad : {"", "abc", "33a", "-1", "+3300", " 3300", "3300 ", "3.3", "0x10"}) {
    EXPECT_FALSE(pwr_args::parseU16(bad, &v)) << bad;
  }
  EXPECT_FALSE(pwr_args::parseU16(nullptr, &v));
  EXPECT_EQ(v, 7);   // untouched on failure
}

TEST(PwrArgs, U16RefusesOverflowInsteadOfWrapping) {
  uint16_t v = 7;
  // 69000 in a uint16_t is 3464: a valid-looking threshold nobody typed
  EXPECT_FALSE(pwr_args::parseU16("69000", &v));
  EXPECT_FALSE(pwr_args::parseU16("65536", &v));
  EXPECT_FALSE(pwr_args::parseU16("99999999999999999999", &v));
  EXPECT_EQ(v, 7);
}

TEST(PwrArgs, GuardMvOffIsZeroAndTyposAreErrors) {
  uint16_t v = 1;
  EXPECT_TRUE(pwr_args::parseGuardMv("off", &v));
  EXPECT_EQ(v, 0);
  EXPECT_TRUE(pwr_args::parseGuardMv("3400", &v));
  EXPECT_EQ(v, 3400);
  // atoi("abc") was 0 = guard off; atoi("of") too
  EXPECT_FALSE(pwr_args::parseGuardMv("abc", &v));
  EXPECT_FALSE(pwr_args::parseGuardMv("of", &v));
  EXPECT_FALSE(pwr_args::parseGuardMv("OFF", &v));
  EXPECT_FALSE(pwr_args::parseGuardMv("", &v));
  EXPECT_EQ(v, 3400);
}

TEST(PwrArgs, SavePairOff) {
  uint16_t lo = 1, hi = 1;
  EXPECT_TRUE(pwr_args::parseSavePair("off", &lo, &hi));
  EXPECT_EQ(lo, 0);
  EXPECT_EQ(hi, 0);
  lo = hi = 1;
  EXPECT_TRUE(pwr_args::parseSavePair("  0", &lo, &hi));
  EXPECT_EQ(lo, 0);
  EXPECT_EQ(hi, 0);
}

TEST(PwrArgs, SavePairSingleValueTakesDefaultHysteresis) {
  uint16_t lo = 0, hi = 0;
  EXPECT_TRUE(pwr_args::parseSavePair("3600", &lo, &hi));
  EXPECT_EQ(lo, 3600);
  EXPECT_EQ(hi, 3600 + S::DEFAULT_HYST_MV);
  // clamped to MAX_MV; validate() then decides whether the pair is usable
  EXPECT_TRUE(pwr_args::parseSavePair("4150", &lo, &hi));
  EXPECT_EQ(hi, S::MAX_MV);
}

TEST(PwrArgs, SavePairTwoValues) {
  uint16_t lo = 0, hi = 0;
  EXPECT_TRUE(pwr_args::parseSavePair("3600 3800", &lo, &hi));
  EXPECT_EQ(lo, 3600);
  EXPECT_EQ(hi, 3800);
  EXPECT_TRUE(pwr_args::parseSavePair(" 3600   3800", &lo, &hi));
  EXPECT_EQ(lo, 3600);
  EXPECT_EQ(hi, 3800);
  // the order is not the parser's business: validate() refuses hi <= lo
  EXPECT_TRUE(pwr_args::parseSavePair("3800 3600", &lo, &hi));
  EXPECT_NE(S::validate(lo, hi), nullptr);
}

TEST(PwrArgs, SavePairRefusesJunk) {
  uint16_t lo = 7, hi = 7;
  for (const char* bad : {"", "   ", "abc", "3600x", "3600 abc", "3600 3800 4000", "3600 ",
                          "123456789012 3800", "-3600", "3600 69000"}) {
    EXPECT_FALSE(pwr_args::parseSavePair(bad, &lo, &hi)) << '"' << bad << '"';
  }
  EXPECT_FALSE(pwr_args::parseSavePair(nullptr, &lo, &hi));
}

TEST(PwrArgs, ParsedPairsGoThroughTheSameValidation) {
  uint16_t lo = 0, hi = 0;
  ASSERT_TRUE(pwr_args::parseSavePair("2900", &lo, &hi));
  EXPECT_NE(S::validate(lo, hi), nullptr);   // below MIN_MV
  ASSERT_TRUE(pwr_args::parseSavePair("3600 3620", &lo, &hi));
  EXPECT_NE(S::validate(lo, hi), nullptr);   // hysteresis under MIN_HYST_MV
  ASSERT_TRUE(pwr_args::parseSavePair("3600", &lo, &hi));
  EXPECT_EQ(S::validate(lo, hi), nullptr);
}

TEST(PwrArgs, ManualRadioCommandsThatCanUndoAStage) {
  EXPECT_EQ(pwr_args::touchesAdaptive("set radio.rxgain on"), S::CHANGED_RXGAIN);
  EXPECT_EQ(pwr_args::touchesAdaptive("set radio.rxgain off"), S::CHANGED_RXGAIN);
  EXPECT_EQ(pwr_args::touchesAdaptive("set radio.rxps off"), S::CHANGED_RXPS);
  EXPECT_EQ(pwr_args::touchesAdaptive("set radio.rxps balanced"), S::CHANGED_RXPS);
  EXPECT_EQ(pwr_args::touchesAdaptive("get radio.rxgain"), 0);
  EXPECT_EQ(pwr_args::touchesAdaptive("get radio.rxps"), 0);
  EXPECT_EQ(pwr_args::touchesAdaptive("set pwr.rxgain 3600"), 0);
  EXPECT_EQ(pwr_args::touchesAdaptive("set radio 869.432,62.5,7,5"), 0);
  EXPECT_EQ(pwr_args::touchesAdaptive(nullptr), 0);
}

// The decision NodeMaintenance::pwrTick() makes after such a command: re-apply
// only a stage that is active right now -- an inactive one has nothing to
// enforce, and re-applying it would overwrite the manual setting with the
// pref (= the same thing) or touch RXPS the user configured by hand.
TEST(PwrArgs, OnlyAnActiveStageIsReapplied) {
  S s;
  s.begin(0, 3600, 3750, 0, 0);   // rxgain stage only
  for (int i = 0; i < S::SAMPLES; i++) s.step(3500, false);
  ASSERT_TRUE(s.rxgainActive());
  ASSERT_FALSE(s.rxpsActive());

  uint8_t which = pwr_args::touchesAdaptive("set radio.rxgain on");
  EXPECT_TRUE((which & S::CHANGED_RXGAIN) && s.rxgainActive());
  which = pwr_args::touchesAdaptive("set radio.rxps off");
  EXPECT_FALSE((which & S::CHANGED_RXPS) && s.rxpsActive());

  // the manual command does not reset the stage: it stays active until the
  // battery is back at/above high_mv for SAMPLES readings
  EXPECT_EQ(s.step(3500, false), 0);
  EXPECT_TRUE(s.rxgainActive());
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
