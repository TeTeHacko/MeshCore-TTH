// #3990: the TX budget must refill at the configured duty cycle however often
// the main loop runs. The refill of one pass was truncated to whole ms, so at a
// 10 % duty cycle a node looping every 19 ms got back only half of its airtime.

#include <gtest/gtest.h>
#include "MeshHost.h"
#include "MeshHostDeps.h"

namespace {

// A packet is due, but the radio is not free for it: every loop() reaches the
// budget, nothing is ever sent.
struct WaitingPacketManager : public EmptyPacketManager {
  int getOutboundCount(uint32_t) const override { return 1; }
};

struct Node : public mesh::Mesh {
  unsigned long window = 0;   // begin() fills the budget to window * duty: 0 = start empty
  Node(HostDeps& d, mesh::PacketManager& mgr) : Mesh(d.radio, d.clock, d.rng, d.rtc, mgr, d.tables) {}
  float getAirtimeBudgetFactor() const override { return 9.0f; }   // 10 %
  unsigned long getDutyCycleWindowMs() const override { return window; }
};

class TxBudgetRefill : public ::testing::TestWithParam<int> {};

TEST_P(TxBudgetRefill, MatchesTheDutyCycle) {
  const int loop_ms = GetParam();
  const unsigned long RUN_MS = 600000;
  HostDeps deps;
  WaitingPacketManager mgr;
  Node node(deps, mgr);
  node.begin();
  ASSERT_EQ(node.getRemainingTxBudget(), 0u);
  node.window = 3600000;

  unsigned long elapsed = 0;
  for (; elapsed < RUN_MS; elapsed += loop_ms) {
    deps.clock.now += loop_ms;
    node.loop();
  }

  const double configured = elapsed * 0.1;
  EXPECT_GE(node.getRemainingTxBudget(), configured * 0.98);
  EXPECT_LE(node.getRemainingTxBudget(), configured * 1.001 + 1);   // nor more than allowed
}

INSTANTIATE_TEST_SUITE_P(LoopPeriodMs, TxBudgetRefill, ::testing::Values(1, 3, 7, 10, 15, 19, 25, 50));

}  // namespace

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
