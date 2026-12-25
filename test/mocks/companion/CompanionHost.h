#pragma once

// The real examples/companion_radio/MyMesh.cpp on the host, with an app, a radio
// and a clock that do next to nothing. A test includes this once and brings the
// DataStore: a stub of its own or the real DataStore.cpp.

#include <cstring>
#include <string>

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
  std::string last;   // the whole frame

  void enable() override { }
  void disable() override { }
  bool isEnabled() const override { return true; }
  bool isConnected() const override { return true; }
  bool isWriteBusy() const override { return false; }
  size_t writeFrame(const uint8_t src[], size_t len) override {
    last_code = src[0];
    last.assign((const char*)src, len);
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

inline mesh::Identity peer(uint8_t n) {
  mesh::Identity id;
  memset(id.pub_key, n, sizeof(id.pub_key));
  return id;
}

// An advert as it comes from the radio
inline mesh::Packet advertPacket(uint8_t n, uint32_t timestamp) {
  uint8_t data[MAX_ADVERT_DATA_SIZE];
  AdvertDataBuilder builder(ADV_TYPE_CHAT, "peer", 50.0, 14.0);
  size_t len = builder.encodeTo(data);
  mesh::Packet pkt;
  pkt.header = ROUTE_TYPE_FLOOD | (PAYLOAD_TYPE_ADVERT << PH_TYPE_SHIFT);
  pkt.path_len = 0;
  memcpy(pkt.payload, peer(n).pub_key, PUB_KEY_SIZE);
  memcpy(&pkt.payload[PUB_KEY_SIZE], &timestamp, 4);
  memset(&pkt.payload[PUB_KEY_SIZE + 4], 0x5A, SIGNATURE_SIZE);
  memcpy(&pkt.payload[PUB_KEY_SIZE + 4 + SIGNATURE_SIZE], data, len);
  pkt.payload_len = PUB_KEY_SIZE + 4 + SIGNATURE_SIZE + len;
  return pkt;
}

inline void receiveAdvert(Companion& node, uint8_t n, uint32_t timestamp) {
  mesh::Packet pkt = advertPacket(n, timestamp);
  const int app_data = PUB_KEY_SIZE + 4 + SIGNATURE_SIZE;
  node.onAdvertRecv(&pkt, peer(n), timestamp, &pkt.payload[app_data], pkt.payload_len - app_data);
}

inline void sendCommand(Companion& node, App& app, uint8_t code, const uint8_t* arg, size_t len) {
  app.frame[0] = code;
  memcpy(&app.frame[1], arg, len);
  app.frame_len = 1 + len;
  node.loop();
}

inline void runFor(Companion& node, uint32_t secs) {
  for (uint32_t i = 0; i < secs; i++) {
    g_mock_millis += 1000;
    node.loop();
  }
}
