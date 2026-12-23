#pragma once

// The five collaborators mesh::Mesh needs, doing nothing. Derive to override.

#include <Mesh.h>
#include <cstring>

struct IdleRadio : public mesh::Radio {
  int recvRaw(uint8_t*, int) override { return 0; }
  uint32_t getEstAirtimeFor(int) override { return 100; }
  float packetScore(float, int) override { return 1.0f; }
  bool startSendRaw(const uint8_t*, int) override { return true; }
  bool isSendComplete() override { return true; }
  void onSendFinished() override {}
  bool isInRecvMode() const override { return true; }
};

struct ManualClock : public mesh::MillisecondClock {
  unsigned long now = 1000;
  unsigned long getMillis() override { return now; }
};

struct FixedRNG : public mesh::RNG {
  void random(uint8_t* dest, size_t len) override { memset(dest, 0x42, len); }
};

struct FixedRTC : public mesh::RTCClock {
  uint32_t getCurrentTime() override { return 1700000000; }
  void setCurrentTime(uint32_t) override {}
};

struct EmptyPacketManager : public mesh::PacketManager {
  mesh::Packet* allocNew() override { return nullptr; }
  void free(mesh::Packet*) override {}
  void queueOutbound(mesh::Packet*, uint8_t, uint32_t) override {}
  mesh::Packet* getNextOutbound(uint32_t) override { return nullptr; }
  int getOutboundCount(uint32_t) const override { return 0; }
  int getOutboundTotal() const override { return 0; }
  int getFreeCount() const override { return 16; }
  mesh::Packet* getOutboundByIdx(int) override { return nullptr; }
  mesh::Packet* removeOutboundByIdx(int) override { return nullptr; }
  void queueInbound(mesh::Packet*, uint32_t) override {}
  mesh::Packet* getNextInbound(uint32_t) override { return nullptr; }
};

struct NoTables : public mesh::MeshTables {
  bool wasSeen(const mesh::Packet*) override { return false; }
  void markSeen(const mesh::Packet*) override {}
  void clear(const mesh::Packet*) override {}
};

struct HostDeps {
  IdleRadio radio;
  ManualClock clock;
  FixedRNG rng;
  FixedRTC rtc;
  NoTables tables;
};
