// When a companion writes its contacts to flash. The whole file is written every
// time (350 contacts: 53 kB) and on a busy mesh an advert of a known contact
// comes every few minutes, so what only an advert changed waits up to an hour.
//
// The real examples/companion_radio/MyMesh.cpp is compiled in, only the DataStore
// is replaced by one that counts.

#include <gtest/gtest.h>
#include <cstring>
#include <functional>

#include "Dispatcher.cpp"
#include "Mesh.cpp"
#include "helpers/AdvertDataHelpers.cpp"
#include "helpers/BaseChatMesh.cpp"
#include "helpers/CommonGpsPrefs.cpp"
#include "helpers/CommonRadioPrefs.cpp"
#include "helpers/StaticPoolPacketManager.cpp"
#include "helpers/TxtDataHelpers.cpp"
#include "MyMesh.cpp"

TestBoard board;
TestRadioDriver radio_driver;
SensorManager sensors;
TestSerial Serial;

mesh::LocalIdentity radio_new_identity() {
  mesh::LocalIdentity id;
  id.pub_key[0] = 0x42;
  return id;
}

namespace mesh {
Identity::Identity() { memset(pub_key, 0, sizeof(pub_key)); }
bool Identity::verify(const uint8_t*, const uint8_t*, int) const { return true; }
LocalIdentity::LocalIdentity() { memset(prv_key, 0, sizeof(prv_key)); }
void LocalIdentity::sign(uint8_t* sig, const uint8_t*, int) const { memset(sig, 0, SIGNATURE_SIZE); }
void LocalIdentity::calcSharedSecret(uint8_t* secret, const uint8_t*) const { memset(secret, 0x11, PUB_KEY_SIZE); }
size_t LocalIdentity::writeTo(uint8_t*, size_t) { return 0; }
void LocalIdentity::readFrom(const uint8_t*, size_t) { }
bool LocalIdentity::validatePrivateKey(const uint8_t*) { return false; }
}  // namespace mesh

bool TransportKey::isNull() const { return true; }
uint16_t TransportKey::calcTransportCode(const mesh::Packet*) const { return 0; }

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
File DataStore::openRead(const char*) { return File(); }
File DataStore::openRead(FILESYSTEM*, const char*) { return File(); }
bool DataStore::removeFile(const char*) { return true; }
bool DataStore::removeFile(FILESYSTEM*, const char*) { return true; }
uint32_t DataStore::getStorageUsedKb() const { return 0; }
uint32_t DataStore::getStorageTotalKb() const { return 0; }

namespace {

class DummyRadio : public mesh::Radio {
public:
  int recvRaw(uint8_t*, int) override { return 0; }
  uint32_t getEstAirtimeFor(int) override { return 10; }
  float packetScore(float, int) override { return 1.0f; }
  bool startSendRaw(const uint8_t*, int) override { return true; }
  bool isSendComplete() override { return true; }
  void onSendFinished() override { }
  bool isInRecvMode() const override { return true; }
};

class DummyRNG : public mesh::RNG {
public:
  void random(uint8_t* dest, size_t len) override { memset(dest, 0x42, len); }
};

class DummyRTC : public mesh::RTCClock {
public:
  uint32_t getCurrentTime() override { return 1700000000 + millis() / 1000; }
  void setCurrentTime(uint32_t) override { }
};

class App : public BaseSerialInterface {
public:
  uint8_t frame[MAX_FRAME_SIZE + 1];
  size_t frame_len = 0;
  uint8_t last_code = 0xFF;

  void enable() override { }
  void disable() override { }
  bool isEnabled() const override { return true; }
  bool isConnected() const override { return true; }
  bool isWriteBusy() const override { return false; }
  size_t writeFrame(const uint8_t src[], size_t len) override {
    last_code = src[0];
    return len;
  }
  size_t checkRecvFrame(uint8_t dest[]) override {
    size_t n = frame_len;
    memcpy(dest, frame, n);
    frame_len = 0;
    return n;
  }
};

class Companion : public MyMesh {
public:
  using MyMesh::MyMesh;
  using MyMesh::onAdvertRecv;
  using MyMesh::onContactPathUpdated;
};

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

  static mesh::Identity peer(uint8_t n) {
    mesh::Identity id;
    memset(id.pub_key, n, sizeof(id.pub_key));
    return id;
  }

  void advert(uint8_t n) {
    uint8_t data[MAX_ADVERT_DATA_SIZE];
    AdvertDataBuilder builder(ADV_TYPE_CHAT, "peer", 50.0, 14.0);
    size_t len = builder.encodeTo(data);
    mesh::Packet pkt;
    pkt.header = ROUTE_TYPE_FLOOD | (PAYLOAD_TYPE_ADVERT << PH_TYPE_SHIFT);
    pkt.path_len = 0;
    pkt.payload_len = 0;
    node.onAdvertRecv(&pkt, peer(n), ++advert_time, data, len);
  }

  void command(uint8_t code, const uint8_t* arg, size_t len) {
    app.frame[0] = code;
    memcpy(&app.frame[1], arg, len);
    app.frame_len = 1 + len;
    node.loop();
  }

  void run(uint32_t secs) {
    for (uint32_t i = 0; i < secs; i++) {
      g_mock_millis += 1000;
      node.loop();
    }
  }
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
