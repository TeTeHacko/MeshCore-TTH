#include <gtest/gtest.h>
#include <helpers/LdfuHandover.h>

TEST(LdfuHandover, MatchesOnlyTheWholeCommand) {
  EXPECT_STREQ(Ldfu::commandArgs("start ldfu ota"), "");
  EXPECT_STREQ(Ldfu::commandArgs("start ldfu ota 869.432"), "869.432");
  EXPECT_STREQ(Ldfu::commandArgs("start ldfu ota   869.432"), "869.432");
  EXPECT_EQ(Ldfu::commandArgs("start ota"), nullptr);
  EXPECT_EQ(Ldfu::commandArgs("start ldfu otax"), nullptr);
  EXPECT_EQ(Ldfu::commandArgs("start ldfu"), nullptr);
  EXPECT_EQ(Ldfu::commandArgs("start lora ota"), nullptr);
}

TEST(LdfuHandover, ParsesFrequencies) {
  uint32_t hz = 0;
  EXPECT_TRUE(Ldfu::parseFreq("", &hz));
  EXPECT_EQ(hz, 869525000u);
  EXPECT_TRUE(Ldfu::parseFreq("869.432", &hz));
  EXPECT_EQ(hz, 869432000u);
  EXPECT_TRUE(Ldfu::parseFreq("869,5", &hz));
  EXPECT_EQ(hz, 869500000u);
  EXPECT_TRUE(Ldfu::parseFreq("868", &hz));
  EXPECT_EQ(hz, 868000000u);
  EXPECT_TRUE(Ldfu::parseFreq("433.175 ", &hz));
  EXPECT_EQ(hz, 433175000u);
  EXPECT_TRUE(Ldfu::parseFreq("915.000", &hz));
  EXPECT_EQ(hz, 915000000u);
}

TEST(LdfuHandover, RejectsBadFrequencies) {
  uint32_t hz = 123;
  EXPECT_FALSE(Ldfu::parseFreq("850", &hz));          // outside the bands
  EXPECT_FALSE(Ldfu::parseFreq("870.001", &hz));
  EXPECT_FALSE(Ldfu::parseFreq("869.5255", &hz));     // finer than 1 kHz
  EXPECT_FALSE(Ldfu::parseFreq("869.", &hz));
  EXPECT_FALSE(Ldfu::parseFreq("abc", &hz));
  EXPECT_FALSE(Ldfu::parseFreq("869.5 x", &hz));
  EXPECT_FALSE(Ldfu::parseFreq("869525000", &hz));    // Hz instead of MHz
  EXPECT_EQ(hz, 123u);
}

TEST(LdfuHandover, KnowsTheBootloader) {
  EXPECT_TRUE(Ldfu::isLdfuBootloader("ldfu-1.0.0rc.2"));
  EXPECT_FALSE(Ldfu::isLdfuBootloader("0.9.2-OTAFIX2.3-BP1.4"));
  EXPECT_FALSE(Ldfu::isLdfuBootloader("gdfu-1.0"));
  EXPECT_FALSE(Ldfu::isLdfuBootloader(nullptr));
}

TEST(LdfuHandover, KnowsABootloaderWithEveryWayByItsMarker) {
  const uint32_t today = FWR_CAP_ROLLBACK | FWR_CAP_BLE_DFU, every = today | FWR_CAP_LDFU;
  fwr_caps c = {FWR_CAPS_MAGIC, FWR_CAPS_API, every, 0xFFFFFFFFu};
  EXPECT_EQ(fwr_caps_of(&c), every);
  c.api = 2;
  EXPECT_EQ(fwr_caps_of(&c), 0u);
  memset(&c, 0xFF, sizeof(c));                        // a bootloader without a marker
  EXPECT_EQ(fwr_caps_of(&c), 0u);

  // `start ldfu ota` goes on / `start ota` is refused / the request goes to flash, too
  EXPECT_TRUE(Ldfu::hasRadioDfu(every, "0.11.0-tth5"));
  EXPECT_FALSE(Ldfu::hasOnlyRadioDfu(every, "0.11.0-tth5"));
  EXPECT_TRUE(Ldfu::takesFlashRequest(every, "0.11.0-tth5"));
  EXPECT_TRUE(Ldfu::hasRadioDfu(every, nullptr));     // locked: no version string
  EXPECT_FALSE(Ldfu::hasOnlyRadioDfu(every, nullptr));

  for (const char* v : {"0.11.0-tth4", "0.9.2-OTAFIX2.3-BP1.4", "gdfu-1.0", (const char*)nullptr}) {
    for (uint32_t caps : {0u, today, today | FWR_CAP_LOCKED}) {
      EXPECT_FALSE(Ldfu::hasRadioDfu(caps, v));
      EXPECT_FALSE(Ldfu::hasOnlyRadioDfu(caps, v));
      EXPECT_FALSE(Ldfu::takesFlashRequest(caps, v));
    }
  }

  EXPECT_TRUE(Ldfu::hasRadioDfu(0, "ldfu-1.1.0"));    // LDFU's own, no marker
  EXPECT_TRUE(Ldfu::hasOnlyRadioDfu(0, "ldfu-1.1.0"));
  EXPECT_TRUE(Ldfu::takesFlashRequest(0, "ldfu-1.1.0"));
  EXPECT_FALSE(Ldfu::takesFlashRequest(0, "ldfu-1.0.0rc.8"));
}

TEST(LdfuHandover, FillsTheBlockLikeTheBootloaderChecksIt) {
  const uint8_t token[8] = {0x7F, 0x3A, 0x9C, 0x01, 0xD2, 0xE4, 0xB5, 0xF6};
  Ldfu::Params p;
  Ldfu::fill(p, 869525000u, token);
  EXPECT_EQ(sizeof(Ldfu::Params), 20u);
  EXPECT_EQ(p.magic, 0x5546444Cu);
  EXPECT_EQ(p.freq_hz, 869525000u);
  EXPECT_EQ(memcmp(p.token, token, 8), 0);
  // same formula as ldfu_params_check() in the bootloader, words little endian
  EXPECT_EQ(p.check, 0x5546444Cu ^ 869525000u ^ 0x019C3A7Fu ^ 0xF6B5E4D2u ^ 0xA5A5A5A5u);
}

TEST(LdfuHandover, FormatsTheReply) {
  const uint8_t token[8] = {0x7F, 0x3A, 0x9C, 0x01, 0xD2, 0xE4, 0xB5, 0xF6};
  char reply[96];
  Ldfu::formatReply(reply, sizeof(reply), 0x751BB9E3u, 869525000u, token);
  EXPECT_STREQ(reply, "OK: LDFU id 751BB9E3 f 869.525 token 7F3A9C01D2E4B5F6");
  Ldfu::formatReply(reply, sizeof(reply), 0x0000ABCDu, 433050000u, token);
  EXPECT_STREQ(reply, "OK: LDFU id 0000ABCD f 433.050 token 7F3A9C01D2E4B5F6");
}

TEST(LdfuHandover, ZeroTokenIsNotUsable) {
  const uint8_t zero[8] = {};
  const uint8_t one[8] = {0, 0, 0, 0, 0, 0, 0, 1};
  EXPECT_FALSE(Ldfu::tokenUsable(zero));
  EXPECT_TRUE(Ldfu::tokenUsable(one));
}

TEST(LdfuHandover, CrcIsIeee) {
  EXPECT_EQ(Ldfu::crc32("123456789", 9), 0xCBF43926u);
}

TEST(LdfuHandover, FillsTheFlashRequestLikeTheBootloaderChecksIt) {
  const uint8_t token[8] = {0x7F, 0x3A, 0x9C, 0x01, 0xD2, 0xE4, 0xB5, 0xF6};
  Ldfu::Request r;
  Ldfu::fillRequest(r, 869525000u, token);
  EXPECT_EQ(sizeof(Ldfu::Request), 20u);
  EXPECT_EQ(offsetof(Ldfu::Request, crc), 16u);
  EXPECT_EQ(r.magic, 0x5152444Cu);
  EXPECT_EQ(r.freq_hz, 869525000u);
  EXPECT_EQ(memcmp(r.token, token, 8), 0);
  EXPECT_EQ(r.crc, Ldfu::crc32(&r, 16));
  EXPECT_EQ(Ldfu::REQUEST_ADDR, 0xFFC00u);
  EXPECT_EQ(Ldfu::REQUEST_SLOT * Ldfu::REQUEST_SLOTS, 0x400u);   // up to the end of the page
}

TEST(LdfuHandover, FindsTheFirstFreeSlot) {
  uint32_t area[Ldfu::REQUEST_SLOTS * Ldfu::REQUEST_SLOT / 4];
  memset(area, 0xFF, sizeof(area));
  EXPECT_EQ(Ldfu::freeRequestSlot(area), 0);
  area[0] = 0;                      // taken
  EXPECT_EQ(Ldfu::freeRequestSlot(area), 1);
  area[8 + 3] = 0x12345678u;        // torn write without magic: not free either
  EXPECT_EQ(Ldfu::freeRequestSlot(area), 2);
  memset(area, 0, sizeof(area));
  EXPECT_EQ(Ldfu::freeRequestSlot(area), -1);
}

TEST(LdfuHandover, FlashRequestOnlyFromBootloaderRc9) {
  EXPECT_TRUE(Ldfu::takesFlashRequest("ldfu-1.0.0rc.9"));
  EXPECT_TRUE(Ldfu::takesFlashRequest("ldfu-1.0.0rc.10"));
  EXPECT_TRUE(Ldfu::takesFlashRequest("ldfu-1.0.0rc.9+g5763662.dirty"));
  EXPECT_TRUE(Ldfu::takesFlashRequest("ldfu-1.0.0"));
  EXPECT_TRUE(Ldfu::takesFlashRequest("ldfu-1.0.1rc.1"));
  EXPECT_TRUE(Ldfu::takesFlashRequest("ldfu-1.1.0"));
  EXPECT_TRUE(Ldfu::takesFlashRequest("ldfu-2.0.0rc.1"));
  EXPECT_FALSE(Ldfu::takesFlashRequest("ldfu-1.0.0rc.8"));
  EXPECT_FALSE(Ldfu::takesFlashRequest("ldfu-1.0.0rc.1+g5763662"));
  EXPECT_FALSE(Ldfu::takesFlashRequest("ldfu-0.9.0"));
  EXPECT_FALSE(Ldfu::takesFlashRequest("ldfu-1.0"));
  EXPECT_FALSE(Ldfu::takesFlashRequest("ldfu-1.0.0rc."));
  EXPECT_FALSE(Ldfu::takesFlashRequest("0.9.2-OTAFIX2.3-BP1.4"));
  EXPECT_FALSE(Ldfu::takesFlashRequest(nullptr));
}

TEST(LdfuHandover, ParsesFrequencyAndOwnToken) {
  uint32_t hz = 0;
  uint8_t token[8] = {};
  bool has = true;
  const uint8_t want[8] = {0x1A, 0x2B, 0x3C, 0x4D, 0x5E, 0x6F, 0x77, 0x88};

  EXPECT_EQ(Ldfu::parseArgs("", &hz, token, &has), Ldfu::ARGS_OK);
  EXPECT_EQ(hz, 869525000u);
  EXPECT_FALSE(has);

  EXPECT_EQ(Ldfu::parseArgs("869.432", &hz, token, &has), Ldfu::ARGS_OK);
  EXPECT_EQ(hz, 869432000u);
  EXPECT_FALSE(has);

  EXPECT_EQ(Ldfu::parseArgs("1A2B3C4D5E6F7788", &hz, token, &has), Ldfu::ARGS_OK);
  EXPECT_EQ(hz, 869525000u);
  EXPECT_TRUE(has);
  EXPECT_EQ(memcmp(token, want, 8), 0);

  memset(token, 0, sizeof(token));
  EXPECT_EQ(Ldfu::parseArgs("869.618 1a2b3c4d5e6f7788", &hz, token, &has), Ldfu::ARGS_OK);
  EXPECT_EQ(hz, 869618000u);
  EXPECT_TRUE(has);
  EXPECT_EQ(memcmp(token, want, 8), 0);

  EXPECT_EQ(Ldfu::parseArgs("  1A2B3C4D5E6F7788   433,175 ", &hz, token, &has), Ldfu::ARGS_OK);
  EXPECT_EQ(hz, 433175000u);
  EXPECT_TRUE(has);
}

TEST(LdfuHandover, RejectsBadOwnTokens) {
  uint32_t hz = 123;
  uint8_t token[8] = {9, 9, 9, 9, 9, 9, 9, 9};
  bool has = false;
  EXPECT_EQ(Ldfu::parseArgs("0000000000000000", &hz, token, &has), Ldfu::ARGS_BAD_TOKEN);     // zero
  EXPECT_EQ(Ldfu::parseArgs("1A2B3C4D5E6F778", &hz, token, &has), Ldfu::ARGS_BAD_TOKEN);      // 15 digits
  EXPECT_EQ(Ldfu::parseArgs("1A2B3C4D5E6F77889", &hz, token, &has), Ldfu::ARGS_BAD_TOKEN);    // 17 digits
  EXPECT_EQ(Ldfu::parseArgs("1A2B3C4D5E6F778G", &hz, token, &has), Ldfu::ARGS_BAD_TOKEN);     // not hex
  EXPECT_EQ(Ldfu::parseArgs("abc", &hz, token, &has), Ldfu::ARGS_BAD_TOKEN);
  EXPECT_EQ(Ldfu::parseArgs("1A2B3C4D5E6F7788 1A2B3C4D5E6F7788", &hz, token, &has), Ldfu::ARGS_BAD_TOKEN);
  EXPECT_EQ(Ldfu::parseArgs("869.5 869.6", &hz, token, &has), Ldfu::ARGS_BAD_FREQ);
  EXPECT_EQ(Ldfu::parseArgs("850 1A2B3C4D5E6F7788", &hz, token, &has), Ldfu::ARGS_BAD_FREQ);
  EXPECT_EQ(Ldfu::parseArgs("869.5 x", &hz, token, &has), Ldfu::ARGS_BAD_TOKEN);
  EXPECT_EQ(Ldfu::parseArgs("869525000", &hz, token, &has), Ldfu::ARGS_BAD_FREQ);            // Hz instead of MHz
  EXPECT_EQ(Ldfu::parseArgs("1A2B3C4D5E6F7788 850", &hz, token, &has), Ldfu::ARGS_BAD_FREQ);
  EXPECT_EQ(hz, 123u);
  const uint8_t untouched[8] = {9, 9, 9, 9, 9, 9, 9, 9};
  EXPECT_EQ(memcmp(token, untouched, 8), 0);
}

TEST(LdfuHandover, TokenRecordAsTheBootloaderReadsIt) {
  const uint8_t token[8] = {0x1A, 0x2B, 0x3C, 0x4D, 0x5E, 0x6F, 0x77, 0x88};
  Ldfu::Record r;
  Ldfu::fillRecord(r, token);
  // ldfu_record_t of the bootloader: 24 bytes, CRC32 over the first 20
  EXPECT_EQ(sizeof(r), 24u);
  EXPECT_EQ(offsetof(Ldfu::Record, crc), 20u);
  EXPECT_EQ(r.magic, 0x544C444Cu);
  EXPECT_EQ(r.freq_hz, 0u);
  EXPECT_EQ(memcmp(r.token, token, 8), 0);
  EXPECT_EQ(r.crc, Ldfu::crc32(&r, 20));
  EXPECT_EQ(Ldfu::RECORD_ADDR, 0x000FF800u);
}

TEST(LdfuHandover, ApplyArguments) {
  uint8_t token[8];
  bool has = true;
  EXPECT_TRUE(Ldfu::parseApplyArgs("", token, &has));
  EXPECT_FALSE(has);
  EXPECT_TRUE(Ldfu::parseApplyArgs("force downgrade", token, &has));
  EXPECT_FALSE(has);
  EXPECT_TRUE(Ldfu::parseApplyArgs("force 1a2b3c4d5e6f7788", token, &has));
  EXPECT_TRUE(has);
  const uint8_t want[8] = {0x1A, 0x2B, 0x3C, 0x4D, 0x5E, 0x6F, 0x77, 0x88};
  EXPECT_EQ(memcmp(token, want, 8), 0);

  memset(token, 9, sizeof(token));
  // `retry` exists only in FW_ROLLBACK builds: test_fwrollback
  const char* bad[] = {"0000000000000000", "1A2B3C4D5E6F778", "1A2B3C4D5E6F778G", "forced", "retry",
                       "1A2B3C4D5E6F7788 1A2B3C4D5E6F7788", "1A2B3C4D5E6F7788 x"};
  for (const char* args : bad) EXPECT_FALSE(Ldfu::parseApplyArgs(args, token, &has)) << args;
  const uint8_t untouched[8] = {9, 9, 9, 9, 9, 9, 9, 9};
  EXPECT_EQ(memcmp(token, untouched, 8), 0);
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
