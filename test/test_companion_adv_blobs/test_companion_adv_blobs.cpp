// When a companion writes the raw adverts of its contacts (/adv_blobs, for "share"
// and "export") to flash. Every one of them used to be written at once, and a
// change of one record rewrites the file from there to its end (18 kB). Now they
// wait in RAM for up to an hour and go there together.
//
// The real MyMesh.cpp and DataStore.cpp as on nRF52, on a file system in memory
// that counts the rewrites.

#include <gtest/gtest.h>

#include <memory>

#define EXTRAFS 1   // contacts and adverts on a file system of their own, 100 adverts
#define MAX_CONTACTS 150

#include "CompanionHost.h"
#include "DataStore.cpp"
#include "helpers/IdentityStore.cpp"

namespace mesh {
bool LocalIdentity::readFrom(Stream&) { return false; }
bool LocalIdentity::writeTo(Stream&) const { return true; }
}  // namespace mesh

namespace {

const int QUEUE = ADV_BLOB_QUEUE;

class AdvBlobs : public ::testing::Test {
protected:
  Adafruit_LittleFS fs, extra;
  DummyRadio radio;
  DummyRNG rng;
  DummyRTC rtc;
  SimpleMeshTables tables;
  std::unique_ptr<DataStore> store;
  std::unique_ptr<Companion> node;
  App app;
  uint32_t advert_time = 1700000000;
  std::map<int, uint32_t> newest;   // contact -> timestamp of its last advert

  void SetUp() override {
    g_mock_millis = 1000;
    board = TestBoard();
    start();
  }

  void start() {
    store.reset(new DataStore(fs, extra, rtc));
    store->begin();
    node.reset(new Companion(radio, rng, rtc, tables, *store));
    node->begin();
    node->startInterface(app);
    clearCount();
  }

  void clearCount() { extra.files["/adv_blobs"].rewrites = 0; }
  int rewrites() { return extra.files["/adv_blobs"].rewrites; }

  void advert(uint8_t n) {
    receiveAdvert(*node, n, ++advert_time);
    newest[n] = advert_time;
  }

  void meet(int from, int to) {   // new contacts
    for (int n = from; n < to; n++) {
      advert(n);
      runFor(*node, 1);
    }
    runFor(*node, 10);
    clearCount();
  }

  void cli(const char* cmd) {
    sendCommand(*node, app, CMD_RUN_CLI_COMMAND, (const uint8_t*)cmd, strlen(cmd));
  }

  // What the app gets for "export": the advert, "" when the node has none
  std::string exported(uint8_t n) {
    sendCommand(*node, app, CMD_EXPORT_CONTACT, peer(n).pub_key, PUB_KEY_SIZE);
    return app.last_code == RESP_CODE_EXPORT_CONTACT ? app.last.substr(1) : "";
  }

  static std::string raw(uint8_t n, uint32_t timestamp) {
    mesh::Packet pkt = advertPacket(n, timestamp);
    uint8_t buf[256];
    return std::string((const char*)buf, pkt.writeTo(buf));
  }

  void expectNewest(int from, int to) {
    for (int n = from; n < to; n++) EXPECT_EQ(raw(n, newest[n]), exported(n)) << "contact " << n;
  }
};

TEST_F(AdvBlobs, KnownContactsAreWrittenOnceAnHour) {
  meet(1, 21);
  for (int minute = 0; minute < 180; minute++) {
    advert(1 + minute % 20);
    runFor(*node, 60);
  }
  EXPECT_LE(rewrites(), 3);
  EXPECT_GE(rewrites(), 2);
  expectNewest(1, 21);
}

TEST_F(AdvBlobs, NodeSleepsWhileTheyWait) {
  meet(1, 2);
  advert(1);
  EXPECT_FALSE(node->hasPendingWork());
  runFor(*node, 3590);
  EXPECT_EQ(0, rewrites());
  runFor(*node, 20);
  EXPECT_EQ(1, rewrites());
  runFor(*node, 7200);
  EXPECT_EQ(1, rewrites());
}

TEST_F(AdvBlobs, TheAppGetsAnAdvertThatIsNotInFlashYet) {
  meet(1, 4);
  advert(2);
  EXPECT_EQ(0, rewrites());
  expectNewest(1, 4);
  sendCommand(*node, app, CMD_SHARE_CONTACT, peer(2).pub_key, PUB_KEY_SIZE);
  EXPECT_EQ(RESP_CODE_OK, app.last_code);
  advert(2);   // the newer one takes its place
  expectNewest(1, 4);
}

TEST_F(AdvBlobs, NewContactIsWrittenAtOnceWithThoseThatWait) {
  meet(1, 6);
  for (int n = 1; n < 6; n++) advert(n);
  EXPECT_EQ(0, rewrites());
  advert(6);
  EXPECT_EQ(1, rewrites());
  runFor(*node, 7200);
  EXPECT_EQ(1, rewrites());
  start();   // a power loss: only what is in flash
  expectNewest(1, 7);
}

TEST_F(AdvBlobs, FullQueueIsWrittenEarly) {
  meet(1, QUEUE + 9);
  for (int n = 1; n < QUEUE; n++) advert(n);
  for (int n = 1; n < QUEUE; n++) advert(n);   // again: no more places taken
  EXPECT_EQ(0, rewrites());
  advert(QUEUE);
  EXPECT_EQ(1, rewrites());
  for (int n = QUEUE + 1; n < QUEUE + 9; n++) advert(n);
  EXPECT_EQ(1, rewrites());
  expectNewest(1, QUEUE + 9);
}

TEST_F(AdvBlobs, RebootAndPowerOffWriteWhatWaits) {
  meet(1, 11);
  for (const char* cmd : {"reboot", "clkreboot", "poweroff", "shutdown"}) {
    for (int n = 1; n < 11; n += 3) advert(n);
    cli(cmd);
    EXPECT_EQ(1, rewrites()) << cmd;
    cli(cmd);
    EXPECT_EQ(1, rewrites()) << cmd << " with nothing waiting";
    start();
    expectNewest(1, 11);
  }
  advert(5);
  sendCommand(*node, app, CMD_REBOOT, (const uint8_t*)"reboot", 6);
  EXPECT_EQ(1, rewrites());
  start();
  expectNewest(1, 11);
}

TEST_F(AdvBlobs, PowerLossLeavesTheOlderAdvert) {
  meet(1, 3);
  uint32_t older = newest[1];
  advert(1);
  start();
  EXPECT_EQ(raw(1, older), exported(1));
  EXPECT_EQ(raw(2, newest[2]), exported(2));
}

TEST_F(AdvBlobs, OldestOnesGiveWay) {
  extra.files["/adv_blobs"].data.assign(1000, 0);   // and a file that is too short grows
  meet(1, MAX_CONTACTS + 1);
  for (int n = 41; n < 61; n++) {   // the older half of them is no longer in the file
    advert(n);
    runFor(*node, 1);
  }
  runFor(*node, 3700);
  EXPECT_EQ(1, rewrites());
  EXPECT_EQ(18000u, extra.files["/adv_blobs"].data.size());
  std::multimap<uint32_t, int> by_age;
  for (auto& c : newest) by_age.insert({c.second, c.first});
  int gone = (int)newest.size() - MAX_BLOBRECS;
  for (auto& c : by_age) {
    EXPECT_EQ(gone > 0 ? std::string() : raw(c.second, c.first), exported(c.second)) << "contact " << c.second;
    gone--;
  }
}

TEST_F(AdvBlobs, FactoryResetForgetsThoseThatWait) {
  meet(1, 3);
  advert(1);
  ASSERT_TRUE(store->formatFileSystem());
  runFor(*node, 3700);
  EXPECT_EQ("", exported(1));
}

}  // namespace

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
