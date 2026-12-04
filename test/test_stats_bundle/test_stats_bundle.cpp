#include <gtest/gtest.h>
#include <string>
#include "helpers/StatsBundle.h"

// Cases and expected bytes mirror test/vectors/stats_bundle_vectors.json
// (test/vectors/gen_stats_bundle_vectors.py); keep the two in step.

static std::string hex(const uint8_t* b, int n) {
  std::string s;
  char t[3];
  for (int i = 0; i < n; i++) { snprintf(t, sizeof(t), "%02x", b[i]); s += t; }
  return s;
}

static void fillStatus(StatsBundleIn& in) {
  memset(&in, 0, sizeof(in));
  in.v[SB_BATT_MV] = 3987; in.v[SB_TEMP_DC] = 215; in.has_temp = true; in.v[SB_UPTIME] = 1234567;
  in.v[SB_AIR_TX] = 842; in.v[SB_AIR_RX] = 51234; in.v[SB_NOISE] = (uint32_t)-113; in.v[SB_RSSI] = (uint32_t)-97;
  in.v[SB_SNR4] = (uint32_t)-22; in.v[SB_RECV] = 148233; in.v[SB_SENT] = 9120; in.v[SB_SENT_FLOOD] = 8011;
  in.v[SB_SENT_DIRECT] = 1109; in.v[SB_RECV_FLOOD] = 130011; in.v[SB_RECV_DIRECT] = 18222;
  in.v[SB_DIRECT_DUPS] = 412; in.v[SB_FLOOD_DUPS] = 20991; in.v[SB_RECV_ERRORS] = 3071; in.v[SB_TX_TIMEOUT] = 2;
}

static FlowRule R(uint8_t kind, uint32_t k, uint8_t klen, uint8_t mode, uint16_t secs, bool au, uint32_t exp,
                  uint32_t remain) {
  FlowRule r;
  memset(&r, 0, sizeof(r));
  r.kind = kind; r.klen = klen;
  for (int i = 0; i < klen; i++) r.key[i] = (uint8_t)(k >> (8 * (klen - 1 - i)));
  r.mode = mode; r.secs = secs; r.flags = au ? FLOW_FLAG_AUTO : 0; r.expires = exp; r.remain = remain;
  return r;
}

static void many(FlowTable& t, int n, uint32_t dropped, uint32_t passed) {
  t.clearAll();
  for (int i = 0; i < n; i++) {
    t.add(R('a', 0x11000000u + i, 4, FLOW_THROTTLE, 1800, i % 2 == 0, 1800000000u + i, 3600u * (i + 1)), 0);
  }
  for (int i = 0; i < n; i++) { t.e[i].dropped = dropped + i; t.e[i].passed = passed; }
}

static void twoRules(FlowTable& t) {
  t.clearAll();
  t.add(R('c', 0x2e, 1, FLOW_THROTTLE, 1800, false, 0, 604800), 0);
  t.add(R('r', 0x8b2c, 2, FLOW_BLOCK, 0, true, 1800000000u, 0), 0);
  t.e[0].dropped = 416; t.e[0].passed = 14; t.e[1].dropped = 37;
}

static int enc(const StatsBundleIn& in, int page, uint8_t* o, int max = SB_PAGE_MAX) {
  return sbEncode(in, (uint8_t)page, o, max);
}

static uint16_t crc(const uint8_t* b, int n) { return flowCrc16(0xFFFF, b, n); }

TEST(StatsBundle, VarintAndZigzag) {
  uint8_t b[6];
  EXPECT_EQ(1, sbVarint(0, b)); EXPECT_EQ(1, sbVarint(127, b)); EXPECT_EQ(2, sbVarint(128, b));
  EXPECT_EQ(5, sbVarint(0xFFFFFFFFu, b));
  int p = 0; uint32_t v;
  EXPECT_TRUE(sbReadVar(b, 5, &p, &v)); EXPECT_EQ(0xFFFFFFFFu, v);
  EXPECT_EQ(0u, sbZigzag(0)); EXPECT_EQ(1u, sbZigzag(-1)); EXPECT_EQ(2u, sbZigzag(1));
  EXPECT_EQ(-113, sbUnzigzag(sbZigzag(-113)));
  uint8_t bad[6] = {0x80, 0x80, 0x80, 0x80, 0x80, 0x01};   // too long
  p = 0; EXPECT_FALSE(sbReadVar(bad, 6, &p, &v));
}

TEST(StatsBundle, AdminEmptyBytesMatchVector) {
  StatsBundleIn in;
  fillStatus(in);
  memset(in.v, 0, sizeof(in.v)); in.has_temp = false;
  in.v[SB_BATT_MV] = 4012; in.v[SB_UPTIME] = 90;
  FlowTable t; in.admin = true; in.flow = &t; in.prefs_crc = 0x1234;
  uint8_t o[200];
  int n = enc(in, 0, o);
  EXPECT_EQ("010104ac1f0c5a80ffff0384ffff0388b424", hex(o, n));
  EXPECT_EQ(-1, enc(in, 1, o));
}

// CUSTOM (TeTeHacko): vector guest_charge -- an INA226 charge counter (ids 22/23)
TEST(StatsBundle, GuestGetsChargeCounters) {
  StatsBundleIn in;
  fillStatus(in);
  in.v[SB_CHARGE_OUT] = 123456; in.v[SB_CHARGE_IN] = 7890;
  FlowTable t; twoRules(t);
  in.admin = false; in.flow = &t; in.prefs_crc = 1;
  uint8_t o[200];
  int n = enc(in, 0, o);
  EXPECT_EQ("010104931f08ae030c87ad4b10ca0614a2900318e1011cc101202b288986092ca04730cb3e34d50838dbf7073cae8e01449c0348ffa3014cff17540258c0c4075cd23d",
            hex(o, n));
  StatsBundleOut d; ASSERT_TRUE(sbDecode(o, n, &d));
  EXPECT_EQ(123456u, d.get(SB_CHARGE_OUT)); EXPECT_EQ(7890u, d.get(SB_CHARGE_IN));
}

TEST(StatsBundle, GuestGetsStatusOnly) {
  StatsBundleIn in;
  fillStatus(in);
  FlowTable t; twoRules(t);
  in.admin = false; in.flow = &t; in.prefs_crc = 1; in.fair[0] = 9; in.pwr_flags = 3;
  uint8_t o[200];
  int n = enc(in, 0, o);
  EXPECT_EQ(60, n); EXPECT_EQ(0x71F2, crc(o, n));
  StatsBundleOut d; ASSERT_TRUE(sbDecode(o, n, &d));
  EXPECT_EQ(1, d.pages);
  EXPECT_FALSE(d.has(SB_RULES_AUTO)); EXPECT_FALSE(d.has(SB_FAIR_GROUP)); EXPECT_FALSE(d.has(SB_PREFS_CRC));
  EXPECT_EQ(0, d.n_ctr); EXPECT_EQ(0, d.n_rule);
  EXPECT_EQ(3987u, d.get(SB_BATT_MV)); EXPECT_EQ(215, sbUnzigzag(d.get(SB_TEMP_DC)));
  EXPECT_EQ(-113, sbUnzigzag(d.get(SB_NOISE)));
  EXPECT_FALSE(d.has(SB_TX_QUEUE));   // zero counters are not sent
  EXPECT_EQ(-1, enc(in, 1, o));
}

TEST(StatsBundle, TwoRulesRealisticPage0) {
  StatsBundleIn in;
  fillStatus(in);
  FlowTable t; twoRules(t);
  in.admin = true; in.flow = &t; in.prefs_crc = 0xBEEF; in.pwr_flags = SB_PWR_RXPS_ACTIVE;
  in.fair[0] = 31; in.fair[1] = 4; in.fair[3] = 120;
  uint8_t o[200];
  int n = enc(in, 0, o);
  EXPECT_EQ(116, n); EXPECT_EQ(0x21A1, crc(o, n));
  StatsBundleOut d; ASSERT_TRUE(sbDecode(o, n, &d));
  EXPECT_EQ(1, d.pages);
  int ca, cs;
  uint16_t ra = t.crc(true, &ca), rs = t.crc(false, &cs);
  EXPECT_EQ(((uint32_t)ca << 16) | ra, d.get(SB_RULES_AUTO));
  EXPECT_EQ(((uint32_t)cs << 16) | rs, d.get(SB_RULES_STATIC));
  EXPECT_EQ(0xBEEFu, d.get(SB_PREFS_CRC));
  EXPECT_EQ(2u, d.get(SB_N_COUNTERS));
  ASSERT_EQ(2, d.n_ctr);
  EXPECT_EQ(0, d.ctr[0].slot); EXPECT_EQ(416u, d.ctr[0].dropped); EXPECT_EQ(14u, d.ctr[0].passed);
  EXPECT_EQ(1, d.ctr[1].slot); EXPECT_EQ(37u, d.ctr[1].dropped); EXPECT_EQ(0u, d.ctr[1].passed);
  ASSERT_EQ(2, d.n_rule);
  EXPECT_EQ('c', d.rule[0].kind); EXPECT_EQ(FLOW_THROTTLE, d.rule[0].mode); EXPECT_EQ(1800, d.rule[0].secs);
  EXPECT_TRUE(d.rule[0].has_left); EXPECT_EQ(604800u, d.rule[0].left); EXPECT_FALSE(d.rule[0].is_auto);
  EXPECT_EQ('r', d.rule[1].kind); EXPECT_TRUE(d.rule[1].is_auto); EXPECT_EQ(1800000000u, d.rule[1].expires);
  EXPECT_FALSE(d.rule[1].has_left);
  EXPECT_EQ(SB_PWR_RXPS_ACTIVE, d.get(SB_PWR_FLAGS));
}

TEST(StatsBundle, SixteenRulesPageAcrossPages) {
  StatsBundleIn in;
  fillStatus(in);
  FlowTable t; many(t, 16, 100000, 7);
  in.admin = true; in.flow = &t; in.prefs_crc = 0xBEEF; in.pwr_flags = 3;
  in.fair[0] = 31; in.fair[1] = 4; in.fair[3] = 120;
  uint8_t o[200];
  const int len[4] = {149, 145, 150, 70};
  const uint16_t c[4] = {0xF751, 0x6A00, 0xC955, 0xA64D};
  StatsBundleOut all[4];
  for (int p = 0; p < 4; p++) {
    int n = enc(in, p, o);
    EXPECT_EQ(len[p], n); EXPECT_EQ(c[p], crc(o, n));
    ASSERT_TRUE(sbDecode(o, n, &all[p]));
    EXPECT_EQ(4, all[p].pages); EXPECT_EQ(p, all[p].page);
    // every page carries the rule CRCs of page 0 (a change between pages is visible)
    EXPECT_EQ(all[0].get(SB_RULES_AUTO), all[p].get(SB_RULES_AUTO));
    EXPECT_EQ(all[0].get(SB_RULES_STATIC), all[p].get(SB_RULES_STATIC));
    EXPECT_TRUE(all[p].has(SB_RULES_AUTO));
  }
  EXPECT_EQ(-1, enc(in, 4, o));
  // every slot's counters and metadata arrive exactly once, in slot order
  int seen_ctr = 0, seen_rule = 0;
  for (int p = 0; p < 4; p++) {
    for (int i = 0; i < all[p].n_ctr; i++) { EXPECT_EQ(seen_ctr, all[p].ctr[i].slot); seen_ctr++; }
    for (int i = 0; i < all[p].n_rule; i++) { EXPECT_EQ(seen_rule, all[p].rule[i].slot); seen_rule++; }
  }
  EXPECT_EQ(16, seen_ctr); EXPECT_EQ(16, seen_rule);
  EXPECT_EQ(16u, all[0].get(SB_N_COUNTERS));
  EXPECT_LT(all[0].n_ctr, 16);   // a spill: page 0 says 16, carries fewer
}

TEST(StatsBundle, BoundaryLengths149_150_151) {
  struct Case { int n; uint32_t dropped, passed, fair; int unlimited; int len0; uint16_t crc0; int pages; };
  const Case cs[] = {
    {3, 1, 0, 200, 149, 149, 0xA57C, 1},     // fits with 1 B to spare
    {3, 1, 0, 20000, 150, 150, 0x68D9, 1},   // fits exactly
    {3, 1, 200, 5, 151, 132, 0x4BF7, 2},     // one byte too many: the last record moves to page 1
  };
  for (const Case& k : cs) {
    StatsBundleIn in;
    fillStatus(in);
    FlowTable t; many(t, k.n, k.dropped, k.passed);
    in.admin = true; in.flow = &t; in.prefs_crc = 0xBEEF; in.pwr_flags = 3; in.fair[0] = k.fair; in.fair[1] = 12;
    uint8_t big[1200], o[200];
    int u = sbEncode(in, 0, big, 1200);   // unlimited budget: how long would page 0 be?
    EXPECT_EQ(k.unlimited, u);
    int n = enc(in, 0, o);
    EXPECT_EQ(k.len0, n); EXPECT_EQ(k.crc0, crc(o, n));
    EXPECT_LE(n, SB_PAGE_MAX);
    StatsBundleOut d; ASSERT_TRUE(sbDecode(o, n, &d));
    EXPECT_EQ(k.pages, d.pages);
  }
}

// Sensors: SB_ENV_LPP carries the CayenneLPP bytes without channel 1 (docs/stats-bundle.md).
// Cases and sizes mirror admin_sensors*, readonly_sensors in the vectors.
static const uint8_t LPP_FULL_3[] = {0x01, 0x74, 0x01, 0x90, 0x01, 0x67, 0x00, 0x00,   // ch 1: battery, MCU temp
                                     0x02, 0x67, 0x00, 0xE1, 0x02, 0x68, 0x3C, 0x02, 0x73, 0x27, 0x1C};

static int envFrom(const uint8_t* lpp, int n, uint8_t* out) { return sbLppExclude(lpp, n, 1, out, SB_ENV_MAX); }

TEST(StatsBundleEnv, LppExcludeDropsChannelOneAndStopsOnUnknown) {
  uint8_t e[SB_ENV_MAX];
  int n = envFrom(LPP_FULL_3, sizeof(LPP_FULL_3), e);
  EXPECT_EQ("026700e102683c0273271c", hex(e, n));
  uint8_t junk[sizeof(LPP_FULL_3) + 3];
  memcpy(junk, LPP_FULL_3, sizeof(LPP_FULL_3));
  junk[sizeof(LPP_FULL_3)] = 9; junk[sizeof(LPP_FULL_3) + 1] = 0xFF; junk[sizeof(LPP_FULL_3) + 2] = 0;
  EXPECT_EQ(n, envFrom(junk, sizeof(junk), e));
  EXPECT_EQ(0, envFrom(LPP_FULL_3, 8, e));      // only channel 1: nothing
  EXPECT_EQ(0, envFrom(LPP_FULL_3, 3, e));      // truncated reading
  uint8_t many_[40 * 4];
  for (int i = 0; i < 40; i++) { many_[i * 4] = (uint8_t)(2 + i); many_[i * 4 + 1] = 103; many_[i * 4 + 2] = 0; many_[i * 4 + 3] = 1; }
  EXPECT_EQ(SB_ENV_MAX, envFrom(many_, sizeof(many_), e));   // whole readings, up to the cap
}

TEST(StatsBundleEnv, SensorsOnPage0) {
  uint8_t e[SB_ENV_MAX], o[200];
  int el = envFrom(LPP_FULL_3, sizeof(LPP_FULL_3), e);
  StatsBundleIn in;
  fillStatus(in);
  FlowTable t; t.clearAll();
  in.admin = true; in.flow = &t; in.prefs_crc = 0xBEEF; in.pwr_flags = SB_PWR_RXGAIN_ACTIVE;
  in.fair[0] = 31; in.fair[1] = 4; in.fair[3] = 120;
  in.pwr_flags = 2; in.env = e; in.env_len = (uint8_t)el;
  int n = enc(in, 0, o);
  EXPECT_EQ(93, n); EXPECT_EQ(0x6A05, crc(o, n));            // empty table: 11 B env + 2 B header
  StatsBundleOut d; ASSERT_TRUE(sbDecode(o, n, &d));
  EXPECT_EQ(1, d.pages);
  ASSERT_EQ(11, d.env_len);
  EXPECT_EQ("026700e102683c0273271c", hex(d.env, d.env_len));
  twoRules(t);
  n = enc(in, 0, o);
  EXPECT_EQ(129, n); EXPECT_EQ(0xFF10, crc(o, n));           // status + 2 rules + 3 sensors, one page
  ASSERT_TRUE(sbDecode(o, n, &d));
  EXPECT_EQ(1, d.pages); EXPECT_EQ(2, d.n_rule); EXPECT_EQ(11, d.env_len);
  in.env = NULL; in.env_len = 0;                             // no sensors: no record
  n = enc(in, 0, o);
  EXPECT_EQ(116, n);
  ASSERT_TRUE(sbDecode(o, n, &d));
  EXPECT_EQ(0, d.env_len);
}

TEST(StatsBundleEnv, BigRecordSpillsToPage1) {
  uint8_t e[124], o[200];
  for (int i = 0; i < 31; i++) { e[i * 4] = (uint8_t)(2 + i); e[i * 4 + 1] = 103; e[i * 4 + 2] = 0; e[i * 4 + 3] = (uint8_t)(202 + i); }
  StatsBundleIn in;
  fillStatus(in);
  FlowTable t; twoRules(t);
  in.admin = true; in.flow = &t; in.prefs_crc = 0xBEEF; in.pwr_flags = 2;
  in.fair[0] = 31; in.fair[1] = 4; in.fair[3] = 120;
  in.env = e; in.env_len = 124;
  const int len[3] = {82, 145, 35};
  const uint16_t c[3] = {0xA16B, 0xBDF8, 0x1083};
  StatsBundleOut d[3];
  for (int p = 0; p < 3; p++) {
    int n = enc(in, p, o);
    EXPECT_EQ(len[p], n); EXPECT_EQ(c[p], crc(o, n));
    ASSERT_TRUE(sbDecode(o, n, &d[p]));
    EXPECT_EQ(3, d[p].pages);
  }
  EXPECT_EQ(-1, enc(in, 3, o));
  EXPECT_EQ(0, d[0].env_len);          // page 0 keeps status + CRCs, the record is whole on page 1
  EXPECT_EQ(124, d[1].env_len);
  EXPECT_EQ(0, memcmp(e, d[1].env, 124));
  EXPECT_EQ(2, d[1].n_ctr + d[2].n_ctr);
  EXPECT_EQ(2, d[2].n_rule);
  in.env_len = SB_ENV_MAX + 1;         // over the cap: dropped, never truncated
  int n = enc(in, 0, o);
  ASSERT_TRUE(sbDecode(o, n, &d[0]));
  EXPECT_EQ(0, d[0].env_len);
  EXPECT_EQ(1, d[0].pages);
}

TEST(StatsBundleEnv, ReadOnlyGetsSensorsOnOnePage) {
  uint8_t e[SB_ENV_MAX], o[200];
  int el = envFrom(LPP_FULL_3, sizeof(LPP_FULL_3), e);
  StatsBundleIn in;
  fillStatus(in);
  FlowTable t; twoRules(t);
  in.admin = false; in.flow = &t; in.env = e; in.env_len = (uint8_t)el;
  int n = enc(in, 0, o);
  EXPECT_EQ(73, n); EXPECT_EQ(0x9166, crc(o, n));
  StatsBundleOut d; ASSERT_TRUE(sbDecode(o, n, &d));
  EXPECT_EQ(11, d.env_len); EXPECT_FALSE(d.has(SB_RULES_AUTO));
}

TEST(StatsBundle, NeverExceedsBudget) {
  StatsBundleIn in;
  fillStatus(in);
  FlowTable t; many(t, 16, 4000000000u, 4000000000u);
  for (int i = 0; i < 16; i++) t.e[i].r.expires = 4000000000u;
  in.admin = true; in.flow = &t; in.prefs_crc = 0xFFFF; in.pwr_flags = 15;
  for (int k = 0; k < 4; k++) in.fair[k] = 0xFFFFFFFFu;
  for (int id = 1; id <= SB_LAST_STATUS_ID; id++) {
    if (id != SB_NOISE && id != SB_RSSI && id != SB_SNR4) in.v[id] = 0xFFFFFFFFu;
  }
  uint8_t o[200];
  StatsBundleOut d;
  int total_ctr = 0, total_rule = 0;
  for (int p = 0; p < SB_MAX_PAGES; p++) {
    int n = enc(in, p, o);
    if (n < 0) break;
    EXPECT_LE(n, SB_PAGE_MAX);
    ASSERT_TRUE(sbDecode(o, n, &d));
    total_ctr += d.n_ctr; total_rule += d.n_rule;
  }
  EXPECT_EQ(16, total_ctr); EXPECT_EQ(16, total_rule);
}

TEST(StatsBundle, DecoderSkipsUnknownIdsAndRejectsJunk) {
  uint8_t b[] = {1, 0x01, (62 << 2), 0x05, (61 << 2) | 1, 0x02, 0xAA, 0xBB, (SB_BATT_MV << 2), 0x94, 0x1D};
  StatsBundleOut d;
  ASSERT_TRUE(sbDecode(b, sizeof(b), &d));
  EXPECT_EQ(3732u, d.get(SB_BATT_MV));
  uint8_t v2[] = {2, 0x01};
  EXPECT_FALSE(sbDecode(v2, 2, &d));                 // unknown version
  uint8_t trunc[] = {1, 0x01, (61 << 2) | 1, 0x05, 0xAA};
  EXPECT_FALSE(sbDecode(trunc, sizeof(trunc), &d));  // length past the end
  uint8_t wt[] = {1, 0x01, (3 << 2) | 2, 0};
  EXPECT_FALSE(sbDecode(wt, sizeof(wt), &d));        // reserved wire type
  uint8_t pg[] = {1, 0x21};
  EXPECT_FALSE(sbDecode(pg, 2, &d));                 // page 2 of 1
}

TEST(StatsBundle, RuleChangeMovesSlots) {
  // The rule CRC on page 0 tracks the table; slot ids move on add/del.
  StatsBundleIn in;
  fillStatus(in);
  FlowTable t; twoRules(t);
  in.admin = true; in.flow = &t;
  uint8_t o[200]; StatsBundleOut a, b;
  int n = enc(in, 0, o); ASSERT_TRUE(sbDecode(o, n, &a));
  t.add(R('a', 0x11223344u, 4, FLOW_DRY, 0, true, 0, 0), 0);
  n = enc(in, 0, o); ASSERT_TRUE(sbDecode(o, n, &b));
  EXPECT_NE(a.get(SB_RULES_AUTO), b.get(SB_RULES_AUTO));
  EXPECT_EQ(a.get(SB_RULES_STATIC), b.get(SB_RULES_STATIC));
  EXPECT_EQ('a', b.rule[0].kind); EXPECT_EQ(0, b.rule[0].slot);   // 'a' sorts first: the old slots shifted
  EXPECT_EQ('c', b.rule[1].kind); EXPECT_EQ(1, b.rule[1].slot);
}

static const StatsRegion RG_CZ[] = {{"cz", "", 1}, {"cz-ulk", "cz", 1}, {"cz-sudety", "cz", 1}, {"cs", "*", 1}};
// the same map, other insertion order and spelling ('#', parent "*")
static const StatsRegion RG_CZ_ALT[] = {{"cs", "*", 1}, {"cz-sudety", "#cz", 1}, {"cz-ulk", "cz", 1}, {"#cz", NULL, 1}};

static StatsPrefs P1() {
  StatsPrefs p;
  memset(&p, 0, sizeof(p));
  p.freq_mhz = 869.432f; p.bw_khz = 62.5f; p.sf = 8; p.cr = 8; p.tx_dbm = 22; p.name = "mast-three";
  p.flood_max = 8; p.flood_max_advert = 3; p.path_hash_mode = 1; p.powersaving = 1; p.rx_boosted_gain = 1;
  p.home = "cz-ulk"; p.regions = RG_CZ; p.n_regions = 4;
  return p;
}

// Expected values: test/vectors/stats_bundle_vectors.json ("prefs") and the
// reference prefs_canonical() in gen_stats_bundle_vectors.py.
TEST(StatsPrefsCrc, MatchesPythonReference) {
  EXPECT_EQ(0xD5FD, sbPrefsCrc(P1()));
  StatsPrefs q;
  memset(&q, 0, sizeof(q));
  q.freq_mhz = 869.432f; q.bw_khz = 62.5f; q.sf = 8; q.cr = 8; q.tx_dbm = -9; q.name = "x1-\xc4\x8d" "e" "\xc5\xa1";
  q.advert_interval = 120; q.flood_advert_interval = 12; q.flood_max = 64; q.flood_max_unscoped = 64;
  q.flood_max_advert = 64; q.path_hash_mode = 2; q.disable_fwd = 1; q.rxps_enabled = 1; q.rxps_rx_us = 7500;
  q.rxps_sleep_us = 30000; q.rxps_level = 2; q.rxps_preamble = 16; q.bridge_enabled = 1;
  static const StatsRegion rq[] = {{"cz", "", 1}, {"cz-kvk", "cz", 0}};
  q.home = "*"; q.regions = rq; q.n_regions = 2;
  EXPECT_EQ(0xDC8C, sbPrefsCrc(q));
}

TEST(StatsPrefsCrc, RegionsAreOrderIndependent) {
  StatsPrefs p = P1(), q = P1();
  q.home = "#cz-ulk"; q.regions = RG_CZ_ALT;
  EXPECT_EQ(sbPrefsCrc(p), sbPrefsCrc(q));
  EXPECT_EQ(0xD5FD, sbPrefsCrc(q));
}

TEST(StatsPrefsCrc, RegionsMatter) {
  StatsPrefs p = P1();
  p.home = "*"; p.regions = NULL; p.n_regions = 0;
  EXPECT_EQ(0x0B49, sbPrefsCrc(p));               // no map, no home
  p.home = NULL;
  EXPECT_EQ(0x0B49, sbPrefsCrc(p));               // NULL home = "*" = none
  static const StatsRegion two[] = {{"cz-ulk", "cz", 1}, {"cz", "*", 1}};
  p.home = "cz-ulk"; p.regions = two; p.n_regions = 2;
  EXPECT_EQ(0x7A3A, sbPrefsCrc(p));
  static const StatsRegion denied[] = {{"cz-ulk", "cz", 0}, {"cz", "*", 1}};
  p.regions = denied;
  EXPECT_EQ(0x6A1B, sbPrefsCrc(p));               // flood allow/deny is covered
  uint16_t base = sbPrefsCrc(P1());
  p = P1(); p.home = "cz"; EXPECT_NE(base, sbPrefsCrc(p));
  p = P1(); p.n_regions = 3; EXPECT_NE(base, sbPrefsCrc(p));
  static const StatsRegion moved[] = {{"cz", "", 1}, {"cz-ulk", "cz", 1}, {"cz-sudety", "cs", 1}, {"cs", "*", 1}};
  p = P1(); p.regions = moved; EXPECT_NE(base, sbPrefsCrc(p));
  static const StatsRegion orphan[] = {{"cz", "", 1}, {"cz-ulk", "cz", 1}, {"cz-sudety", "?", 1}, {"cs", "*", 1}};
  p = P1(); p.regions = orphan; EXPECT_NE(base, sbPrefsCrc(p));
}

TEST(StatsPrefsCrc, EveryFieldMatters) {
  uint16_t base = sbPrefsCrc(P1());
  StatsPrefs p = P1(); p.sf = 9; EXPECT_NE(base, sbPrefsCrc(p));
  p = P1(); p.freq_mhz = 869.525f; EXPECT_NE(base, sbPrefsCrc(p));
  p = P1(); p.name = "tth-ltn"; EXPECT_NE(base, sbPrefsCrc(p));
  p = P1(); p.disable_fwd = 1; EXPECT_NE(base, sbPrefsCrc(p));
  p = P1(); p.bridge_enabled = 1; EXPECT_NE(base, sbPrefsCrc(p));
}

int main(int argc, char** argv) {
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
