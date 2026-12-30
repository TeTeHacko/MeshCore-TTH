// A packet that waited longer than MAX_PACKET_QUEUE_AGE_MS is dropped, not sent.
// Our part: the retry of a failed send does not make a packet younger, and the
// error bits of upstream and of this fork stay apart.

#include <gtest/gtest.h>
#include "MeshHost.h"
#include "MeshHostDeps.h"
#include "helpers/SimpleMeshTables.h"
#include "helpers/StaticPoolPacketManager.cpp"

namespace {

struct Radio : public IdleRadio {
  int started = 0, fail = 0;
  bool startSendRaw(const uint8_t*, int) override {
    if (fail > 0) { fail--; return false; }
    started++;
    return true;
  }
};

struct Node : public mesh::Mesh {
  Node(HostDeps& d, mesh::Radio& radio, mesh::PacketManager& mgr, mesh::MeshTables& tables)
      : Mesh(radio, d.clock, d.rng, d.rtc, mgr, tables) {}
  float getAirtimeBudgetFactor() const override { return 0.0f; }
};

struct TxExpiry : public ::testing::Test {
  HostDeps deps;
  Radio radio;
  SimpleMeshTables tables;
  // never freed by the node: static so LeakSanitizer does not report the pool
  StaticPoolPacketManager& mgr = *keep(new StaticPoolPacketManager(4));
  Node node{deps, radio, mgr, tables};

  static StaticPoolPacketManager* keep(StaticPoolPacketManager* m) {
    static std::vector<StaticPoolPacketManager*>& all = *new std::vector<StaticPoolPacketManager*>;
    all.push_back(m);
    return m;
  }

  void SetUp() override { node.begin(); }

  mesh::Packet* send(uint32_t delay_ms) {
    mesh::Packet* pkt = node.obtainNewPacket();
    pkt->header = (PAYLOAD_TYPE_RAW_CUSTOM << PH_TYPE_SHIFT) | ROUTE_TYPE_DIRECT;
    pkt->path_len = 0;
    pkt->payload_len = 4;
    memset(pkt->payload, 0x5A, 4);
    tables.markSeen(pkt);
    node.sendPacket(pkt, 0, delay_ms);
    return pkt;
  }

  void run(unsigned long ms) {
    for (unsigned long i = 0; i < ms; i += 10) {
      deps.clock.now += 10;
      node.loop();
    }
  }
};

TEST_F(TxExpiry, OverduePacketIsDroppedOnceAndForgotten) {
  mesh::Packet* pkt = send(120000);
  run(59000);
  EXPECT_EQ(node.getNumExpired(), 0u);
  EXPECT_TRUE(tables.wasSeen(pkt));
  run(2000);
  EXPECT_EQ(node.getNumExpired(), 1u);
  EXPECT_FALSE(tables.wasSeen(pkt));
  EXPECT_EQ(mgr.getFreeCount(), 4);
  EXPECT_EQ(mgr.getOutboundTotal(), 0);
  EXPECT_EQ(node.getErrFlags(), ERR_EVENT_PKT_EXPIRED);
  run(120000);
  EXPECT_EQ(radio.started, 0);
}

TEST_F(TxExpiry, RetryKeepsTheAgeOfTheFirstQueuing) {
  radio.fail = 1;
  send(59900);
  run(59950);
  EXPECT_EQ(node.getNumTxStartFail(), 1u);
  EXPECT_EQ(node.getErrFlags(), ERR_EVENT_TX_START_FAIL);
  run(2000);
  EXPECT_EQ(node.getNumExpired(), 1u);
  EXPECT_EQ(radio.started, 0);
  EXPECT_EQ(mgr.getFreeCount(), 4);
}

TEST(TxExpiryBits, DoNotCollide) {
  EXPECT_EQ(ERR_EVENT_PKT_EXPIRED, 1 << 4);   // upstream's: apps read it
  const int bits[] = {ERR_EVENT_FULL, ERR_EVENT_CAD_TIMEOUT, ERR_EVENT_STARTRX_TIMEOUT, ERR_EVENT_WATCHDOG_RESET,
                      ERR_EVENT_PKT_EXPIRED, ERR_EVENT_TX_START_FAIL, ERR_EVENT_TX_TIMEOUT, ERR_EVENT_DIAG1};
  int all = 0;
  for (int b : bits) {
    EXPECT_EQ(all & b, 0) << b;
    EXPECT_LE(b, 0xFFFF);
    all |= b;
  }
}

}  // namespace

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
