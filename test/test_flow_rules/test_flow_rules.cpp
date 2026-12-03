#include <gtest/gtest.h>
#include <string>
#include "helpers/FlowRules.h"

static FlowRule R(uint8_t kind, const char* hex, uint8_t mode = FLOW_BLOCK, uint16_t secs = 0, bool au = false,
                  uint32_t expires = 0, uint32_t remain = 0) {
  FlowRule r;
  memset(&r, 0, sizeof(r));
  r.kind = kind;
  r.klen = flowParseHex(hex, strlen(hex), r.key, FLOW_KEY_MAX);
  r.mode = mode; r.secs = secs; r.flags = au ? FLOW_FLAG_AUTO : 0; r.expires = expires; r.remain = remain;
  return r;
}

static const uint32_t T0 = 1800000000UL;   // valid clock

// ── CRC / canonical form / vectors ───────────────────────────────────────────

TEST(FlowCrc, CheckValue) {
  const uint8_t d[] = {'1','2','3','4','5','6','7','8','9'};
  EXPECT_EQ(0x29B1, flowCrc16(0xFFFF, d, 9));
}

TEST(FlowCrc, VectorsMatchPythonReference) {   // test/vectors/flow_rules_vectors.json
  FlowTable t;
  EXPECT_EQ(FLOW_OK, t.add(R('c', "43"), 0));
  int c; EXPECT_EQ(0xCE67, t.crc(false, &c)); EXPECT_EQ(1, c);
  EXPECT_EQ(0xFFFF, t.crc(true, &c)); EXPECT_EQ(0, c);

  FlowTable u;   // insertion order differs from the sorted order
  u.add(R('p', "c420"), 0); u.add(R('c', "43", FLOW_THROTTLE, 60), 0); u.add(R('a', "11223344", FLOW_DRY), 0);
  u.add(R('r', "1a2b"), 0); u.add(R('r', "1a2b3c4d"), 0); u.add(R('n', "99"), 0);
  EXPECT_EQ(0x7592, u.crc(false, &c)); EXPECT_EQ(6, c);
  EXPECT_EQ('a', u.e[0].r.kind); EXPECT_EQ('c', u.e[1].r.kind); EXPECT_EQ('n', u.e[2].r.kind);
  EXPECT_EQ(2, u.e[3].r.kind == 'p' ? 2 : 0);   // p before r
  EXPECT_EQ(2, u.e[4].r.klen); EXPECT_EQ(4, u.e[5].r.klen);   // r 1a2b before r 1a2b3c4d

  FlowTable v;
  v.add(R('c', "2e", FLOW_THROTTLE, 300), 0);
  v.add(R('r', "8b2c", FLOW_BLOCK, 0, true, 1800000000), 0);
  v.add(R('r', "8b2c02f8", FLOW_DRY, 0, true, 1800003600), 0);
  v.add(R('p', "5f14c420"), 0);
  EXPECT_EQ(0x8FC9, v.crc(true, &c)); EXPECT_EQ(2, c);
  EXPECT_EQ(0x6CEB, v.crc(false, &c)); EXPECT_EQ(2, c);

  FlowTable w;   // case r_three_byte_src_hop_any_dest: 3 B r rules
  w.add(R('r', "8b2cf8bf"), 0); w.add(R('r', "2cec10", FLOW_DRY), 0);
  w.add(R('r', "8b2c", FLOW_THROTTLE, 120), 0); w.add(R('r', "2cf8bf", FLOW_BLOCK, 0, true, 1800000000), 0);
  EXPECT_EQ(0x4897, w.crc(true, &c)); EXPECT_EQ(1, c);
  EXPECT_EQ(0x73B7, w.crc(false, &c)); EXPECT_EQ(3, c);
}

TEST(FlowCrc, CountersAndRemainDoNotCount) {
  FlowTable a, b;
  a.add(R('c', "43", FLOW_BLOCK, 0, true, T0 + 100, 100), 0);
  b.add(R('c', "43", FLOW_BLOCK, 0, true, T0 + 100, 7), 5000);
  FlowPkt p = {FLOW_PKT_GROUP, (const uint8_t*)"\x43", 1, NULL, 1, 0};
  a.verdict(p, 1, false);
  int c;
  EXPECT_EQ(a.crc(true, &c), b.crc(true, &c));
}

TEST(FlowCrc, PackUnpackRoundtrip) {
  FlowRule r = R('r', "8b2c02f8", FLOW_THROTTLE, 77, true, 1800000123, 4000), o;
  uint8_t rec[FLOW_REC_LEN];
  flowPack(r, rec);
  ASSERT_TRUE(flowUnpack(rec, o));
  uint8_t a[24], b[24];
  EXPECT_EQ(flowCanonical(r, a), flowCanonical(o, b));
  EXPECT_EQ(0, memcmp(a, b, flowCanonical(r, a)));
  EXPECT_EQ(4000u, o.remain);
  EXPECT_EQ(FLOW_FLAG_AUTO, o.flags);
  uint8_t zero[FLOW_REC_LEN] = {0};
  EXPECT_FALSE(flowUnpack(zero, o));
}

// ── ordering / capacity ──────────────────────────────────────────────────────

TEST(FlowTable, SortedAndUnique) {
  FlowTable t;
  EXPECT_EQ(FLOW_OK, t.add(R('r', "0202"), 0));
  EXPECT_EQ(FLOW_OK, t.add(R('c', "ff"), 0));
  EXPECT_EQ(FLOW_OK, t.add(R('c', "01"), 0));
  EXPECT_EQ(FLOW_SAME, t.add(R('c', "01"), 0));
  EXPECT_EQ(FLOW_CHANGED, t.add(R('c', "01", FLOW_DRY), 0));
  ASSERT_EQ(3, t.n);
  EXPECT_EQ(0x01, t.e[0].r.key[0]);
  EXPECT_EQ(0xFF, t.e[1].r.key[0]);
  EXPECT_EQ('r', t.e[2].r.kind);
  EXPECT_EQ(0, t.find('c', t.e[0].r.key, 1));
  EXPECT_EQ(FLOW_OK, t.del('c', t.e[0].r.key, 1));
  EXPECT_EQ(2, t.n);
  EXPECT_EQ(0xFF, t.e[0].r.key[0]);
}

TEST(FlowTable, MaxTwentyFour) {
  EXPECT_EQ(24, FLOW_MAX);
  FlowTable t;
  for (int i = 0; i < FLOW_MAX; i++) {
    uint8_t k = (uint8_t)(0x10 + i);
    FlowRule r = R('c', "00"); r.key[0] = k;
    EXPECT_EQ(FLOW_OK, t.add(r, 0));
  }
  EXPECT_EQ(FLOW_FULL, t.add(R('n', "01"), 0));
  FlowRule ch = R('c', "00"); ch.key[0] = 0x10; ch.mode = FLOW_DRY;
  EXPECT_EQ(FLOW_CHANGED, t.add(ch, 0));   // update of an existing key still works when full
}

TEST(FlowTable, BadRulesRefused) {
  FlowTable t;
  EXPECT_EQ(FLOW_BAD, t.add(R('c', "4343"), 0));
  EXPECT_EQ(FLOW_BAD, t.add(R('p', "43"), 0));
  EXPECT_EQ(FLOW_BAD, t.add(R('a', "010203"), 0));
  EXPECT_EQ(FLOW_BAD, t.add(R('r', "0102030405"), 0));
  EXPECT_EQ(FLOW_BAD, t.add(R('r', "01"), 0));
  EXPECT_EQ(FLOW_BAD, t.add(R('c', "43", FLOW_THROTTLE, 0), 0));
}

TEST(FlowTable, ClearSets) {
  FlowTable t;
  t.add(R('c', "01", FLOW_BLOCK, 0, true), 0); t.add(R('c', "02"), 0); t.add(R('c', "03", FLOW_BLOCK, 0, true), 0);
  EXPECT_EQ(2, t.clear(0));
  ASSERT_EQ(1, t.n);
  EXPECT_EQ(0x02, t.e[0].r.key[0]);
  t.add(R('c', "04", FLOW_BLOCK, 0, true), 0);
  EXPECT_EQ(1, t.clear(1));
  EXPECT_EQ(1, t.n);
  EXPECT_EQ(1, t.clear(2));
  EXPECT_EQ(0, t.n);
}

// ── matching ─────────────────────────────────────────────────────────────────

static FlowPkt pkt(uint8_t cls, const uint8_t* payload, uint8_t plen, const uint8_t* path = NULL, uint8_t hs = 1,
                   uint8_t hops = 0) {
  FlowPkt p = {cls, payload, plen, path, hs, hops};
  return p;
}

TEST(FlowMatch, ChannelByte) {
  FlowTable t; t.add(R('c', "43"), 0);
  uint8_t pl[] = {0x43, 1, 2}, other[] = {0x44, 1, 2};
  EXPECT_TRUE(t.verdict(pkt(FLOW_PKT_GROUP, pl, 3), 0, false));
  EXPECT_FALSE(t.verdict(pkt(FLOW_PKT_GROUP, other, 3), 0, false));
  EXPECT_FALSE(t.verdict(pkt(FLOW_PKT_ADDR, pl, 3), 0, false));   // wrong class
  EXPECT_EQ(1u, t.e[0].dropped);
}

TEST(FlowMatch, DestSrcAndFirstHop) {
  FlowTable t; t.add(R('r', "8b2c"), 0); t.add(R('r', "8b2c02f8"), 0);
  uint8_t pl[] = {0x8b, 0x2c, 9, 9};
  uint8_t hop2[] = {0x02, 0xf8, 0x77, 0x77};
  uint8_t hop2x[] = {0x02, 0xf9};
  uint8_t hop1[] = {0x02};
  // 2-byte rule matches any route; the 4-byte rule only with that first hop
  EXPECT_TRUE(t.verdict(pkt(FLOW_PKT_ADDR, pl, 4), 0, false));
  EXPECT_EQ(1u, t.e[0].dropped); EXPECT_EQ(0u, t.e[1].dropped);   // 8b2c < 8b2c02f8 : e[0] is the short one
  EXPECT_TRUE(t.verdict(pkt(FLOW_PKT_ADDR, pl, 4, hop2, 2, 2), 0, false));
  EXPECT_EQ(2u, t.e[0].dropped); EXPECT_EQ(0u, t.e[1].dropped);   // only the FIRST dropping rule is charged
  FlowTable u; u.add(R('r', "8b2c02f8"), 0);
  EXPECT_TRUE(u.verdict(pkt(FLOW_PKT_ADDR, pl, 4, hop2, 2, 2), 0, false));
  EXPECT_FALSE(u.verdict(pkt(FLOW_PKT_ADDR, pl, 4, hop2x, 2, 1), 0, false));   // other first hop
  EXPECT_FALSE(u.verdict(pkt(FLOW_PKT_ADDR, pl, 4), 0, false));                // 0 hops
  EXPECT_FALSE(u.verdict(pkt(FLOW_PKT_ADDR, pl, 4, hop1, 1, 1), 0, false));    // 1-byte hop
  uint8_t other[] = {0x8b, 0x2d, 9};
  EXPECT_FALSE(u.verdict(pkt(FLOW_PKT_ADDR, other, 3, hop2, 2, 2), 0, false));
}

TEST(FlowMatch, SrcAndFirstHopAnyDest) {
  FlowTable t; t.add(R('r', "2cf8bf"), 0);   // src 2C, first hop F8BF, any dest
  uint8_t hop[] = {0xf8, 0xbf, 0x11, 0x11}, hopx[] = {0xf8, 0xc0}, hop1[] = {0xf8};
  uint8_t d1[] = {0x8b, 0x2c, 9, 9}, d2[] = {0xeb, 0x2c, 9, 9}, d3[] = {0x6d, 0x2c};
  EXPECT_TRUE(t.verdict(pkt(FLOW_PKT_ADDR, d1, 4, hop, 2, 2), 0, false));
  EXPECT_TRUE(t.verdict(pkt(FLOW_PKT_ADDR, d2, 4, hop, 2, 1), 0, false));
  EXPECT_TRUE(t.verdict(pkt(FLOW_PKT_ADDR, d3, 2, hop, 2, 1), 0, false));
  EXPECT_EQ(3u, t.e[0].dropped);
  EXPECT_FALSE(t.verdict(pkt(FLOW_PKT_ADDR, d1, 4, hopx, 2, 1), 0, false));   // other first hop
  EXPECT_FALSE(t.verdict(pkt(FLOW_PKT_ADDR, d1, 4), 0, false));               // 0 hops
  EXPECT_FALSE(t.verdict(pkt(FLOW_PKT_ADDR, d1, 4, hop1, 1, 1), 0, false));   // 1-byte hop
  uint8_t other[] = {0x8b, 0x2d, 9, 9};
  EXPECT_FALSE(t.verdict(pkt(FLOW_PKT_ADDR, other, 4, hop, 2, 1), 0, false)); // other src
  uint8_t dsrc[] = {0x2c, 0x8b, 9, 9};   // 2C as DEST, not src
  EXPECT_FALSE(t.verdict(pkt(FLOW_PKT_ADDR, dsrc, 4, hop, 2, 1), 0, false));
  uint8_t one[] = {0x8b};
  EXPECT_FALSE(t.verdict(pkt(FLOW_PKT_ADDR, one, 1, hop, 2, 1), 0, false));   // too short
  EXPECT_FALSE(t.verdict(pkt(FLOW_PKT_GROUP, d1, 4, hop, 2, 1), 0, false));   // wrong class
  EXPECT_EQ(3u, t.e[0].dropped);
  // the first hop is the FIRST: a later hop equal to it does not count
  uint8_t late[] = {0x01, 0x02, 0xf8, 0xbf};
  EXPECT_FALSE(t.verdict(pkt(FLOW_PKT_ADDR, d1, 4, late, 2, 2), 0, false));
}

TEST(FlowMatch, ThreeByteAndTwoByteCoexist) {
  FlowTable t; t.add(R('r', "2cf8bf"), 0); t.add(R('r', "8b2c"), 0); t.add(R('r', "8b2cf8bf"), 0);
  ASSERT_EQ(3, t.n);
  EXPECT_EQ(3, t.e[0].r.klen); EXPECT_EQ(2, t.e[1].r.klen); EXPECT_EQ(4, t.e[2].r.klen);   // bytewise: 2cf8bf, 8b2c, 8b2cf8bf
  uint8_t k3[] = {0x2c, 0xf8, 0xbf}, k2[] = {0x2c, 0xf8};
  EXPECT_EQ(0, t.find('r', k3, 3));
  EXPECT_EQ(-1, t.find('r', k2, 2));
}

TEST(FlowMatch, AnonRequest) {
  FlowTable t; t.add(R('n', "5a"), 0); t.add(R('n', "6b02f8"), 0);
  uint8_t pl[] = {0x5a, 1, 2, 3}, pl2[] = {0x6b, 1, 2};
  uint8_t hop[] = {0x02, 0xf8};
  EXPECT_TRUE(t.verdict(pkt(FLOW_PKT_ANON, pl, 4), 0, false));
  EXPECT_FALSE(t.verdict(pkt(FLOW_PKT_ANON, pl2, 3), 0, false));                // needs the hop
  EXPECT_TRUE(t.verdict(pkt(FLOW_PKT_ANON, pl2, 3, hop, 2, 1), 0, false));
  EXPECT_FALSE(t.verdict(pkt(FLOW_PKT_ADDR, pl, 4), 0, false));                 // REQ is not ANON_REQ
}

TEST(FlowMatch, AdvertPrefix) {
  FlowTable t; t.add(R('a', "11223344"), 0);
  uint8_t pl[40] = {0x11, 0x22, 0x33, 0x44, 0x55}, bad[40] = {0x11, 0x22, 0x33, 0x45};
  EXPECT_TRUE(t.verdict(pkt(FLOW_PKT_ADVERT, pl, 40), 0, false));
  EXPECT_FALSE(t.verdict(pkt(FLOW_PKT_ADVERT, bad, 40), 0, false));
  EXPECT_FALSE(t.verdict(pkt(FLOW_PKT_ADVERT, pl, 3), 0, false));   // truncated
}

TEST(FlowMatch, RelayInPath) {
  FlowTable t; t.add(R('p', "c420"), 0); t.add(R('p', "5f14c420"), 0);
  uint8_t path2[] = {0x11, 0x11, 0xc4, 0x20, 0x33, 0x33};
  uint8_t path1[] = {0xc4, 0x20};   // as 1-byte hops
  uint8_t pl[] = {0};
  EXPECT_TRUE(t.verdict(pkt(FLOW_PKT_OTHER, pl, 1, path2, 2, 3), 0, false));
  EXPECT_FALSE(t.verdict(pkt(FLOW_PKT_OTHER, pl, 1, path1, 1, 2), 0, false));   // 1-byte hops never match
  EXPECT_FALSE(t.verdict(pkt(FLOW_PKT_OTHER, pl, 1, NULL, 2, 0), 0, false));    // 0 hops
  uint8_t path4[] = {0x5f, 0x14, 0xc4, 0x20};
  EXPECT_TRUE(t.verdict(pkt(FLOW_PKT_OTHER, pl, 1, path4, 4, 1), 0, false));
  uint8_t path3[] = {0xc4, 0x20, 0x99};   // 3-byte hop: compared on the 2 bytes of the c420 rule
  EXPECT_TRUE(t.verdict(pkt(FLOW_PKT_OTHER, pl, 1, path3, 3, 1), 0, false));
}

// 3-byte path hashes (path hash mode 2): r/n rules with a first hop compare the
// first 2 bytes of the 3-byte hop, exactly as for 2-byte hops.
TEST(FlowMatch, FirstHopOfThreeBytePaths) {
  uint8_t hop3[] = {0xf8, 0xbf, 0x42, 0x11, 0x22, 0x33};
  uint8_t other3[] = {0xf8, 0xbe, 0x42};
  uint8_t req[] = {0x8b, 0x2c, 0, 0};
  uint8_t anon[] = {0x8b, 0, 0};
  FlowTable r4; r4.add(R('r', "8b2cf8bf"), 0);
  EXPECT_TRUE(r4.verdict(pkt(FLOW_PKT_ADDR, req, 4, hop3, 3, 2), 0, false));
  EXPECT_FALSE(r4.verdict(pkt(FLOW_PKT_ADDR, req, 4, other3, 3, 1), 0, false));
  FlowTable r3; r3.add(R('r', "2cf8bf"), 0);
  EXPECT_TRUE(r3.verdict(pkt(FLOW_PKT_ADDR, req, 4, hop3, 3, 2), 0, false));
  FlowTable n3; n3.add(R('n', "8bf8bf"), 0);
  EXPECT_TRUE(n3.verdict(pkt(FLOW_PKT_ANON, anon, 3, hop3, 3, 2), 0, false));
  EXPECT_FALSE(n3.verdict(pkt(FLOW_PKT_ANON, anon, 3, other3, 3, 1), 0, false));
}

// ── modes, throttle, dry ─────────────────────────────────────────────────────

TEST(FlowVerdict, ThrottleOnePerWindowAndCounters) {
  FlowTable t; t.add(R('c', "43", FLOW_THROTTLE, 60), 0);
  uint8_t pl[] = {0x43};
  FlowPkt p = pkt(FLOW_PKT_GROUP, pl, 1);
  EXPECT_FALSE(t.verdict(p, 1000, false));      // first match passes
  EXPECT_TRUE(t.verdict(p, 30000, false));
  EXPECT_TRUE(t.verdict(p, 60999, false));      // hammering does not extend it
  EXPECT_FALSE(t.verdict(p, 61000, false));
  EXPECT_EQ(2u, t.e[0].passed); EXPECT_EQ(2u, t.e[0].dropped);
}

TEST(FlowVerdict, DryRuleCountsButForwards) {
  FlowTable t; t.add(R('c', "43", FLOW_DRY), 0);
  uint8_t pl[] = {0x43};
  EXPECT_FALSE(t.verdict(pkt(FLOW_PKT_GROUP, pl, 1), 0, false));
  EXPECT_EQ(1u, t.e[0].dropped);
}

TEST(FlowVerdict, GlobalDryrunCountsButForwards) {
  FlowTable t; t.add(R('c', "43"), 0);
  uint8_t pl[] = {0x43};
  EXPECT_FALSE(t.verdict(pkt(FLOW_PKT_GROUP, pl, 1), 0, true));
  EXPECT_EQ(1u, t.e[0].dropped);
}

TEST(FlowVerdict, BlockElsewhereDoesNotSpendThrottleWindow) {
  FlowTable t; t.add(R('c', "43", FLOW_THROTTLE, 60), 0); t.add(R('p', "c420"), 0);
  uint8_t pl[] = {0x43}, path[] = {0xc4, 0x20};
  // matches both: the p block vetoes, the c throttle window stays unspent
  EXPECT_TRUE(t.verdict(pkt(FLOW_PKT_GROUP, pl, 1, path, 2, 1), 0, false));
  EXPECT_EQ(0u, t.e[0].passed);
  EXPECT_FALSE(t.verdict(pkt(FLOW_PKT_GROUP, pl, 1), 1, false));
  EXPECT_EQ(1u, t.e[0].passed);
}

TEST(FlowVerdict, InsertKeepsCountersWithTheirEntry) {
  FlowTable t; t.add(R('p', "c420"), 0);
  uint8_t pl[] = {0}, path[] = {0xc4, 0x20};
  t.verdict(pkt(FLOW_PKT_OTHER, pl, 1, path, 2, 1), 0, false);
  t.add(R('a', "01020304"), 0);   // sorts before, shifts the p entry
  ASSERT_EQ('p', t.e[1].r.kind);
  EXPECT_EQ(1u, t.e[1].dropped);
  EXPECT_EQ(0u, t.e[0].dropped);
}

// ── expiry ───────────────────────────────────────────────────────────────────

TEST(FlowExpiry, AbsoluteTimeWhenClockValid) {
  FlowTable t; t.add(R('c', "43", FLOW_BLOCK, 0, true, T0 + 100, 100), 0);
  EXPECT_EQ(0, t.expire(50000, T0 + 99));
  EXPECT_EQ(1, t.expire(50000, T0 + 100));
  EXPECT_EQ(0, t.n);
}

TEST(FlowExpiry, ColdStartClockBehindCountdownWins) {
  // Persisted with 1 h left; node rebooted, clock still at build time (behind by
  // days, but valid) -- the absolute time would add days to the block.
  FlowTable t; t.add(R('c', "43", FLOW_BLOCK, 0, true, T0 + 3600, 3600), 0);
  uint32_t behind = T0 - 5 * 86400;
  EXPECT_EQ(0, t.expire(3599u * 1000u, behind));
  EXPECT_EQ(1, t.expire(3600u * 1000u, behind));
}

TEST(FlowExpiry, ClockUnsetOnlyCountdownCounts) {
  FlowTable t; t.add(R('c', "43", FLOW_BLOCK, 0, true, 5000, 60), 0);   // abs far in the "past"
  EXPECT_EQ(0, t.expire(59000, 1715000000));     // 2024: abs time ignored
  EXPECT_EQ(1, t.expire(60000, 1715000000));
}

TEST(FlowExpiry, AbsoluteOnlyWithoutClockNeverExpires) {
  FlowTable t; t.add(R('c', "43", FLOW_BLOCK, 0, true, T0 + 10, 0), 0);
  EXPECT_EQ(0, t.expire(0x7FFFFFFFu, 1715000000));
  EXPECT_EQ(1, t.expire(0x7FFFFFFFu, T0 + 10));
}

TEST(FlowExpiry, CountdownSurvivesMillisWrap) {
  FlowTable t; t.add(R('c', "43", FLOW_BLOCK, 0, true, 0, 100), 0xFFFFFFF0u);   // deadline wraps to 99.9 s
  EXPECT_EQ(0, t.expire(50000, 0));
  EXPECT_EQ(1, t.expire(100000, 0));
}

TEST(FlowExpiry, RemainingIsMinOfBoth) {
  FlowTable t; t.add(R('c', "43", FLOW_BLOCK, 0, true, T0 + 1000, 400), 0);
  uint32_t s;
  ASSERT_TRUE(t.remaining(0, 100000, T0, &s));
  EXPECT_EQ(300u, s);
  ASSERT_TRUE(t.remaining(0, 100000, 0, &s));   // clock unset: countdown only
  EXPECT_EQ(300u, s);
  FlowTable u; u.add(R('c', "43"), 0);
  EXPECT_FALSE(u.remaining(0, 0, T0, &s));
}

TEST(FlowExpiry, ExpiredEntryChangesAutoCrc) {
  FlowTable t; t.add(R('c', "43", FLOW_BLOCK, 0, true, 0, 10), 0); t.add(R('c', "44", FLOW_BLOCK, 0, true), 0);
  int c; uint16_t before = t.crc(true, &c);
  EXPECT_EQ(1, t.expire(10000, 0));
  EXPECT_NE(before, t.crc(true, &c));
  EXPECT_EQ(1, c);
}

// ── parsing ──────────────────────────────────────────────────────────────────

TEST(FlowParse, AddForms) {
  FlowSpec s;
  EXPECT_EQ(nullptr, flowParseAdd("c 43", &s));
  EXPECT_EQ(FLOW_BLOCK, s.r.mode);
  EXPECT_EQ(nullptr, flowParseAdd("r 8b2c02f8 throttle 120 auto ttl 604800", &s));
  EXPECT_EQ(FLOW_THROTTLE, s.r.mode); EXPECT_EQ(120, s.r.secs);
  EXPECT_EQ(FLOW_FLAG_AUTO, s.r.flags); EXPECT_TRUE(s.has_ttl); EXPECT_EQ(604800u, s.ttl);
  EXPECT_EQ(4, s.r.klen);
  EXPECT_EQ(nullptr, flowParseAdd("r 2cf8bf throttle 60", &s));
  EXPECT_EQ(3, s.r.klen); EXPECT_EQ('r', s.r.kind);
  EXPECT_EQ(nullptr, flowParseAdd("p 0xC420 dry expires 1800000000", &s));
  EXPECT_EQ(FLOW_DRY, s.r.mode); EXPECT_TRUE(s.has_expires);
  EXPECT_EQ(nullptr, flowParseAdd("a 11223344 auto", &s));
}

TEST(FlowParse, Rejects) {
  FlowSpec s;
  EXPECT_NE(nullptr, flowParseAdd("x 43", &s));
  EXPECT_NE(nullptr, flowParseAdd("c 4343", &s));
  EXPECT_NE(nullptr, flowParseAdd("p 43", &s));
  EXPECT_NE(nullptr, flowParseAdd("c 4", &s));
  EXPECT_NE(nullptr, flowParseAdd("r 2c", &s));
  EXPECT_NE(nullptr, flowParseAdd("r 2cf8bf01aa", &s));
  EXPECT_EQ(nullptr, flowParseAdd("r 2cf8bfaa", &s));   // 4 B is fine, 5 B is not
  EXPECT_STREQ("Err - key: c 1B, r 2|3|4B, n 1|3B, a 4-8B, p 2-4B (hex)", flowParseAdd("r 2cf8bf01aa", &s));
  EXPECT_NE(nullptr, flowParseAdd("c 43 throttle", &s));
  EXPECT_NE(nullptr, flowParseAdd("c 43 throttle 0", &s));
  EXPECT_NE(nullptr, flowParseAdd("c 43 block dry", &s));
  EXPECT_NE(nullptr, flowParseAdd("c 43 ttl 10 expires 1800000000", &s));
  EXPECT_NE(nullptr, flowParseAdd("c 43 ttl 3000000", &s));
  EXPECT_NE(nullptr, flowParseAdd("c 43 frobnicate", &s));
}

TEST(FlowParse, ResolveExpiry) {
  FlowSpec s;
  ASSERT_EQ(NULL, flowParseAdd("c 43 ttl 100", &s));
  EXPECT_EQ(nullptr, flowResolveExpiry(&s, T0));
  EXPECT_EQ(T0 + 100, s.r.expires); EXPECT_EQ(100u, s.r.remain);
  ASSERT_EQ(NULL, flowParseAdd("c 43 ttl 100", &s));
  EXPECT_EQ(nullptr, flowResolveExpiry(&s, 1715000000));   // clock unset
  EXPECT_EQ(0u, s.r.expires); EXPECT_EQ(100u, s.r.remain);
  ASSERT_EQ(NULL, flowParseAdd("c 43 expires 1800000500", &s));
  EXPECT_EQ(nullptr, flowResolveExpiry(&s, T0));
  EXPECT_EQ(500u, s.r.remain);
  ASSERT_EQ(NULL, flowParseAdd("c 43 expires 1800000500", &s));
  EXPECT_NE(nullptr, flowResolveExpiry(&s, T0 + 500));
}

// ── replies ──────────────────────────────────────────────────────────────────

TEST(FlowTable, TwentyFourFillAndTwentyFifthRefused) {
  FlowTable t;
  for (int i = 0; i < 24; i++) {
    FlowRule r = R('r', "000000");   // 3 B r rules, 24 different sources
    r.key[0] = (uint8_t)(0x30 + i);
    ASSERT_EQ(FLOW_OK, t.add(r, 0)) << i;
  }
  ASSERT_EQ(24, t.n);
  FlowRule x = R('r', "000000"); x.key[0] = 0x7f;
  EXPECT_EQ(FLOW_FULL, t.add(x, 0));
  EXPECT_EQ(24, t.n);
  // the verdict bitmask must reach slot 23: every rule can still match and be charged
  uint8_t hop[] = {0, 0};
  for (int i = 0; i < 24; i++) {
    uint8_t pl[] = {0x01, (uint8_t)(0x30 + i)};
    EXPECT_TRUE(t.verdict(pkt(FLOW_PKT_ADDR, pl, 2, hop, 2, 1), 0, false)) << i;
  }
  for (int i = 0; i < 24; i++) EXPECT_EQ(1u, t.e[i].dropped) << i;
  // a throttle rule in slot 23 (past bit 16) must arm its window
  FlowTable u;
  for (int i = 0; i < 23; i++) { FlowRule r = R('c', "00", FLOW_DRY); r.key[0] = (uint8_t)i; u.add(r, 0); }
  u.add(R('r', "300000", FLOW_THROTTLE, 60), 0);
  ASSERT_EQ(24, u.n);
  uint8_t pl[] = {0x01, 0x30};
  EXPECT_FALSE(u.verdict(pkt(FLOW_PKT_ADDR, pl, 2, hop, 2, 1), 0, false));    // passes, arms the window
  EXPECT_TRUE(u.verdict(pkt(FLOW_PKT_ADDR, pl, 2, hop, 2, 1), 1000, false));  // window closed
}

TEST(FlowReply, SummaryShape) {
  FlowTable t; t.add(R('c', "43", FLOW_BLOCK, 0, true), 0); t.add(R('c', "44"), 0);
  char b[64];
  flowSummary(t, b, sizeof(b));
  EXPECT_STREQ("n=2 a=1:CE67 s=1:", std::string(b).substr(0, 17).c_str());
}

TEST(FlowReply, ListPagesFitAndAreStable) {
  FlowTable t;
  for (int i = 0; i < FLOW_MAX; i++) {
    FlowRule r = R('a', "00000000", i % 3 == 0 ? FLOW_THROTTLE : FLOW_BLOCK, 65535, i % 2 == 0, T0 + 7 * 86400, 1999999);
    r.klen = (i % 2) ? 8 : 4;
    r.key[0] = (uint8_t)i;
    ASSERT_EQ(FLOW_OK, t.add(r, 0));
  }
  for (int i = 0; i < t.n; i++) { t.e[i].dropped = 4000000000u; t.e[i].passed = 4000000000u; }
  int pages = flowPageCount(t, 1000, T0);
  EXPECT_GE(pages, 4);
  int seen = 0;
  char b[FLOW_REPLY_MAX];
  for (int p = 1; p <= pages; p++) {
    ASSERT_TRUE(flowListPage(t, p, 1000, T0, b, sizeof(b)));
    EXPECT_LT(strlen(b), (size_t)FLOW_REPLY_MAX - 1) << b;
    char head[16]; snprintf(head, sizeof(head), "flow %d/%d ", p, pages);
    EXPECT_EQ(0, strncmp(b, head, strlen(head))) << b;
    for (const char* c = b; (c = strchr(c, ',')) != NULL; c++) seen++;
  }
  EXPECT_EQ(t.n * 4, seen);   // four commas per entry: every entry shown exactly once
  EXPECT_FALSE(flowListPage(t, 0, 1000, T0, b, sizeof(b)));
  EXPECT_FALSE(flowListPage(t, pages + 1, 1000, T0, b, sizeof(b)));
  // counters changing must not move page boundaries
  for (int i = 0; i < t.n; i++) { t.e[i].dropped = 0; t.e[i].passed = 0; }
  EXPECT_EQ(pages, flowPageCount(t, 1000, T0));
}

TEST(FlowReply, TypicalFourPerPageAndEmpty) {
  FlowTable t;
  char b[FLOW_REPLY_MAX];
  ASSERT_TRUE(flowListPage(t, 1, 0, T0, b, sizeof(b)));
  EXPECT_STREQ("flow 1/1 n=0 a=0:FFFF s=0:FFFF", b);
  for (int i = 0; i < 9; i++) { FlowRule r = R('c', "00"); r.key[0] = (uint8_t)(0x40 + i); t.add(r, 0); }
  EXPECT_EQ(3, flowPageCount(t, 0, T0));
  ASSERT_TRUE(flowListPage(t, 1, 0, T0, b, sizeof(b)));
  EXPECT_NE(nullptr, strstr(b, "c40,B,S,0/0,- c41,B,S,0/0,- c42,B,S,0/0,- c43,B,S,0/0,-"));
}

int main(int argc, char** argv) {
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
