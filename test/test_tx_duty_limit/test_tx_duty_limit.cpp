// A node with a full queue must not transmit more than its duty cycle. A packet
// may start on half of the longest airtime; what it used above that was forgiven,
// so at 10 % the longest packets took more than 16 % of the time.

#include <climits>
#include <vector>
#include <gtest/gtest.h>
#include "MeshHost.h"
#include "MeshHostDeps.h"

namespace {

const uint32_t MS_PER_BYTE = 4;   // about SF7 / 62.5 kHz
const uint32_t LONGEST_MS = MAX_TRANS_UNIT * MS_PER_BYTE;
const int LONGEST_FRAME = 2 + MAX_PATH_SIZE + MAX_PACKET_PAYLOAD;   // without transport codes

struct TimedRadio : public IdleRadio {
  ManualClock& clock;
  unsigned long done_at = 0;
  unsigned long air_ms = 0;
  unsigned long last_start = 0;
  explicit TimedRadio(ManualClock& c) : clock(c) {}
  uint32_t getEstAirtimeFor(int len) override { return len * MS_PER_BYTE; }
  bool startSendRaw(const uint8_t*, int len) override {
    last_start = clock.now;
    done_at = clock.now + len * MS_PER_BYTE;
    air_ms += len * MS_PER_BYTE;
    return true;
  }
  bool isSendComplete() override { return (long)(clock.now - done_at) >= 0; }
};

// two packets, sent in the order they were queued
struct ShortQueue : public EmptyPacketManager {
  mesh::Packet pool[2];
  std::vector<mesh::Packet*> unused{&pool[0], &pool[1]}, queue;
  static mesh::Packet* first(std::vector<mesh::Packet*>& v) {
    if (v.empty()) return nullptr;
    mesh::Packet* p = v.front();
    v.erase(v.begin());
    return p;
  }
  mesh::Packet* allocNew() override { return first(unused); }
  void free(mesh::Packet* p) override { unused.push_back(p); }
  void queueOutbound(mesh::Packet* p, uint8_t, uint32_t) override { queue.push_back(p); }
  mesh::Packet* getNextOutbound(uint32_t) override { return first(queue); }
  int getOutboundCount(uint32_t) const override { return queue.size(); }
};

struct Node : public mesh::Mesh {
  float af = 9.0f;                  // 10 %
  unsigned long window = 0;         // begin() fills the budget to window * duty: 0 = start empty
  Node(HostDeps& d, mesh::Radio& radio, mesh::PacketManager& mgr) : Mesh(radio, d.clock, d.rng, d.rtc, mgr, d.tables) {}
  float getAirtimeBudgetFactor() const override { return af; }
  unsigned long getDutyCycleWindowMs() const override { return window; }
};

struct TxDutyLimit : public ::testing::Test {
  HostDeps deps;
  TimedRadio radio{deps.clock};
  ShortQueue mgr;
  Node node{deps, radio, mgr};

  void start(unsigned long initial_window) {
    node.window = initial_window;
    node.begin();
    node.window = 3600000;
  }

  void send(int frame_len) {
    mesh::Packet* pkt = node.obtainNewPacket();
    ASSERT_NE(pkt, nullptr);
    pkt->header = (PAYLOAD_TYPE_RAW_CUSTOM << PH_TYPE_SHIFT) | ROUTE_TYPE_DIRECT;
    pkt->path_len = 0;
    int payload = frame_len - 2;            // header + path_len
    if (payload > MAX_PACKET_PAYLOAD) {     // the rest of the frame is path (2 B hops)
      int hops = (payload - MAX_PACKET_PAYLOAD + 1) / 2;
      pkt->path_len = (1 << 6) | hops;
      memset(pkt->path, 0, hops * 2);
      payload -= hops * 2;
    }
    pkt->payload_len = payload;
    memset(pkt->payload, 0, payload);
    ASSERT_EQ(pkt->getRawLength(), frame_len);
    node.sendPacket(pkt, 0);
  }

  // keeps the queue full (frame_len > 0), returns ms on air
  unsigned long run(unsigned long ms, int frame_len = 0) {
    unsigned long air0 = radio.air_ms;
    for (unsigned long i = 0; i < ms; i++) {
      deps.clock.now++;
      if (frame_len > 0 && !mgr.unused.empty()) send(frame_len);
      node.loop();
    }
    return radio.air_ms - air0;
  }

  // ms until the next packet starts
  unsigned long waitForSend(unsigned long limit) {
    unsigned long air0 = radio.air_ms, t0 = deps.clock.now;
    while (radio.air_ms == air0 && deps.clock.now - t0 < limit) run(1);
    return deps.clock.now - t0;
  }
};

TEST_F(TxDutyLimit, SaturatedQueueStaysAtTheLimit) {
  start(0);
  for (int len : {40, 120, 184, LONGEST_FRAME}) {
    run(60000, len);
    unsigned long air = run(1800000, len);
    EXPECT_LE(air, 180000 + LONGEST_MS) << len << " B";
    EXPECT_GE(air, 180000 - 2 * LONGEST_MS) << len << " B";
  }
}

TEST_F(TxDutyLimit, BurstAfterIdleIsNotDelayed) {
  start(3600000);
  EXPECT_GT(run(60000, LONGEST_FRAME), 58000u);
}

TEST_F(TxDutyLimit, WorstHourIsFullBudgetPlusRefill) {
  start(3600000);
  EXPECT_LE(run(3600000, LONGEST_FRAME), 2 * 360000 + LONGEST_MS);
}

TEST_F(TxDutyLimit, DebtIsNotReportedAsHugeBudget) {
  start(0);
  run(60000, LONGEST_FRAME);
  for (int i = 0; i < 20000; i++) {
    run(1, LONGEST_FRAME);
    ASSERT_LE(node.getRemainingTxBudget(), LONGEST_MS);
  }
}

TEST_F(TxDutyLimit, RaisedLimitAppliesToTheDebtAtOnce) {
  start(0);
  node.af = 99.0f;   // 1 %
  send(LONGEST_FRAME);
  waitForSend(200000);
  run(LONGEST_MS + 10);
  send(LONGEST_FRAME);
  run(5000);         // the wait is scheduled at 1 %
  node.af = 0.0f;    // no limit
  EXPECT_LE(waitForSend(200000), LONGEST_MS + 100);
}

// millis() skipping ahead by 2^24 ticks while a packet is on air (seen on nRF52)
TEST_F(TxDutyLimit, ClockJumpDuringSendDoesNotSilenceTheNode) {
  start(3600000);
  send(LONGEST_FRAME);
  run(10);
  deps.clock.now += 16777216;
  run(10);
  send(LONGEST_FRAME);
  EXPECT_LE(waitForSend(100000), 20000u);
}

TEST_F(TxDutyLimit, SendsAcrossMillisWrapWithDebt) {
  deps.clock.now = ULONG_MAX - 65000;
  start(0);
  run(60000, LONGEST_FRAME);
  EXPECT_NEAR(run(600000, LONGEST_FRAME), 60000, LONGEST_MS);
}

// 40 of the 50 days millis() lasts, without a send at 100 %: more than a signed budget holds
TEST_F(TxDutyLimit, SendsAfterWeeksOfSilence) {
  node.af = 0.0f;
  start(3600000);
  for (int i = 0; i < 8; i++) {   // the loop runs, but nothing is queued: the budget is not updated
    deps.clock.now += ULONG_MAX / 10;
    node.loop();
  }
  send(LONGEST_FRAME);
  EXPECT_LE(waitForSend(10000), 1000u);
}

}  // namespace

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
