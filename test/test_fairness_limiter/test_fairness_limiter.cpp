#include <gtest/gtest.h>
#include <string>
#include "helpers/FairnessLimiter.h"

using namespace mesh;

// PAYLOAD_VER_1 = 0, so a plain route|type header is already version 1.
static Packet makePacket(uint8_t route, uint8_t type, std::initializer_list<uint8_t> payload) {
    Packet p;
    p.header = route | (type << PH_TYPE_SHIFT);
    p.payload_len = 0;
    for (uint8_t b : payload) p.payload[p.payload_len++] = b;
    p.path_len = 0;
    return p;
}

// ── classification ───────────────────────────────────────────────────────────

TEST(FairnessLimiter, DirectIsNeverLimited) {
    FairnessLimiter fl;   // zero tokens everywhere (no refill yet)
    Packet p = makePacket(ROUTE_TYPE_DIRECT, PAYLOAD_TYPE_TXT_MSG, {0x10, 0x22});
    for (int i = 0; i < 100; i++) EXPECT_TRUE(fl.allowPacket(&p));
    EXPECT_EQ(fl.deniedSenderNormal(), 0u);
}

TEST(FairnessLimiter, UnclassifiedTypesAllowedThrough) {
    FairnessLimiter fl;   // zero tokens: if these were classified, they'd deny
    Packet ack = makePacket(ROUTE_TYPE_FLOOD, PAYLOAD_TYPE_ACK, {1, 2, 3, 4});
    EXPECT_TRUE(fl.allowPacket(&ack));
    EXPECT_EQ(fl.deniedGroup() + fl.deniedSenderNormal() + fl.deniedSenderLow(), 0u);
}

TEST(FairnessLimiter, MalformedShortPayloadAllowedThrough) {
    FairnessLimiter fl;
    Packet grp = makePacket(ROUTE_TYPE_FLOOD, PAYLOAD_TYPE_GRP_TXT, {});
    EXPECT_TRUE(fl.allowPacket(&grp));                 // no payload[0] to read
    Packet txt = makePacket(ROUTE_TYPE_FLOOD, PAYLOAD_TYPE_TXT_MSG, {0x10});
    EXPECT_TRUE(fl.allowPacket(&txt));                 // no payload[1] to read
    EXPECT_EQ(fl.deniedGroup() + fl.deniedSenderNormal(), 0u);
}

// ── group bucket (GRP_TXT keyed by payload[0] = channel hash) ────────────────

TEST(FairnessLimiter, GroupBucketDrainsThenDenies) {
    FairnessLimiter fl;
    fl.refillGroup();   // 1 token per bucket
    Packet p = makePacket(ROUTE_TYPE_FLOOD, PAYLOAD_TYPE_GRP_TXT, {0xEF, 0, 0});
    EXPECT_TRUE(fl.allowPacket(&p));    // consumes the single token
    EXPECT_FALSE(fl.allowPacket(&p));   // bucket empty
    EXPECT_EQ(fl.deniedGroup(), 1u);
}

TEST(FairnessLimiter, GroupRefillRestoresOneToken) {
    FairnessLimiter fl;
    fl.refillGroup();
    Packet p = makePacket(ROUTE_TYPE_FLOOD, PAYLOAD_TYPE_GRP_TXT, {0xEF, 0, 0});
    EXPECT_TRUE(fl.allowPacket(&p));
    EXPECT_FALSE(fl.allowPacket(&p));
    fl.refillGroup();
    EXPECT_TRUE(fl.allowPacket(&p));
    EXPECT_FALSE(fl.allowPacket(&p));
}

TEST(FairnessLimiter, GroupCapBoundsTheBurst) {
    FairnessLimiter fl;
    for (int i = 0; i < 10 * FAIRNESS_GROUP_CAP; i++) fl.refillGroup();
    Packet p = makePacket(ROUTE_TYPE_FLOOD, PAYLOAD_TYPE_GRP_TXT, {0xEF, 0, 0});
    int allowed = 0;
    for (int i = 0; i < 10 * FAIRNESS_GROUP_CAP; i++) {
        if (fl.allowPacket(&p)) allowed++;
    }
    EXPECT_EQ(allowed, FAIRNESS_GROUP_CAP);
}

// The masks make collisions expected: 0xEF and 0xEF^0x20 share a 5-bit bucket,
// while 0xEE does not. This documents the approximation, it is not a bug.
TEST(FairnessLimiter, GroupBucketsCollideOnMask) {
    FairnessLimiter fl;
    fl.refillGroup();
    Packet a = makePacket(ROUTE_TYPE_FLOOD, PAYLOAD_TYPE_GRP_TXT, {0xEF, 0, 0});
    Packet b = makePacket(ROUTE_TYPE_FLOOD, PAYLOAD_TYPE_GRP_TXT, {(uint8_t)(0xEF ^ 0x20), 0, 0});
    Packet c = makePacket(ROUTE_TYPE_FLOOD, PAYLOAD_TYPE_GRP_TXT, {0xEE, 0, 0});
    EXPECT_TRUE(fl.allowPacket(&a));
    EXPECT_FALSE(fl.allowPacket(&b));   // same bucket as a
    EXPECT_TRUE(fl.allowPacket(&c));    // its own bucket
}

// ── sender-normal bucket (TXT_MSG etc. keyed by payload[1] = 1 B src hash) ───

TEST(FairnessLimiter, SenderBucketKeysOnSrcHash) {
    FairnessLimiter fl;
    fl.refillSenderNormal();
    // dest 0x10 src 0x22 vs dest 0x99 src 0x22: SAME sender, same bucket
    Packet a = makePacket(ROUTE_TYPE_FLOOD, PAYLOAD_TYPE_TXT_MSG, {0x10, 0x22, 0, 0});
    Packet b = makePacket(ROUTE_TYPE_FLOOD, PAYLOAD_TYPE_TXT_MSG, {0x99, 0x22, 0, 0});
    EXPECT_TRUE(fl.allowPacket(&a));
    EXPECT_FALSE(fl.allowPacket(&b));
    EXPECT_EQ(fl.deniedSenderNormal(), 1u);
}

TEST(FairnessLimiter, SenderHashes00AndFFAreOrdinaryBuckets) {
    // Real senders on the mesh, and every ANON_REQ with such an ephemeral key.
    FairnessLimiter fl;
    fl.refillSenderNormal();
    fl.refillSenderLow();
    Packet z = makePacket(ROUTE_TYPE_FLOOD, PAYLOAD_TYPE_TXT_MSG, {0x10, 0x00, 0, 0});
    Packet f = makePacket(ROUTE_TYPE_FLOOD, PAYLOAD_TYPE_TXT_MSG, {0x10, 0xFF, 0, 0});
    Packet a = makePacket(ROUTE_TYPE_FLOOD, PAYLOAD_TYPE_ADVERT, {0xFF, 0, 0});
    EXPECT_TRUE(fl.allowPacket(&z));
    EXPECT_TRUE(fl.allowPacket(&f));
    EXPECT_TRUE(fl.allowPacket(&a));
    EXPECT_FALSE(fl.allowPacket(&z));   // and they are still limited like any other
}

// ── advert bucket (keyed by payload[0] = pubkey first byte) ──────────────────

TEST(FairnessLimiter, AdvertBucketIsSeparateFromGroupBucket) {
    FairnessLimiter fl;
    fl.refillSenderLow();
    // no group refill: a GRP_TXT with the same first byte must NOT be allowed
    // via the advert bucket, and the advert must not touch the group counter.
    Packet adv = makePacket(ROUTE_TYPE_FLOOD, PAYLOAD_TYPE_ADVERT, {0x42, 0, 0});
    Packet grp = makePacket(ROUTE_TYPE_FLOOD, PAYLOAD_TYPE_GRP_TXT, {0x42, 0, 0});
    EXPECT_TRUE(fl.allowPacket(&adv));
    EXPECT_FALSE(fl.allowPacket(&grp));
    EXPECT_EQ(fl.deniedSenderLow(), 0u);
    EXPECT_EQ(fl.deniedGroup(), 1u);
}

TEST(FairnessLimiter, AdvertCapIsLow) {
    FairnessLimiter fl;
    for (int i = 0; i < 100; i++) fl.refillSenderLow();
    Packet adv = makePacket(ROUTE_TYPE_FLOOD, PAYLOAD_TYPE_ADVERT, {0x42, 0, 0});
    int allowed = 0;
    for (int i = 0; i < 100; i++) {
        if (fl.allowPacket(&adv)) allowed++;
    }
    EXPECT_EQ(allowed, FAIRNESS_SENDER_LOW_CAP);
}

// ── transport-flood route is a flood too ─────────────────────────────────────

TEST(FairnessLimiter, TransportFloodIsLimitedLikeFlood) {
    FairnessLimiter fl;   // zero tokens
    Packet p = makePacket(ROUTE_TYPE_TRANSPORT_FLOOD, PAYLOAD_TYPE_GRP_TXT, {0xEF, 0, 0});
    EXPECT_FALSE(fl.allowPacket(&p));
    EXPECT_EQ(fl.deniedGroup(), 1u);
}

// ── runtime cap tuning ───────────────────────────────────────────────────────

TEST(FairnessLimiter, SetCapZeroRestoresDefault) {
    FairnessLimiter fl;
    fl.setGroupCap(5);
    EXPECT_EQ(fl.groupCap(), 5);
    fl.setGroupCap(0);                       // 0 = restore build default
    EXPECT_EQ(fl.groupCap(), FAIRNESS_GROUP_CAP);
}

TEST(FairnessLimiter, SetSenderCapOverridesDefault) {
    FairnessLimiter fl;
    fl.setSenderNormalCap(100);
    for (int i = 0; i < 200; i++) fl.refillSenderNormal();   // fill to the raised cap
    Packet p = makePacket(ROUTE_TYPE_FLOOD, PAYLOAD_TYPE_TXT_MSG, {0x10, 0x22, 0, 0});
    int allowed = 0;
    for (int i = 0; i < 200; i++) if (fl.allowPacket(&p)) allowed++;
    EXPECT_EQ(allowed, 100);                 // the new cap, not the build default
}

// ── grid: which buckets we shed ──────────────────────────────────────────────

TEST(FairnessLimiter, GridReportsDeniedBuckets) {
    FairnessLimiter fl;
    fl.refillGroup();                        // 1 token per group bucket
    // 0xEF -> bucket 0x0F; first passes, then 2 denies on that bucket
    Packet g = makePacket(ROUTE_TYPE_FLOOD, PAYLOAD_TYPE_GRP_TXT, {0xEF, 0, 0});
    fl.allowPacket(&g);                       // consumes the token
    fl.allowPacket(&g);                       // deny 1
    fl.allowPacket(&g);                       // deny 2
    char grid[180];
    fl.formatGrid(grid, sizeof(grid));
    std::string s(grid);
    EXPECT_NE(s.find("group(cap " + std::to_string(FAIRNESS_GROUP_CAP) + "):"), std::string::npos);
    EXPECT_NE(s.find("0f=2"), std::string::npos);   // bucket 0x0f denied twice
    EXPECT_NE(s.find("sender(cap " + std::to_string(FAIRNESS_SENDER_NORMAL_CAP) + "): -"),
              std::string::npos);                    // nothing shed there
}

TEST(FairnessLimiter, GridIsNonDestructive) {
    FairnessLimiter fl;
    Packet g = makePacket(ROUTE_TYPE_FLOOD, PAYLOAD_TYPE_GRP_TXT, {0xEF, 0, 0});
    fl.allowPacket(&g);                       // zero tokens -> deny 1
    char a[180], b[180];
    fl.formatGrid(a, sizeof(a));
    fl.formatGrid(b, sizeof(b));
    EXPECT_STREQ(a, b);                       // repeated calls give the same picture
}

// ── per-origin advert window (issue #2) and dry-run (issue #1) ──────────────

static Packet makeAdvert(uint8_t k0, uint8_t k1 = 0xAA) {
    return makePacket(ROUTE_TYPE_FLOOD, PAYLOAD_TYPE_ADVERT, {k0, k1, 0x01, 0x02, 0x03});
}
static const uint32_t HOUR = 3600UL * 1000UL;

TEST(AdvertWindow, OffByDefault) {
    FairnessLimiter fl;
    fl.setBucketsEnabled(false);              // isolate the window from the buckets
    Packet a = makeAdvert(0xDF);
    for (int i = 0; i < 10; i++) EXPECT_TRUE(fl.allowPacket(&a, i * 60000));
    EXPECT_EQ(fl.deniedWindow(), 0u);
}

TEST(AdvertWindow, OncePerWindowPerOrigin) {
    FairnessLimiter fl;
    fl.setBucketsEnabled(false);
    fl.advertWindow().setHours(12);
    Packet cp1 = makeAdvert(0xDF), other = makeAdvert(0x42);
    EXPECT_TRUE(fl.allowPacket(&cp1, 0));
    for (int m = 1; m < 12 * 60; m++) EXPECT_FALSE(fl.allowPacket(&cp1, m * 60000UL));   // every minute
    EXPECT_EQ(fl.lastShed(), FAIR_SHED_WINDOW);
    EXPECT_TRUE(fl.allowPacket(&other, 5 * HOUR));    // a different origin is unaffected
    EXPECT_EQ(fl.lastShed(), FAIR_SHED_NONE);
    EXPECT_TRUE(fl.allowPacket(&cp1, 12 * HOUR));     // window over: one more pass
    EXPECT_FALSE(fl.allowPacket(&cp1, 12 * HOUR + 1));
    EXPECT_EQ(fl.deniedWindow(), 12u * 60 - 1 + 1);
}

TEST(AdvertWindow, KeyIsFourBytesOfPubkey) {
    FairnessLimiter fl;
    fl.setBucketsEnabled(false);
    fl.advertWindow().setHours(1);
    Packet a = makeAdvert(0xDF, 0x33), b = makeAdvert(0xDF, 0x34);   // same 1st byte only
    EXPECT_TRUE(fl.allowPacket(&a, 0));
    EXPECT_TRUE(fl.allowPacket(&b, 0));
}

TEST(AdvertWindow, DirectAndShortAdvertsUntouched) {
    FairnessLimiter fl;
    fl.setBucketsEnabled(false);
    fl.advertWindow().setHours(24);
    Packet d = makePacket(ROUTE_TYPE_DIRECT, PAYLOAD_TYPE_ADVERT, {0xDF, 0x33, 1, 2});
    Packet s = makePacket(ROUTE_TYPE_FLOOD, PAYLOAD_TYPE_ADVERT, {0xDF, 0x33});
    for (int i = 0; i < 3; i++) {
        EXPECT_TRUE(fl.allowPacket(&d, 0));
        EXPECT_TRUE(fl.allowPacket(&s, 0));
    }
    EXPECT_EQ(fl.deniedWindow(), 0u);
}

TEST(AdvertWindow, SurvivesMillisWrap) {
    FairnessLimiter fl;
    fl.setBucketsEnabled(false);
    fl.advertWindow().setHours(1);
    Packet a = makeAdvert(0xDF);
    uint32_t t0 = 0xFFFFFFFFu - 1000;
    EXPECT_TRUE(fl.allowPacket(&a, t0));
    EXPECT_FALSE(fl.allowPacket(&a, t0 + 30 * 60000UL));   // wrapped, still inside the hour
    EXPECT_TRUE(fl.allowPacket(&a, t0 + HOUR));
}

TEST(AdvertWindow, FullRingEvictsOldestAndCountsIt) {
    FairnessLimiter fl;
    fl.setBucketsEnabled(false);
    AdvertWindow& w = fl.advertWindow();
    w.setHours(24);
    for (int i = 0; i < w.capacity() + 1; i++) {
        Packet a = makeAdvert((uint8_t)(i & 0xFF), (uint8_t)(i >> 8));
        EXPECT_TRUE(fl.allowPacket(&a, 0));
    }
    EXPECT_EQ(w.count(), w.capacity());
    EXPECT_EQ(w.evicted(), 1u);
    Packet first = makeAdvert(0, 0);                  // the evicted one passes again
    EXPECT_TRUE(fl.allowPacket(&first, 1000));
    Packet last = makeAdvert((uint8_t)(w.capacity() & 0xFF), (uint8_t)(w.capacity() >> 8));
    EXPECT_FALSE(fl.allowPacket(&last, 1000));         // a recent one is still held
}

TEST(AdvertWindow, HeldAdvertDoesNotTakeABucketToken) {
    FairnessLimiter fl;
    fl.refillSenderLow();                     // 1 advert token per bucket
    fl.advertWindow().setHours(1);
    Packet cp1 = makeAdvert(0x5F);            // 0x5F and 0xDF share a 7-bit bucket
    Packet innocent = makeAdvert(0xDF);
    EXPECT_TRUE(fl.allowPacket(&cp1, 0));     // takes the only token
    fl.refillSenderLow();
    EXPECT_FALSE(fl.allowPacket(&cp1, 60000)); // held by the window, token untouched
    EXPECT_TRUE(fl.allowPacket(&innocent, 60000));
    EXPECT_EQ(fl.deniedSenderLow(), 0u);
}

TEST(DryRun, CountsButForwards) {
    FairnessLimiter fl;                       // zero tokens everywhere
    fl.setDryRun(true);
    fl.advertWindow().setHours(1);
    Packet g = makePacket(ROUTE_TYPE_FLOOD, PAYLOAD_TYPE_GRP_TXT, {0xEF, 0, 0});
    EXPECT_TRUE(fl.allowPacket(&g, 0));
    EXPECT_EQ(fl.lastShed(), FAIR_SHED_GROUP);
    EXPECT_EQ(fl.deniedGroup(), 1u);
    Packet a = makeAdvert(0xDF);
    fl.refillSenderLow();
    EXPECT_TRUE(fl.allowPacket(&a, 0));       // first: passes on its merits
    EXPECT_EQ(fl.lastShed(), FAIR_SHED_NONE);
    EXPECT_TRUE(fl.allowPacket(&a, 1000));    // repeat: would be held
    EXPECT_EQ(fl.lastShed(), FAIR_SHED_WINDOW);
    EXPECT_EQ(fl.deniedWindow(), 1u);
}

TEST(DryRun, SameVerdictsAsEnforcing) {
    // Dry-run must predict enforcement exactly: a shed packet takes no token
    // and records no window entry in either mode.
    FairnessLimiter real, dry;
    dry.setDryRun(true);
    real.advertWindow().setHours(2);
    dry.advertWindow().setHours(2);
    real.refillSenderLow();
    dry.refillSenderLow();
    uint32_t t = 0;
    for (int i = 0; i < 200; i++, t += 47000) {
        Packet a = makeAdvert((uint8_t)(i % 3 == 0 ? 0xDF : i), 0x10);
        if (i % 40 == 0) { real.refillSenderLow(); dry.refillSenderLow(); }
        bool r = real.allowPacket(&a, t);
        dry.allowPacket(&a, t);
        EXPECT_EQ(r, real.lastShed() == FAIR_SHED_NONE);
        EXPECT_EQ(real.lastShed(), dry.lastShed()) << "i=" << i;
    }
    EXPECT_EQ(real.deniedWindow(), dry.deniedWindow());
    EXPECT_EQ(real.deniedSenderLow(), dry.deniedSenderLow());
}

TEST(DryRun, ShedAirtimeAccumulatesPerReason) {
    FairnessLimiter fl;
    fl.addShedAirtime(FAIR_SHED_WINDOW, 900);
    fl.addShedAirtime(FAIR_SHED_WINDOW, 850);
    fl.addShedAirtime(FAIR_SHED_GROUP, 300);
    fl.addShedAirtime(FAIR_SHED_N, 99999);    // out of range: ignored
    EXPECT_EQ(fl.shedAirtimeMs(FAIR_SHED_WINDOW), 1750u);
    EXPECT_EQ(fl.shedAirtimeMs(FAIR_SHED_GROUP), 300u);
    EXPECT_EQ(fl.shedAirtimeMs(FAIR_SHED_SENDER), 0u);
}

int main(int argc, char** argv) {
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
