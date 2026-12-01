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

TEST(CliPrefix, StripsSpacesAndReflectsPrefixWithBudget) {
  char buf[32] = {};
  char* reply = buf;
  int max_len = 150;
  const char* cmd = "  01| set pin 123456";
  cli_args::stripPrefix(cmd, reply, &max_len);
  EXPECT_STREQ(cmd, "set pin 123456");
  EXPECT_STREQ(buf, "01|");
  EXPECT_EQ(reply, buf + 3);
  EXPECT_EQ(max_len, 147);
}

TEST(CliPrefix, LeadingSpacesWithoutPrefix) {
  char buf[16] = {};
  char* reply = buf;
  int max_len = 150;
  const char* cmd = "   set pin 123456";
  cli_args::stripPrefix(cmd, reply, &max_len);
  EXPECT_STREQ(cmd, "set pin 123456");
  EXPECT_STREQ(buf, "");
  EXPECT_EQ(reply, buf);
  EXPECT_EQ(max_len, 150);
}

TEST(CliPrefix, TinyBudgetDoesNotOverflowOrGoNegative) {
  char buf[4] = {'X', 'X', 'X', 0};
  char* reply = buf;
  int max_len = 2;
  const char* cmd = "01|nodes";
  cli_args::stripPrefix(cmd, reply, &max_len);
  EXPECT_STREQ(cmd, "nodes");
  EXPECT_EQ(reply, buf);
  EXPECT_EQ(max_len, 2);
}

TEST(CliSetPinGate, EnforcesTransportAndLockedBuild) {
  const char* err = nullptr;
  // Local USB (unsecured, not rescue) -> blocked
  EXPECT_FALSE(cli_args::canSetPin(0, false, false, false, &err));
  EXPECT_STREQ(err, "Error: set pin only over paired BLE");

  // Locked CLI rescue -> blocked
  EXPECT_FALSE(cli_args::canSetPin(0, true, true, false, &err));
  EXPECT_STREQ(err, "Error: locked build");

  // Paired BLE -> allowed
  EXPECT_TRUE(cli_args::canSetPin(0, false, true, true, &err));

  // Unlocked CLI rescue -> allowed
  EXPECT_TRUE(cli_args::canSetPin(0, true, false, false, &err));

  // Remote ACL admin (sender_timestamp != 0) -> allowed
  EXPECT_TRUE(cli_args::canSetPin(1763400000u, false, true, false, &err));
}

TEST(CliPagedReply, NeverOverflowsSmallMeshBufferWithPrefix) {
  // Exact mesh CLI size: 150 B reply buffer, 3 B taken by "01|", leaving 147 B.
  char buf[150] = {};
  char* reply = buf;
  int max_len = (int)sizeof(buf);
  const char* cmd = "01|nodes";
  cli_args::stripPrefix(cmd, reply, &max_len);

  char* dp = reply;
  std::string long_line(140, 'A');
  long_line.push_back('\n');
  // 141 B line + 24 B trailer reserve > 147 B -> must refuse even as first line
  EXPECT_FALSE(cli_args::appendLine(dp, reply, max_len, 24, long_line.c_str()));
  EXPECT_EQ(dp, reply);

  std::string short_line(50, 'B');
  short_line.push_back('\n');
  EXPECT_TRUE(cli_args::appendLine(dp, reply, max_len, 24, short_line.c_str()));
  EXPECT_TRUE(cli_args::appendLine(dp, reply, max_len, 24, short_line.c_str()));
  EXPECT_FALSE(cli_args::appendLine(dp, reply, max_len, 24, short_line.c_str()));

  dp += sprintf(dp, "E,2,3");
  *dp = 0;
  EXPECT_LT((size_t)(dp - buf), sizeof(buf));
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
