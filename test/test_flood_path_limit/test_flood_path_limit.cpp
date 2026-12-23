// #3871: a repeater that appends itself to a flood path must leave a path the
// next hop reads the same way. The hop count has 6 bits: with 63 one-byte hops
// the 64th spilled into the hash-size bits, and the packet went on with no hops
// and two-byte hashes.

#include <gtest/gtest.h>
#include "MeshHost.h"
#include "MeshHostDeps.h"

namespace {

struct Repeater : public mesh::Mesh {
  Repeater(HostDeps& d, mesh::PacketManager& mgr) : Mesh(d.radio, d.clock, d.rng, d.rtc, mgr, d.tables) {}
  bool allowPacketForward(const mesh::Packet*) override { return true; }
  uint32_t getRetransmitDelay(const mesh::Packet*) override { return 0; }
  using Mesh::routeRecvPacket;
};

TEST(FloodPathLimit, ForwardedPathStaysReadableForEveryHopCount) {
  HostDeps deps;
  EmptyPacketManager mgr;
  Repeater node(deps, mgr);
  int cases = 0, forwarded = 0;
  for (int size = 1; size <= 3; size++) {
    for (int hops = 0; hops < 64; hops++) {
      mesh::Packet p;
      memset(p.path, 0xAA, sizeof(p.path));
      p.payload_len = 0;
      p.header = ROUTE_TYPE_FLOOD | (PAYLOAD_TYPE_ADVERT << PH_TYPE_SHIFT);
      p.setPathHashSizeAndCount(size, hops);
      if (!mesh::Packet::isValidPathLen(p.path_len)) continue;   // never leaves the parser
      cases++;
      if (node.routeRecvPacket(&p) == ACTION_RELEASE) continue;   // full path: dropped, fine
      forwarded++;
      EXPECT_EQ(p.getPathHashCount(), hops + 1) << hops << " hops of " << size << " B";
      EXPECT_EQ(p.getPathHashSize(), size) << hops << " hops of " << size << " B";
      EXPECT_TRUE(mesh::Packet::isValidPathLen(p.path_len)) << hops << " hops of " << size << " B";
    }
  }
  EXPECT_EQ(cases, 64 + 33 + 22);   // 1, 2 and 3 B hashes in a 64 B path
  EXPECT_GE(forwarded, cases - 4);   // the limit must not drop paths that still fit
}

}  // namespace

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
