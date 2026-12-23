#pragma once

// #3585: the reply to a remote CLI command must go to whoever sent it, also when
// the command itself moves the ACL (`setperm <key> 0` compacts the array, so a
// ClientInfo* taken before it points at another client afterwards).
//
// One body for the three roles, run through the real onPeerDataRecv(): the test
// defines `Node`, a subclass of the role under test, with
//   void console(char* cmd, char* reply)   the local console
// and includes this file last.

#include <gtest/gtest.h>
#include <memory>
#include <string>
#include <tuple>
#include <vector>

namespace {

const int ADMINS = 4;
const uint32_t SENT_AT = FIRMWARE_BUILD_EPOCH + 100;

// Client n: public key n,n,n,... and a two-hop route 0xn1 0xn2.
std::string keyHex(int n) {
  char b[3];
  snprintf(b, sizeof(b), "%02x", n);
  std::string s;
  for (int i = 0; i < PUB_KEY_SIZE; i++) s += b;
  return s;
}

struct RouteNode : public Node {
  using Node::Node;

  void setPerm(int n, int perm) {
    char reply[200] = "";
    std::string cmd = "setperm " + keyHex(n) + " " + std::to_string(perm);
    this->console(&cmd[0], reply);
    ASSERT_STREQ(reply, "OK");
  }
  int select(int n) {   // what Mesh does with the source hash of a packet
    uint8_t hash = (uint8_t)n;
    return this->searchPeersByHash(&hash);
  }
  void learnRoute(int n) {
    ASSERT_EQ(select(n), 1);
    uint8_t path[2] = {(uint8_t)(n << 4 | 1), (uint8_t)(n << 4 | 2)};
    mesh::Packet p;
    p.header = ROUTE_TYPE_FLOOD | (PAYLOAD_TYPE_PATH << PH_TYPE_SHIFT);
    p.path_len = 0;
    this->onPeerPathRecv(&p, 0, secret, path, 2, 0, nullptr, 0);
  }
  void remoteCommand(int from, const std::string& cmd) {
    ASSERT_EQ(select(from), 1);
    uint8_t data[MAX_PACKET_PAYLOAD + 1] = {0};
    uint32_t ts = SENT_AT;
    memcpy(data, &ts, 4);
    data[4] = TXT_TYPE_CLI_DATA << 2;
    memcpy(&data[5], cmd.data(), cmd.size());
    mesh::Packet p;
    p.header = ROUTE_TYPE_DIRECT | (PAYLOAD_TYPE_TXT_MSG << PH_TYPE_SHIFT);
    p.path_len = 0;
    this->onPeerDataRecv(&p, PAYLOAD_TYPE_TXT_MSG, 0, secret, data, 5 + cmd.size());
  }
  // The queued TXT_MSG datagrams (payload[0] = destination hash).
  std::vector<mesh::Packet*> replies() {
    std::vector<mesh::Packet*> out;
    for (int i = 0; i < this->_mgr->getOutboundTotal(); i++) {
      mesh::Packet* p = this->_mgr->getOutboundByIdx(i);
      if (p->getPayloadType() == PAYLOAD_TYPE_TXT_MSG) out.push_back(p);
    }
    return out;
  }

  uint8_t secret[PUB_KEY_SIZE] = {0};
};

struct Rig {
  ArduinoMillis ms;
  StdRNG rng;
  VolatileRTCClock rtc;
  SimpleMeshTables tables;
  RouteNode node{board, radio_driver, ms, rng, rtc, tables};
};

class CliReplyRoute : public ::testing::TestWithParam<std::tuple<int, int>> {};

TEST_P(CliReplyRoute, ReplyGoesToTheSender) {
  int from, removed;
  std::tie(from, removed) = GetParam();

  g_mock_millis = 1000;
  InternalFS.files.clear();
  // A node lives until power-off and never frees its packet pool: keep each one
  // reachable, or LeakSanitizer reports the pool.
  static std::vector<std::unique_ptr<Rig>> rigs;
  rigs.push_back(std::make_unique<Rig>());
  RouteNode* node = &rigs.back()->node;
  node->begin(&InternalFS);
  for (int n = 1; n <= ADMINS; n++) {
    node->setPerm(n, PERM_ACL_ADMIN);
    node->learnRoute(n);
  }
  ASSERT_TRUE(node->replies().empty());

  node->remoteCommand(from, "setperm " + keyHex(removed) + " 0");

  auto replies = node->replies();
  ASSERT_EQ(replies.size(), 1u);
  EXPECT_EQ(replies[0]->payload[0], from) << "addressed to another client";
  ASSERT_TRUE(replies[0]->isRouteDirect());
  ASSERT_EQ(replies[0]->getPathHashCount(), 2);
  EXPECT_EQ(replies[0]->path[0], from << 4 | 1) << "sent along another client's route";
  EXPECT_EQ(replies[0]->path[1], from << 4 | 2);
}

INSTANTIATE_TEST_SUITE_P(EverySenderAndRemovedClient, CliReplyRoute,
                         ::testing::Combine(::testing::Range(1, ADMINS + 1), ::testing::Range(1, ADMINS + 1)));

}  // namespace

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
