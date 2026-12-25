// When a companion writes its contacts to flash. The whole file is written every
// time (350 contacts: 53 kB) and on a busy mesh an advert of a known contact
// comes every few minutes, so what only an advert changed waits up to an hour.
//
// The real examples/companion_radio/MyMesh.cpp is compiled in, only the DataStore
// is replaced by one that counts.

#include <gtest/gtest.h>

#include "CompanionHost.h"

static int contact_saves;

DataStore::DataStore(FILESYSTEM& fs, mesh::RTCClock& clock) : _fs(&fs), _fsExtra(nullptr), _clock(&clock), identity_store(fs, "") { }
bool DataStore::formatFileSystem() { return true; }
bool DataStore::loadMainIdentity(mesh::LocalIdentity&) { return false; }
bool DataStore::saveMainIdentity(const mesh::LocalIdentity&) { return true; }
void DataStore::loadPrefs(NodePrefs&) { }
bool DataStore::savePrefs(NodePrefs&) { return true; }
void DataStore::loadContacts(DataStoreHost*) { }
void DataStore::saveContacts(DataStoreHost*, bool (*)(const ContactInfo&)) { contact_saves++; }
void DataStore::loadChannels(DataStoreHost*) { }
void DataStore::saveChannels(DataStoreHost*) { }
uint8_t DataStore::getBlobByKey(const uint8_t*, int, uint8_t*) { return 0; }
bool DataStore::putBlobByKey(const uint8_t*, int, const uint8_t*, uint8_t) { return true; }
bool DataStore::deleteBlobByKey(const uint8_t*, int) { return true; }
void DataStore::saveBlobs() { }
uint32_t DataStore::getBlobsWaitMillis() const { return 0; }
File DataStore::openRead(const char*) { return File(); }
File DataStore::openRead(FILESYSTEM*, const char*) { return File(); }
bool DataStore::removeFile(const char*) { return true; }
bool DataStore::removeFile(FILESYSTEM*, const char*) { return true; }
uint32_t DataStore::getStorageUsedKb() const { return 0; }
uint32_t DataStore::getStorageTotalKb() const { return 0; }

namespace {

class ContactSaves : public ::testing::Test {
protected:
  Adafruit_LittleFS fs;
  DummyRadio radio;
  DummyRNG rng;
  DummyRTC rtc;
  SimpleMeshTables tables;
  DataStore store{fs, rtc};
  Companion node{radio, rng, rtc, tables, store};
  App app;
  uint32_t advert_time = 1700000000;

  void SetUp() override {
    g_mock_millis = 1000;
    board = TestBoard();
    node.begin();
    node.startInterface(app);
    advert(7);          // a new contact
    run(10);
    contact_saves = 0;
  }

  void advert(uint8_t n) { receiveAdvert(node, n, ++advert_time); }
  void command(uint8_t code, const uint8_t* arg, size_t len) { sendCommand(node, app, code, arg, len); }
  void run(uint32_t secs) { runFor(node, secs); }
};

}  // namespace

TEST_F(ContactSaves, AdvertsOfKnownContactsAreWrittenOnceAnHour) {
  for (int minute = 0; minute < 180; minute++) {
    advert(7);
    run(60);
  }
  EXPECT_LE(contact_saves, 3);
  EXPECT_GE(contact_saves, 2);   // and they are written, however often the next one comes
}

TEST_F(ContactSaves, NodeSleepsWhileAnAdvertWaits) {
  advert(7);
  EXPECT_FALSE(node.hasPendingWork());
  run(3590);
  EXPECT_EQ(0, contact_saves);
  run(20);
  EXPECT_EQ(1, contact_saves);
  run(7200);
  EXPECT_EQ(1, contact_saves);
}

TEST_F(ContactSaves, NewContactIsWrittenAtOnce) {
  advert(8);
  run(10);
  EXPECT_EQ(1, contact_saves);
}

TEST_F(ContactSaves, NewPathIsWrittenAtOnce) {
  ContactInfo* c = node.lookupContactByPubKey(peer(7).pub_key, PUB_KEY_SIZE);
  ASSERT_NE(nullptr, c);
  node.onContactPathUpdated(*c);
  run(10);
  EXPECT_EQ(1, contact_saves);
}

TEST_F(ContactSaves, ChangeFromTheAppIsWrittenAtOnceWithTheWaitingAdverts) {
  advert(7);
  run(60);
  command(CMD_RESET_PATH, peer(7).pub_key, PUB_KEY_SIZE);
  EXPECT_EQ(RESP_CODE_OK, app.last_code);
  run(10);
  EXPECT_EQ(1, contact_saves);
  command(CMD_REMOVE_CONTACT, peer(7).pub_key, PUB_KEY_SIZE);
  EXPECT_EQ(RESP_CODE_OK, app.last_code);
  run(10);
  EXPECT_EQ(2, contact_saves);
  run(7200);
  EXPECT_EQ(2, contact_saves);   // the advert went with the first one
}

TEST_F(ContactSaves, RebootAndPowerOffWriteWhatWaits) {
  advert(7);
  command(CMD_REBOOT, (const uint8_t*)"reboot", 6);
  EXPECT_EQ(1, board.reboots);
  EXPECT_EQ(1, contact_saves);
  for (const char* cmd : {"reboot", "clkreboot", "poweroff", "shutdown"}) {
    contact_saves = 0;
    advert(7);
    command(CMD_RUN_CLI_COMMAND, (const uint8_t*)cmd, strlen(cmd));
    EXPECT_EQ(1, contact_saves) << cmd;
    command(CMD_RUN_CLI_COMMAND, (const uint8_t*)cmd, strlen(cmd));
    EXPECT_EQ(1, contact_saves) << cmd << " with nothing waiting";
  }
}

TEST_F(ContactSaves, AdvertAcrossTheMillisWrapWaitsAnHourToo) {
  g_mock_millis = UINT32_MAX - 60000;
  advert(7);
  run(3590);
  EXPECT_EQ(0, contact_saves);
  run(20);
  EXPECT_EQ(1, contact_saves);
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
