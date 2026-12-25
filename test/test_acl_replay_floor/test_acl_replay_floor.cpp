// The replay floor (ClientACL::persistTimestamp) must survive a reboot, a torn
// write, an ACL write the reboot beat, and an ACL wipe -- otherwise a captured
// admin command (a `reboot` among them) is accepted again after every boot.

#include <gtest/gtest.h>

#define NRF52_PLATFORM 1
#ifndef MAX_PATH_SIZE
  #define MAX_PATH_SIZE 64
#endif
#include "../../src/helpers/ClientACL.cpp"
#include "../../src/helpers/AtomicFile.cpp"

// src/Identity.cpp needs ed25519; ClientACL only stores keys and asks for a secret.
mesh::Identity::Identity() { memset(pub_key, 0, sizeof(pub_key)); }
mesh::LocalIdentity::LocalIdentity() { memset(prv_key, 0, sizeof(prv_key)); }
void mesh::LocalIdentity::calcSharedSecret(uint8_t* secret, const uint8_t*) const { memset(secret, 0x11, PUB_KEY_SIZE); }

namespace {

const uint32_t NOW = 1763400000;   // 2025-11-17

mesh::Identity idFor(uint8_t n) {
  uint8_t key[PUB_KEY_SIZE];
  memset(key, n, sizeof(key));
  return mesh::Identity(key);
}

struct Node {
  Adafruit_LittleFS fs;
  mesh::LocalIdentity self;
  ClientACL* acl = nullptr;

  Node() { boot(); }
  ~Node() { delete acl; }

  void boot() {   // a reboot: RAM gone, flash kept
    delete acl;
    acl = new ClientACL();
    acl->load(&fs, self);
  }
  ClientInfo* admin(uint8_t n) {
    ClientInfo* c = acl->putClient(idFor(n), 0);
    c->permissions = PERM_ACL_ADMIN;
    return c;
  }
  // What the repeater does on an authenticated CLI packet.
  bool accept(ClientInfo* c, uint32_t ts) {
    if (ts <= c->last_timestamp) return false;
    acl->persistTimestamp(c, ts, NOW);
    c->last_timestamp = ts;
    return true;
  }
};

}  // namespace

TEST(AclReplayFloor, CapturedCommandIsRejectedAfterReboot) {
  Node n;
  ClientInfo* c = n.admin(1);
  ASSERT_TRUE(n.accept(c, NOW - 10));   // the captured `reboot`
  n.acl->save(&n.fs);
  n.boot();

  ClientInfo* again = n.acl->getClient(idFor(1).pub_key, PUB_KEY_SIZE);
  ASSERT_NE(again, nullptr);
  EXPECT_FALSE(n.accept(again, NOW - 10));   // the replay
  EXPECT_TRUE(n.accept(again, NOW - 5));     // the admin's next command
}

TEST(AclReplayFloor, RetryWritesNothing) {
  Node n;
  ClientInfo* c = n.admin(1);
  n.acl->persistTimestamp(c, NOW, NOW);
  int writes = n.fs.writes;
  n.acl->persistTimestamp(c, NOW, NOW);
  n.acl->persistTimestamp(c, NOW - 1, NOW);
  EXPECT_EQ(n.fs.writes, writes);
}

TEST(AclReplayFloor, RunawayClockIsNotPersisted) {
  Node n;
  ClientInfo* c = n.admin(1);
  ASSERT_TRUE(n.accept(c, NOW + 30 * 86400));   // accepted in this session, as upstream
  n.acl->save(&n.fs);
  n.boot();
  // ...but it does not lock the admin with a correct clock out after a reboot.
  ClientInfo* again = n.acl->getClient(idFor(1).pub_key, PUB_KEY_SIZE);
  EXPECT_TRUE(n.accept(again, NOW));
}

TEST(AclReplayFloor, LoginTheLazyAclWriteMissedKeepsItsFloor) {
  Node n;
  ClientInfo* c = n.admin(2);
  ASSERT_TRUE(n.accept(c, NOW - 100));   // password login...
  n.boot();                              // ...and a reboot before acl.save()
  EXPECT_EQ(n.acl->getClient(idFor(2).pub_key, PUB_KEY_SIZE), nullptr);

  // The replayed login re-adds the client: its floor must come back with it.
  ClientInfo* replay = n.acl->putClient(idFor(2), 0);
  EXPECT_FALSE(n.accept(replay, NOW - 100));
}

TEST(AclReplayFloor, FloorsOutliveAclClear) {
  Node n;
  ASSERT_TRUE(n.accept(n.admin(3), NOW - 50));
  n.acl->save(&n.fs);
  n.acl->clear();
  n.boot();
  EXPECT_FALSE(n.accept(n.acl->putClient(idFor(3), 0), NOW - 50));
}

TEST(AclReplayFloor, GuestTrafficWritesNothing) {
  Node n;
  ClientInfo* g = n.acl->putClient(idFor(4), 0);
  g->permissions = PERM_ACL_GUEST;   // anybody, with the default empty guest password
  int writes = n.fs.writes;
  for (uint32_t i = 0; i < 1000; i++) ASSERT_TRUE(n.accept(g, NOW - 1000 + i));
  EXPECT_EQ(n.fs.writes, writes);
}

TEST(AclReplayFloor, GuestsDoNotPushOutAdminFloors) {
  Node n;
  ASSERT_TRUE(n.accept(n.admin(3), NOW - 50));
  n.acl->save(&n.fs);
  n.acl->clear();   // the admin's floor is an orphan now
  for (int i = 0; i < 4 * MAX_CLIENTS; i++) {   // a flood of fresh guest identities
    ClientInfo* c = n.acl->putClient(idFor(100 + i), 0);
    c->permissions = PERM_ACL_GUEST;
    c->last_activity = i;
    n.accept(c, NOW - 10);
  }
  n.boot();
  EXPECT_FALSE(n.accept(n.acl->putClient(idFor(3), 0), NOW - 50));
}

TEST(AclReplayFloor, TornWriteFallsBackToTheOtherSlot) {
  Node n;
  ClientInfo* c = n.admin(1);
  ASSERT_TRUE(n.accept(c, NOW - 30));
  ASSERT_TRUE(n.accept(c, NOW - 20));
  n.acl->save(&n.fs);
  n.boot();

  // The next write must go over the OLDER slot; tear it halfway.
  std::map<std::string, std::string> before = n.fs.files;
  c = n.acl->getClient(idFor(1).pub_key, PUB_KEY_SIZE);
  n.acl->persistTimestamp(c, NOW - 10, NOW);
  std::string written;
  for (auto& f : n.fs.files) {
    if (f.first.rfind("/s_acl_ts", 0) == 0 && before[f.first] != f.second) written = f.first;
  }
  ASSERT_FALSE(written.empty());
  n.fs.files[written].resize(n.fs.files[written].size() / 2);
  n.boot();

  // The newest COMPLETE write (NOW - 20) holds: the torn one guarded a command
  // that never ran.
  c = n.acl->getClient(idFor(1).pub_key, PUB_KEY_SIZE);
  EXPECT_EQ(c->last_timestamp, NOW - 20);
}

TEST(AclReplayFloor, CorruptedSlotIsIgnored) {
  Node n;
  ClientInfo* c = n.admin(1);
  ASSERT_TRUE(n.accept(c, NOW - 30));
  ASSERT_TRUE(n.accept(c, NOW - 20));
  n.acl->save(&n.fs);
  for (auto& f : n.fs.files) {
    if (f.first.rfind("/s_acl_ts", 0) == 0) f.second[9] ^= 0x01;   // flip one bit in the timestamp
  }
  n.boot();
  c = n.acl->getClient(idFor(1).pub_key, PUB_KEY_SIZE);
  EXPECT_EQ(c->last_timestamp, 0u);   // both slots garbage -> no floor, but no garbage floor either
}

TEST(AclReplayFloor, AlternatesSlotsAcrossReboots) {
  Node n;
  ClientInfo* c = n.admin(1);
  uint32_t ts = NOW - 1000;
  for (int boot = 0; boot < 5; boot++) {
    for (int k = 0; k < 3; k++) ASSERT_TRUE(n.accept(c, ++ts));
    n.acl->save(&n.fs);
    n.boot();
    c = n.acl->getClient(idFor(1).pub_key, PUB_KEY_SIZE);
    ASSERT_EQ(c->last_timestamp, ts) << "boot " << boot;
    ASSERT_EQ(c->last_req_timestamp, ts) << "boot " << boot;   // REQ floor (upstream split) comes back too
  }
}

TEST(AclReplayFloor, FailedOpenDoesNotRotateSlot) {
  Node n;
  ClientInfo* c = n.admin(1);
  ASSERT_TRUE(n.accept(c, NOW - 30));   // slot 0 -> next slot 1
  ASSERT_TRUE(n.accept(c, NOW - 20));   // slot 1 -> next slot 0 (oldest)
  n.acl->save(&n.fs);

  // Open fails on slot 0: must NOT advance to slot 1 (which holds NOW - 20).
  n.fs.fail_next_write_open = true;
  ASSERT_TRUE(n.accept(c, NOW - 15));

  // Next write is torn; because slot stayed 0, slot 1 (NOW - 20) stays intact.
  n.fs.short_next_write = 5;
  ASSERT_TRUE(n.accept(c, NOW - 10));

  n.boot();
  c = n.acl->getClient(idFor(1).pub_key, PUB_KEY_SIZE);
  EXPECT_EQ(c->last_timestamp, NOW - 20);
}

TEST(AclReplayFloor, ShortWriteDoesNotRotateSlot) {
  Node n;
  ClientInfo* c = n.admin(1);
  ASSERT_TRUE(n.accept(c, NOW - 30));   // slot 0
  ASSERT_TRUE(n.accept(c, NOW - 20));   // slot 1
  n.acl->save(&n.fs);

  // Two consecutive short writes must both target slot 0 and leave slot 1 intact.
  n.fs.short_next_write = 4;
  ASSERT_TRUE(n.accept(c, NOW - 15));
  n.fs.short_next_write = 4;
  ASSERT_TRUE(n.accept(c, NOW - 10));

  n.boot();
  c = n.acl->getClient(idFor(1).pub_key, PUB_KEY_SIZE);
  EXPECT_EQ(c->last_timestamp, NOW - 20);
}

// --- flash wear: only what may change the node writes on every packet ---------

namespace {

// What the repeater does on an authenticated binary request / CLI command.
bool acceptReq(Node& n, ClientInfo* c, uint8_t type, uint32_t ts, uint32_t now) {
  if (ts <= c->last_req_timestamp) return false;
  n.acl->persistReq(c, type, ts, now);
  c->last_req_timestamp = ts;
  return true;
}
bool acceptCli(Node& n, ClientInfo* c, const char* cmd, uint32_t ts, uint32_t now) {
  if (ts <= c->last_timestamp) return false;
  n.acl->persistCommand(c, cmd, ts, now);
  c->last_timestamp = ts;
  return true;
}
const uint8_t READS[] = { 0x01, 0x03, 0x04, 0x05, 0x06, 0x07, 0xF1 };

}  // namespace

TEST(AclReplayFloor, ReadsWriteOncePerDay) {
  Node n;
  ClientInfo* c = n.admin(1);
  int writes = n.fs.writes;
  uint32_t t = NOW;
  for (int i = 0; i < 3 * 24 * 60; i++, t += 60) {   // one read a minute for three days
    if (i % 2) ASSERT_TRUE(acceptReq(n, c, READS[i % sizeof(READS)], t, t));
    else       ASSERT_TRUE(acceptCli(n, c, "get radio", t, t));
  }
  EXPECT_EQ(n.fs.writes - writes, 3);
}

TEST(AclReplayFloor, FirmwareChunksWriteNothing) {
  Node n;
  ClientInfo* c = n.admin(1);
  ASSERT_TRUE(acceptCli(n, c, "fw begin 40960 7", NOW, NOW));
  int writes = n.fs.writes;
  for (uint32_t i = 1; i <= 2000; i++) {
    n.acl->persistReq(c, 0xF0, NOW + i, NOW + 2 * 86400);   // not even past the daily window
    n.acl->persistCommand(c, "fw w 96 AAAA", NOW + i, NOW + 2 * 86400);
    n.acl->persistCommand(c, "01|fw w 96 AAAA", NOW + i, NOW + 2 * 86400);
  }
  EXPECT_EQ(n.fs.writes, writes);
}

TEST(AclReplayFloor, WhatChangesTheNodeIsWrittenAtOnce) {
  Node n;
  ClientInfo* c = n.admin(1);
  uint32_t ts = NOW;
  ASSERT_TRUE(acceptReq(n, c, 0x01, ts, ts));   // the daily write is spent
  for (const char* cmd : { "reboot", "set tx 22", "01|set repeat off", "fw begin 40960 7", "fw apply",
                           "password x", "advert", "ver", "getx", "  erase", "" }) {
    int writes = n.fs.writes;
    ++ts;
    ASSERT_TRUE(acceptCli(n, c, cmd, ts, ts));
    EXPECT_EQ(n.fs.writes, writes + 1) << cmd;
    EXPECT_EQ(c->saved_timestamp, ts) << cmd;
  }
  for (int type = 0; type < 256; type++) {      // unknown request types included
    if (type == 0xF0 || memchr(READS, type, sizeof(READS))) continue;
    int writes = n.fs.writes;
    ++ts;
    ASSERT_TRUE(acceptReq(n, c, type, ts, ts));
    EXPECT_EQ(n.fs.writes, writes + 1) << type;
  }
}

// The repeater keeps separate floors for requests and commands. A command sent
// BEFORE a read whose write was skipped, but heard after it, must still be written.
TEST(AclReplayFloor, CommandOlderThanASkippedReadIsStillProtected) {
  Node n;
  ClientInfo* c = n.admin(1);
  ASSERT_TRUE(acceptReq(n, c, 0x01, NOW, NOW));
  ASSERT_TRUE(acceptReq(n, c, 0x01, NOW + 100, NOW + 100));     // skipped
  ASSERT_TRUE(acceptCli(n, c, "reboot", NOW + 50, NOW + 101));
  n.acl->save(&n.fs);
  n.boot();
  c = n.acl->getClient(idFor(1).pub_key, PUB_KEY_SIZE);
  EXPECT_FALSE(acceptCli(n, c, "reboot", NOW + 50, NOW + 200));
  // All a power cut opens: the skipped read is answered once more.
  EXPECT_TRUE(acceptReq(n, c, 0x01, NOW + 100, NOW + 200));
  EXPECT_FALSE(acceptReq(n, c, 0x01, NOW + 100, NOW + 201));
}

TEST(AclReplayFloor, ClockSetBackDoesNotStopTheDailyWrite) {
  Node n;
  ClientInfo* c = n.admin(1);
  ASSERT_TRUE(acceptReq(n, c, 0x01, NOW, NOW));
  int writes = n.fs.writes;
  ASSERT_TRUE(acceptReq(n, c, 0x01, NOW + 1, NOW - 3600));
  EXPECT_EQ(n.fs.writes, writes + 1);
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
