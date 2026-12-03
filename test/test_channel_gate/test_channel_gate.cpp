#include <gtest/gtest.h>
#include "helpers/ChannelGate.h"

// ── HashThrottle ─────────────────────────────────────────────────────────────

TEST(HashThrottle, ZeroSecsBlocksEverything) {
    HashThrottle t;
    for (uint32_t ms = 0; ms < 10 * 60 * 1000; ms += 30 * 1000) EXPECT_FALSE(t.pass(0, 0, ms));
}

TEST(HashThrottle, FirstMatchAfterBootPasses) {
    HashThrottle t;
    EXPECT_TRUE(t.pass(0, 60, 123456));
    EXPECT_FALSE(t.pass(0, 60, 123457));
}

TEST(HashThrottle, OnePassPerWindow) {
    HashThrottle t;
    EXPECT_TRUE(t.pass(0, 60, 0 + 1));
    EXPECT_FALSE(t.pass(0, 60, 59999));
    EXPECT_TRUE(t.pass(0, 60, 60001));
    EXPECT_FALSE(t.pass(0, 60, 60002));
}

TEST(HashThrottle, OverRateDoesNotExtendWindow) {
    HashThrottle t;
    EXPECT_TRUE(t.pass(0, 60, 1000));
    // hammering inside the window must not push the next pass further out
    for (uint32_t ms = 2000; ms < 61000; ms += 1000) EXPECT_FALSE(t.pass(0, 60, ms));
    EXPECT_TRUE(t.pass(0, 60, 61000));
}

TEST(HashThrottle, SlotsAreIndependent) {
    HashThrottle t;
    EXPECT_TRUE(t.pass(0, 60, 1000));
    EXPECT_TRUE(t.pass(1, 60, 1001));
    EXPECT_FALSE(t.pass(0, 60, 1002));
    EXPECT_FALSE(t.pass(1, 60, 1003));
}

TEST(HashThrottle, RemoveShiftsLaterSlotsDown) {
    HashThrottle t;
    EXPECT_TRUE(t.pass(0, 60, 1000));    // slot 0 used
    EXPECT_TRUE(t.pass(1, 60, 1000));    // slot 1 used
    t.remove(0);                         // old slot 1 is now slot 0
    EXPECT_FALSE(t.pass(0, 60, 2000));   // still inside ITS window
    EXPECT_TRUE(t.pass(1, 60, 2000));    // freed slot starts fresh
}

TEST(HashThrottle, SurvivesMillisWrap) {
    HashThrottle t;
    EXPECT_TRUE(t.pass(0, 60, 0xFFFFFF00u));
    EXPECT_FALSE(t.pass(0, 60, 0x00000100u));            // 512 ms later, across the wrap
    EXPECT_TRUE(t.pass(0, 60, 0xFFFFFF00u + 60000u));    // wraps to 60 s later
}

TEST(HashThrottle, BadSlotNeverPasses) {
    HashThrottle t;
    EXPECT_FALSE(t.pass(-1, 60, 0));
    EXPECT_FALSE(t.pass(HASH_THROTTLE_SLOTS, 60, 0));
}

// ── msgAgeCheck ──────────────────────────────────────────────────────────────

static const uint32_t NOW = 1793625936;   // 2026-11-02 13:25 UTC

TEST(MsgAge, OffWhenZero) {
    EXPECT_EQ(msgAgeCheck(0, NOW, 0), MSG_AGE_OFF);
}

TEST(MsgAge, InactiveWhileClockUnset) {
    // RTC-less repeater after boot: 15 May 2024
    EXPECT_EQ(msgAgeCheck(1715770351, 1715770351 + 3600, 60), MSG_AGE_CLOCK_UNSET);
    EXPECT_EQ(msgAgeCheck(0, MSG_AGE_CLOCK_VALID_FROM - 1, 60), MSG_AGE_CLOCK_UNSET);
}

TEST(MsgAge, FreshAndOldAroundTheLimit) {
    EXPECT_EQ(msgAgeCheck(NOW - 60 * 60, NOW, 60), MSG_AGE_FRESH);       // exactly the limit
    EXPECT_EQ(msgAgeCheck(NOW - 60 * 60 - 1, NOW, 60), MSG_AGE_OLD);
}

TEST(MsgAge, FutureIsNeverOld) {
    EXPECT_EQ(msgAgeCheck(NOW + 8 * 3600, NOW, 1), MSG_AGE_FRESH);
    EXPECT_EQ(msgAgeCheck(0xFFFFFFFFu, NOW, 1), MSG_AGE_FRESH);
}

TEST(MsgAge, SenderWithUnsetClockIsOld) {
    // companion that never got a time sync stamps 2024 -- that IS what the
    // limit drops; documented trade-off, measured on the CZ mesh 2. 11. 2026
    EXPECT_EQ(msgAgeCheck(1715770351, NOW, MSG_AGE_MAX_MINUTES), MSG_AGE_OLD);
    EXPECT_EQ(msgAgeCheck(0, NOW, MSG_AGE_MAX_MINUTES), MSG_AGE_OLD);
}

TEST(MsgAge, WeekLimitDoesNotOverflow) {
    EXPECT_EQ(msgAgeCheck(NOW - 10080u * 60u, NOW, MSG_AGE_MAX_MINUTES), MSG_AGE_FRESH);
    EXPECT_EQ(msgAgeCheck(NOW - 10080u * 60u - 1, NOW, MSG_AGE_MAX_MINUTES), MSG_AGE_OLD);
}

int main(int argc, char** argv) {
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}

// ── pathDenyMatch / pathDenyParse (filter path, tth #4) ──────────────────────

static uint8_t deny[PATH_DENY_SLOTS][PATH_DENY_MAX_BYTES];
static uint8_t deny_len[PATH_DENY_SLOTS];

static uint8_t setDeny(std::initializer_list<const char*> hexes) {
    memset(deny, 0, sizeof(deny));
    memset(deny_len, 0, sizeof(deny_len));
    uint8_t n = 0;
    for (const char* h : hexes) deny_len[n] = pathDenyParse(h, deny[n]), n++;
    return n;
}

TEST(PathDeny, ParseAcceptsTwoToFourBytes) {
    uint8_t b[PATH_DENY_MAX_BYTES];
    EXPECT_EQ(pathDenyParse("a1b2", b), 2);
    EXPECT_EQ(b[0], 0xA1); EXPECT_EQ(b[1], 0xB2);
    EXPECT_EQ(pathDenyParse("0xA1B2C3", b), 3);
    EXPECT_EQ(b[2], 0xC3);
    EXPECT_EQ(pathDenyParse("a1b2c3d4", b), 4);
}

TEST(PathDeny, ParseRejectsOneByteOddAndJunk) {
    uint8_t b[PATH_DENY_MAX_BYTES];
    EXPECT_EQ(pathDenyParse("a1", b), 0);          // 1 byte collides with most of the mesh
    EXPECT_EQ(pathDenyParse("a1b", b), 0);         // odd
    EXPECT_EQ(pathDenyParse("a1b2c3d4e5", b), 0);  // too long
    EXPECT_EQ(pathDenyParse("a1g2", b), 0);
    EXPECT_EQ(pathDenyParse("", b), 0);
    EXPECT_EQ(pathDenyParse("0x", b), 0);
}

TEST(PathDeny, TwoByteHopMatchesAnywhereInPath) {
    uint8_t n = setDeny({"c420"});
    const uint8_t path[] = {0x5F, 0x14, 0xC4, 0x20, 0x02, 0x5C};
    EXPECT_EQ(pathDenyMatch(path, 2, 3, deny, deny_len, n), 0);
    EXPECT_EQ(pathDenyMatch(path, 2, 1, deny, deny_len, n), -1);  // not reached yet
}

TEST(PathDeny, OneByteHopNeverMatches) {
    uint8_t n = setDeny({"c420"});
    const uint8_t path[] = {0xC4, 0x20};
    EXPECT_EQ(pathDenyMatch(path, 1, 2, deny, deny_len, n), -1);
}

TEST(PathDeny, ComparesTheShorterOfHopAndEntry) {
    uint8_t n = setDeny({"c420aabb"});
    const uint8_t two[] = {0xC4, 0x20};
    EXPECT_EQ(pathDenyMatch(two, 2, 1, deny, deny_len, n), 0);
    const uint8_t three_ok[] = {0xC4, 0x20, 0xAA};
    EXPECT_EQ(pathDenyMatch(three_ok, 3, 1, deny, deny_len, n), 0);
    const uint8_t three_other[] = {0xC4, 0x20, 0xAB};
    EXPECT_EQ(pathDenyMatch(three_other, 3, 1, deny, deny_len, n), -1);
}

TEST(PathDeny, ReturnsWhichEntryAndSkipsEmptySlots) {
    uint8_t n = setDeny({"1111", "2222"});
    deny_len[0] = 0;   // corrupt/unused slot must not match everything
    const uint8_t path[] = {0x22, 0x22};
    EXPECT_EQ(pathDenyMatch(path, 2, 1, deny, deny_len, n), 1);
    const uint8_t other[] = {0x11, 0x11};
    EXPECT_EQ(pathDenyMatch(other, 2, 1, deny, deny_len, n), -1);
}

TEST(PathDeny, EmptyListOrEmptyPath) {
    uint8_t n = setDeny({"c420"});
    const uint8_t path[] = {0xC4, 0x20};
    EXPECT_EQ(pathDenyMatch(path, 2, 1, deny, deny_len, 0), -1);
    EXPECT_EQ(pathDenyMatch(path, 2, 0, deny, deny_len, n), -1);
}
