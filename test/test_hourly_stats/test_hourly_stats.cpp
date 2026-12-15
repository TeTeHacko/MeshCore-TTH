#include <gtest/gtest.h>

#include <string>

#include "helpers/HourlyStats.h"

using namespace hourly;

namespace {

const uint32_t T0 = 1797354000;   // 15/12/2026 17:00 UTC (hour 499265)

Counters c(uint32_t rx, uint32_t tx = 0, uint32_t txair_ms = 0) {
  Counters k{};
  k.v[RX] = rx;
  k.v[TX] = tx;
  k.v[TXAIR] = txair_ms;
  return k;
}

std::string fmt(const HourlyStats& h, int field, uint32_t now, int max_len = 1000) {
  char buf[1100];
  h.format(buf, max_len, field, now);
  return buf;
}

}  // namespace

TEST(HourlyStats, GarbageStoreIsCleared) {
  Store s;
  memset(&s, 0xA5, sizeof(s));
  HourlyStats h;
  EXPECT_FALSE(h.begin(&s));
  EXPECT_EQ(s.magic, MAGIC);
  EXPECT_EQ(fmt(h, RX, T0), "rx 15/12 17h: -,-,-,-,-,-,-,-,-,-,-,-,-,-,-,-,-,-,-,-,-,-,-,-");
}

TEST(HourlyStats, DeltasGoToTheirHour) {
  Store s;
  HourlyStats h;
  h.begin(&s);
  h.update(T0, c(10, 2, 1500));          // since boot
  h.update(T0 + 60, c(15, 3, 2400));     // +5 rx, +1 tx, +0.9 s
  h.update(T0 + 3600, c(40, 3, 2400));   // next hour: +25 rx
  EXPECT_EQ(fmt(h, RX, T0 + 3600).substr(0, 22), "rx 15/12 18h: 25,15,-,");
  EXPECT_EQ(fmt(h, TX, T0 + 3600).substr(0, 20), "tx 15/12 18h: 0,3,-,");
  EXPECT_EQ(fmt(h, TXAIR, T0 + 3600).substr(0, 23), "txair 15/12 18h: 0,2,-,");   // 2.4 s rounds to 2
}

TEST(HourlyStats, HourWithoutDataIsADash) {
  Store s;
  HourlyStats h;
  h.begin(&s);
  h.update(T0, c(1));
  h.update(T0 + 3 * 3600, c(4));   // node "off" for two hours in between
  EXPECT_EQ(fmt(h, RX, T0 + 3 * 3600).substr(0, 23), "rx 15/12 20h: 3,-,-,1,-");
}

TEST(HourlyStats, SurvivesWarmResetAndCountsFromBoot) {
  Store s;
  {
    HourlyStats h;
    h.begin(&s);
    h.update(T0, c(100));
  }
  HourlyStats after;            // reboot: counters restart at 0, store kept
  EXPECT_TRUE(after.begin(&s));
  after.update(T0 + 120, c(7));
  EXPECT_EQ(fmt(after, RX, T0 + 120).substr(0, 18), "rx 15/12 17h: 107,");
}

TEST(HourlyStats, ClearedCountersRestartFromZero) {
  Store s;
  HourlyStats h;
  h.begin(&s);
  h.update(T0, c(50));
  h.update(T0 + 60, c(3));   // `clear stats`: counter went down
  EXPECT_EQ(fmt(h, RX, T0 + 60).substr(0, 17), "rx 15/12 17h: 53,");
}

TEST(HourlyStats, UnsetClockBooksNothingUntilSet) {
  Store s;
  HourlyStats h;
  h.begin(&s);
  h.update(1715000000, c(20));   // May 2024: VolatileRTCClock before sync
  EXPECT_EQ(fmt(h, RX, 1715000000), "no data yet: the clock is not set");
  h.update(T0, c(30));           // clock set: all 30 since boot land here
  EXPECT_EQ(fmt(h, RX, T0).substr(0, 17), "rx 15/12 17h: 30,");
}

TEST(HourlyStats, ClockGoingBackStaysInNewestBucket) {
  Store s;
  HourlyStats h;
  h.begin(&s);
  h.update(T0 + 3600, c(5));
  h.update(T0, c(8));   // clock stepped back an hour
  EXPECT_EQ(fmt(h, RX, T0 + 3600).substr(0, 16), "rx 15/12 18h: 8,");
}

TEST(HourlyStats, RingKeepsTheLast24Hours) {
  Store s;
  HourlyStats h;
  h.begin(&s);
  for (uint32_t i = 0; i < 30; i++) h.update(T0 + i * 3600, c(i + 1));   // +1 every hour
  std::string out = fmt(h, RX, T0 + 29 * 3600);
  EXPECT_EQ(out.substr(out.find(':')), ": 1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1");
}

TEST(HourlyStats, ShortReplyStopsBetweenNumbers) {
  Store s;
  HourlyStats h;
  h.begin(&s);
  for (uint32_t i = 0; i < 24; i++) h.update(T0 + i * 3600, c(12345 * (i + 1)));
  char buf[64];
  int n = h.format(buf, 40, RX, T0 + 23 * 3600);
  EXPECT_LT(n, 40);
  std::string out(buf);
  EXPECT_EQ(out, "rx 16/12 16h: 12345,12345,12345,12345");   // no half number at the end
}

TEST(HourlyStats, AllFieldsTable) {
  Store s;
  HourlyStats h;
  h.begin(&s);
  h.update(T0, c(4, 1));
  std::string out = fmt(h, -1, T0);
  EXPECT_EQ(out.substr(0, 38), "UTC 15/12 17h, newest first\nrx: 4,-,-,");
  EXPECT_NE(out.find("\nrxair: 0,-"), std::string::npos);
}

TEST(HourlyStats, FieldNames) {
  EXPECT_EQ(fieldIndex("txto"), TXTO);
  EXPECT_EQ(fieldIndex("nope"), -1);
}

TEST(HourlyStats, UtcDate) {
  int d, m, hr;
  utcDayMonthHour(1709251199, &d, &m, &hr);   // 29/2/2024 23:59:59
  EXPECT_EQ(d, 29); EXPECT_EQ(m, 2); EXPECT_EQ(hr, 23);
  utcDayMonthHour(1735689600, &d, &m, &hr);   // 1/1/2025 00:00
  EXPECT_EQ(d, 1); EXPECT_EQ(m, 1); EXPECT_EQ(hr, 0);
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
