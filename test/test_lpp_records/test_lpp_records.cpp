// LPPData::recordsFit(): a SUBSCRIBE whose min_deltas end in the middle of a
// record is refused. telemHasChanged() of the repeater and the sensor writes
// whole records into prev_telem[14]; {.., 1, LPP_GPS, 0} at the end of a 14-byte
// list ran 8 bytes past it, into the next client of the ACL.

#include <gtest/gtest.h>
#include <string.h>
#include <helpers/sensors/LPPDataHelpers.h>

namespace {

const uint8_t MAX_DELTAS = 14;   // ClientInfo.extra.sensor.min_deltas / prev_telem

// Where the snapshot loop of telemHasChanged() stops writing.
int snapshotEnd(const uint8_t* deltas, uint8_t len) {
  int end = 0;
  for (int i = 0; i + 2 < len; ) {
    end = i + 2 + LPPData::getDataSize(deltas[i + 1]);
    i = end;
  }
  return end;
}

}  // namespace

TEST(LppRecords, WholeRecordsAreAccepted) {
  const uint8_t volt_temp[] = { 1, LPP_VOLTAGE, 0, 10, 1, LPP_TEMPERATURE, 0, 5 };
  EXPECT_TRUE(LPPData::recordsFit(volt_temp, sizeof(volt_temp)));
  const uint8_t gps[] = { 1, LPP_GPS, 0, 0, 0x27, 0x10, 0, 0, 0, 0, 0 };   // a movement alert
  EXPECT_TRUE(LPPData::recordsFit(gps, sizeof(gps)));
  const uint8_t one[] = { 1, LPP_PRESENCE, 0 };
  EXPECT_TRUE(LPPData::recordsFit(one, sizeof(one)));
}

TEST(LppRecords, TruncatedRecordIsRefused) {
  const uint8_t deltas[MAX_DELTAS] = { 1, LPP_VOLTAGE, 0, 0, 1, LPP_VOLTAGE, 0, 0,
                                       1, LPP_PRESENCE, 0, 1, LPP_GPS, 0 };
  EXPECT_EQ(snapshotEnd(deltas, sizeof(deltas)), MAX_DELTAS + 8);
  EXPECT_FALSE(LPPData::recordsFit(deltas, sizeof(deltas)));
}

// Whatever is accepted stays inside prev_telem, for every pair of types and
// every length a SUBSCRIBE may carry.
TEST(LppRecords, AcceptedListNeverWritesPastTheSnapshot) {
  for (int t1 = 0; t1 < 256; t1++) {
    for (int t2 = 0; t2 < 256; t2++) {
      uint8_t deltas[MAX_DELTAS];
      memset(deltas, t2, sizeof(deltas));   // every later record has type t2
      deltas[1] = t1;
      for (uint8_t len = 3; len <= MAX_DELTAS; len++) {
        const bool fits = LPPData::recordsFit(deltas, len);
        ASSERT_EQ(fits, snapshotEnd(deltas, len) <= len) << t1 << " " << t2 << " " << (int)len;
      }
    }
  }
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
