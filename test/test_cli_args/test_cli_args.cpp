#include <gtest/gtest.h>

#include "helpers/CliArgs.h"

using cli_args::parseFloat;
using cli_args::parseInt;

TEST(CliArgsInt, AcceptsWholeNumbersInRange) {
  long v = 0;
  EXPECT_TRUE(parseInt("22", -9, 22, &v));   EXPECT_EQ(v, 22);
  EXPECT_TRUE(parseInt("-9", -9, 22, &v));   EXPECT_EQ(v, -9);
  EXPECT_TRUE(parseInt(" +5 ", -9, 22, &v)); EXPECT_EQ(v, 5);
  EXPECT_TRUE(parseInt("0", 0, 64, &v));     EXPECT_EQ(v, 0);
}

TEST(CliArgsInt, RefusesOutOfRangeAndGarbage) {
  long v = 7;
  EXPECT_FALSE(parseInt("23", -9, 22, &v));
  EXPECT_FALSE(parseInt("-10", -9, 22, &v));
  EXPECT_FALSE(parseInt("300", 0, 64, &v));   // would be 44 in a uint8_t
  EXPECT_FALSE(parseInt("abc", 0, 64, &v));   // atoi() says 0
  EXPECT_FALSE(parseInt("", 0, 64, &v));
  EXPECT_FALSE(parseInt("12abc", 0, 64, &v));
  EXPECT_FALSE(parseInt("1.5", 0, 64, &v));
  EXPECT_FALSE(parseInt("-", 0, 64, &v));
  EXPECT_FALSE(parseInt(nullptr, 0, 64, &v));
  EXPECT_EQ(v, 7);   // untouched on failure
}

TEST(CliArgsFloat, AcceptsDecimalsInRange) {
  float f = 0;
  EXPECT_TRUE(parseFloat("869.432", 150, 2500, &f)); EXPECT_FLOAT_EQ(f, 869.432f);
  EXPECT_TRUE(parseFloat("-12.5", -90, 90, &f));     EXPECT_FLOAT_EQ(f, -12.5f);
  EXPECT_TRUE(parseFloat(".5", 0, 2, &f));           EXPECT_FLOAT_EQ(f, 0.5f);
  EXPECT_TRUE(parseFloat("2", 0, 2, &f));            EXPECT_FLOAT_EQ(f, 2.0f);
  EXPECT_TRUE(parseFloat("3. ", 0, 9, &f));          EXPECT_FLOAT_EQ(f, 3.0f);
}

TEST(CliArgsFloat, RefusesNanInfExponentAndGarbage) {
  float f = 1;
  EXPECT_FALSE(parseFloat("nan", -1e9f, 1e9f, &f));
  EXPECT_FALSE(parseFloat("inf", -1e9f, 1e9f, &f));
  EXPECT_FALSE(parseFloat("1e3", 0, 1e9f, &f));
  EXPECT_FALSE(parseFloat("abc", 0, 2500, &f));
  EXPECT_FALSE(parseFloat("", 0, 2500, &f));
  EXPECT_FALSE(parseFloat(".", 0, 2500, &f));
  EXPECT_FALSE(parseFloat("869,4", 150, 2500, &f));
  EXPECT_FALSE(parseFloat("100", 150, 2500, &f));
  EXPECT_FALSE(parseFloat("91", -90, 90, &f));
  EXPECT_EQ(f, 1);
}
int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
