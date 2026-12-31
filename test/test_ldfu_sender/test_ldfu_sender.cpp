// LDFU sender (src/helpers/ldfu/LdfuSender.cpp) against a model of the node side
// as the LDFU bootloader 1.1.0 behaves (src/ldfu/ldfu_transport.c): beacons with
// a nonce, START proven by MAC, BUSY_ERASE, windows with a bitmap, session
// suspend after 60 s, FINISH checking the whole image. Time is simulated.
#include <gtest/gtest.h>
#include <string.h>

#include <deque>
#include <functional>
#include <vector>

#include "helpers/ldfu/LdfuSender.h"

using namespace ldfu;

namespace {

typedef std::vector<uint8_t> Bytes;

uint32_t rd32(const uint8_t* p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
void wr32(uint8_t* p, uint32_t v) {
  for (int i = 0; i < 4; i++) p[i] = (uint8_t)(v >> (8 * i));
}

// Stands in for HMAC-SHA256: depends on every byte of key and message.
void fakeMac(const uint8_t* key, const uint8_t* msg, size_t len, uint8_t* out) {
  uint64_t h = 1469598103934665603ull;
  for (size_t i = 0; i < TOKEN_LEN; i++) h = (h ^ key[i]) * 1099511628211ull;
  for (size_t i = 0; i < len; i++) h = (h ^ msg[i]) * 1099511628211ull;
  for (size_t i = 0; i < MAC_LEN; i++) {
    out[i] = (uint8_t)(h >> (8 * (i % 8)));
    if (i == 7) h *= 1099511628211ull;
  }
}

const uint32_t NODE_ID = 0x1A2B3C4D;
const uint8_t TOKEN[TOKEN_LEN] = { 1, 2, 3, 4, 5, 6, 7, 8 };

class Node {
public:
  enum { IDLE_S, ERASING, ACTIVE, SUSPENDED, GONE } state = IDLE_S;
  uint8_t proto = 2;
  uint8_t nonce[NONCE_LEN] = { 9, 9, 9, 9, 9, 9, 9, 9 };
  uint8_t start_nonce[NONCE_LEN] = {};
  uint8_t session = 0, sessions = 0;
  uint32_t size = 0, base = 0, bitmap = 0, chunks = 0;
  Bytes sha, flash, expect;
  std::vector<bool> got;
  int erases = 0, finishes = 0, aborts = 0;
  uint32_t ready_at = 0, last_rx = 0, next_beacon = 0;
  bool silent = false;          // powered off
  bool deaf_after_data = false;
  uint32_t deaf_until = 0;
  bool lose_finish_ack = false;
  std::function<void(uint8_t, const uint8_t*, size_t, std::deque<Bytes>&)> spy;

  void newNonce() { nonce[0]++; nonce[1] += 3; }

  Bytes frame(uint8_t type, uint16_t seq, const Bytes& pl) {
    Bytes f(HDR_LEN);
    f[0] = type;
    f[1] = type == T_BEACON ? 0 : session;
    wr32(&f[2], NODE_ID);
    f[6] = (uint8_t)seq;
    f[7] = (uint8_t)(seq >> 8);
    f.insert(f.end(), pl.begin(), pl.end());
    return f;
  }

  void tick(uint32_t now, std::deque<Bytes>& air) {
    if (silent || state == GONE) return;
    if (state == ACTIVE && now - last_rx > 60000) state = SUSPENDED;
    if ((state == IDLE_S || state == SUSPENDED) && (int32_t)(now - next_beacon) >= 0) {
      next_beacon = now + 3200;
      Bytes p(31, 0);
      p[0] = proto;
      p[1] = 4;    // board id
      p[7] = 0x01 | (state == SUSPENDED ? 0x04 : 0);
      p[22] = (uint8_t)-30;
      memcpy(&p[23], nonce, NONCE_LEN);
      air.push_back(frame(T_BEACON, 0, p));
    }
  }

  void ack(std::deque<Bytes>& air, uint8_t status, uint16_t seq, uint32_t hold = 0) {
    Bytes p(24, 0);
    p[0] = status;
    p[1] = session;
    p[2] = (uint8_t)base;
    p[3] = (uint8_t)(base >> 8);
    wr32(&p[4], bitmap);
    wr32(&p[8], hold);
    p[12] = (uint8_t)-31;
    p[14] = (uint8_t)seq;
    p[15] = (uint8_t)(seq >> 8);
    memcpy(&p[16], nonce, NONCE_LEN);
    air.push_back(frame(T_ACK, seq, p));
  }

  bool macOk(const uint8_t* n, const uint8_t* pl, size_t signed_len) {
    Bytes msg(n, n + NONCE_LEN);
    uint8_t id[4];
    wr32(id, NODE_ID);
    msg.insert(msg.end(), id, id + 4);
    msg.insert(msg.end(), pl, pl + signed_len);
    uint8_t mac[MAC_LEN];
    fakeMac(TOKEN, msg.data(), msg.size(), mac);
    return memcmp(mac, pl + signed_len, MAC_LEN) == 0;
  }

  void receive(const Bytes& f, uint32_t now, std::deque<Bytes>& air) {
    if (silent || state == GONE || f.size() < HDR_LEN || rd32(&f[2]) != NODE_ID) return;
    if (now < deaf_until) return;
    if (state == ERASING) {
      if (now < ready_at) return;   // deaf while erasing
      state = ACTIVE;
      last_rx = now;
    }
    uint8_t type = f[0];
    uint16_t seq = (uint16_t)(f[6] | (f[7] << 8));
    const uint8_t* pl = f.data() + HDR_LEN;
    size_t len = f.size() - HDR_LEN;
    if (spy) spy(type, pl, len, air);

    if (type == T_START) {
      if (len < 44 + MAC_LEN || pl[0] != 2 || len != 44u + pl[43] + MAC_LEN) return ack(air, ST_BAD_PARAM, seq);
      uint32_t sz = rd32(&pl[3]);
      Bytes s(pl + 11, pl + 11 + SHA_LEN);
      bool keep = (state == ACTIVE || state == SUSPENDED) && sz == size && s == sha && ((pl[1] & 1) || (base == 0 && bitmap == 0));
      if (macOk(nonce, pl, 44 + pl[43])) {
        memcpy(start_nonce, nonce, NONCE_LEN);
        newNonce();
      } else if (!(keep && macOk(start_nonce, pl, 44 + pl[43]))) {
        return ack(air, ST_BAD_TOKEN, seq);
      }
      last_rx = now;
      if (keep) {
        state = ACTIVE;
        return ack(air, ST_OK, seq);
      }
      size = sz;
      sha = s;
      chunks = (size + CHUNK_LEN - 1) / CHUNK_LEN;
      base = bitmap = 0;
      session = ++sessions;
      flash.assign(size, 0xFF);
      got.assign(chunks, false);
      erases++;
      state = ERASING;
      ready_at = now + 11000;
      return ack(air, ST_BUSY_ERASE, seq, 11000);
    }

    if (state == IDLE_S || f[1] != session) {
      if (type == T_DATA_ACKREQ || type == T_POLL || type == T_FINISH) ack(air, ST_BAD_STATE, seq);
      return;
    }
    if (state == SUSPENDED) state = ACTIVE;
    last_rx = now;
    if (type == T_DATA || type == T_DATA_ACKREQ) {
      uint32_t k = seq;
      ASSERT_LT(k, chunks);
      ASSERT_EQ(len, k + 1 == chunks ? size - k * CHUNK_LEN : CHUNK_LEN);
      if (k >= base && k - base <= WINDOW_MAX) {
        memcpy(&flash[k * CHUNK_LEN], pl, len);
        got[k] = true;
        while (base < chunks && got[base]) base++;
        bitmap = 0;
        for (uint32_t i = 0; i < 32 && base + 1 + i < chunks; i++)
          if (got[base + 1 + i]) bitmap |= 1u << i;
      }
      if (type == T_DATA_ACKREQ) ack(air, ST_OK, seq);
      else if (deaf_after_data) deaf_until = now + 2000;
    } else if (type == T_POLL) {
      ack(air, ST_OK, seq);
    } else if (type == T_FINISH) {
      finishes++;
      if (base < chunks) return ack(air, ST_INCOMPLETE, seq);
      uint8_t st = flash == expect ? ST_OK : ST_BAD_CRC;
      if (!lose_finish_ack) ack(air, st, seq);
      if (st == ST_OK) state = GONE;   // the application starts
    } else if (type == T_ABORT) {
      aborts++;
      state = IDLE_S;
      base = bitmap = 0;
      ack(air, ST_OK, seq);
    }
  }
};

// The radio of the sender, wired to the node. A full frame takes 41 ms.
class Air : public Radio {
public:
  Node node;
  std::deque<Bytes> to_sender;
  uint32_t now = 1000;
  Bytes tx;
  uint32_t tx_until = 0;
  bool sending = false;
  int sent = 0, lost = 0;
  std::function<bool(int, const Bytes&)> drop_up, drop_down;

  bool send(const uint8_t* f, size_t len) override {
    EXPECT_FALSE(sending);
    tx.assign(f, f + len);
    sending = true;
    tx_until = now + (uint32_t)((len + 9) * 160 / 1000) + 1;
    sent++;
    return true;
  }
  bool sendDone() override {
    if (!sending || now < tx_until) return false;
    sending = false;
    if (drop_up && drop_up(sent, tx)) {
      lost++;
    } else {
      node.receive(tx, now, to_sender);
    }
    return true;
  }
  void sendAbort() override { sending = false; }
  int receive(uint8_t* buf, size_t cap, int8_t* rssi) override {
    if (to_sender.empty()) return 0;
    Bytes f = to_sender.front();
    to_sender.pop_front();
    if (drop_down && drop_down(sent, f)) return 0;
    if (f.size() > cap) return 0;
    memcpy(buf, f.data(), f.size());
    *rssi = -29;
    return (int)f.size();
  }
  int channelRssi() override { return -110; }
  uint32_t random(uint32_t min, uint32_t) override { return min; }
  void hmac(const uint8_t key[TOKEN_LEN], const uint8_t* msg, size_t len, uint8_t out[MAC_LEN]) override {
    fakeMac(key, msg, len, out);
  }
};

struct Bench {
  Air air;
  Sender sender;
  Bytes image;
  Params p;
  // host: bytes per loop step (0 = the host is gone)
  size_t host_rate = 170;
  uint32_t host_until = 0xFFFFFFFF;   // host stops sending at this offset
  int rewinds = 0;

  explicit Bench(size_t size) {
    image.resize(size);
    for (size_t i = 0; i < size; i++) image[i] = (uint8_t)(i * 7 + i / 251);
    memset(&p, 0, sizeof(p));
    p.target = NODE_ID;
    memcpy(p.token, TOKEN, TOKEN_LEN);
    p.size = (uint32_t)size;
    p.crc32 = 0x12345678;
    for (size_t i = 0; i < SHA_LEN; i++) p.sha256[i] = (uint8_t)(i + size);
    p.init_len = 14;
    memset(p.init, 0x5A, p.init_len);
    air.node.expect = image;
  }

  bool begin() { return sender.begin(&air, p, air.now); }

  void step() {
    air.now += 1;
    air.node.tick(air.now, air.to_sender);
    uint32_t off = sender.have();
    if (host_rate && off < image.size() && off < host_until && off < sender.limit()) {
      size_t n = image.size() - off < host_rate ? image.size() - off : host_rate;
      ASSERT_GE(sender.feed(off, &image[off], n), 0);
    }
    sender.loop(air.now);
  }

  // until the session ends or `ms` pass
  void run(uint32_t ms, const std::function<bool()>& stop = nullptr) {
    uint32_t end = air.now + ms;
    while (sender.active() && air.now < end) {
      step();
      if (stop && stop()) return;
    }
  }
};

}  // namespace

TEST(LdfuSender, SendsAWholeImage) {
  Bench b(100000);
  ASSERT_TRUE(b.begin());
  b.run(300000);
  EXPECT_EQ(b.sender.state(), DONE);
  EXPECT_EQ(b.sender.reason(), NONE);
  EXPECT_EQ(b.air.node.flash, b.image);
  Progress pr = b.sender.progress(b.air.now);
  EXPECT_EQ(pr.data_frames, (100000 + 239) / 240u);   // nothing sent twice
  EXPECT_EQ(pr.board, 4);
  EXPECT_EQ(pr.base, pr.total);
  EXPECT_EQ(b.air.node.erases, 1);
}

// As measured on the board: after a DATA frame it does not answer, the node
// hears nothing for a while. The default window must not run into that.
TEST(LdfuSender, NodeDeafAfterUnansweredData) {
  Bench b(30000);
  b.air.node.deaf_after_data = true;
  ASSERT_TRUE(b.begin());
  b.run(120000);
  EXPECT_EQ(b.sender.state(), DONE) << (int)b.sender.reason();
  EXPECT_EQ(b.sender.progress(b.air.now).data_frames, (30000 + 239) / 240u);
}

TEST(LdfuSender, ImageNotAMultipleOfTheChunk) {
  Bench b(240 * 50 + 4);
  ASSERT_TRUE(b.begin());
  b.run(100000);
  EXPECT_EQ(b.sender.state(), DONE);
  EXPECT_EQ(b.air.node.flash, b.image);
}

TEST(LdfuSender, RefusesNonsense) {
  Bench b(1000);
  b.p.size = 1001;
  EXPECT_FALSE(b.begin());
  b.p.size = 0;
  EXPECT_FALSE(b.begin());
  b.p.size = 1000;
  b.p.init_len = 0;
  EXPECT_FALSE(b.begin());
}

TEST(LdfuSender, LostFramesAreSentAgain) {
  Bench b(60000);
  ASSERT_TRUE(b.begin());
  b.air.drop_up = [](int n, const Bytes&) { return n % 7 == 3; };
  b.air.drop_down = [](int n, const Bytes& f) { return f[0] == T_ACK && n % 5 == 1; };
  b.run(600000);
  EXPECT_EQ(b.sender.state(), DONE) << (int)b.sender.reason();
  EXPECT_EQ(b.air.node.flash, b.image);
  EXPECT_GT(b.sender.progress(b.air.now).data_frames, 250u);
}

TEST(LdfuSender, WrongTokenSendsNoData) {
  Bench b(50000);
  b.p.token[0] ^= 1;
  ASSERT_TRUE(b.begin());
  b.run(120000);
  EXPECT_EQ(b.sender.state(), FAILED);
  EXPECT_EQ(b.sender.reason(), NODE_STATUS);
  EXPECT_EQ(b.sender.nodeStatus(), ST_BAD_TOKEN);
  EXPECT_EQ(b.air.node.erases, 0);
  EXPECT_EQ(b.sender.progress(b.air.now).data_frames, 0u);
}

TEST(LdfuSender, OldBootloaderIsRefusedBeforeTheTokenIsUsed) {
  Bench b(5000);
  b.air.node.proto = 1;
  ASSERT_TRUE(b.begin());
  b.run(60000);
  EXPECT_EQ(b.sender.state(), FAILED);
  EXPECT_EQ(b.sender.reason(), OLD_PROTOCOL);
  EXPECT_EQ(b.air.sent, 0);
}

TEST(LdfuSender, NoNodeGivesUp) {
  Bench b(5000);
  b.air.node.silent = true;
  ASSERT_TRUE(b.begin());
  b.run(120000);
  EXPECT_EQ(b.sender.state(), FAILED);
  EXPECT_EQ(b.sender.reason(), NO_ANSWER);
}

TEST(LdfuSender, CancelAbortsTheSession) {
  Bench b(100000);
  ASSERT_TRUE(b.begin());
  b.run(300000, [&] { return b.sender.progress(b.air.now).base > 100; });
  b.sender.cancel();
  b.run(5000);
  EXPECT_EQ(b.sender.state(), FAILED);
  EXPECT_EQ(b.sender.reason(), CANCELLED);
  EXPECT_EQ(b.air.node.aborts, 1);
}

TEST(LdfuSender, CancelDuringTheEraseAbortsOnceTheNodeListens) {
  Bench b(100000);
  ASSERT_TRUE(b.begin());
  b.run(60000, [&] { return b.sender.state() == ERASE; });
  b.sender.cancel();
  b.run(30000);
  EXPECT_EQ(b.sender.reason(), CANCELLED);
  EXPECT_EQ(b.air.node.aborts, 1);
}

TEST(LdfuSender, CancelBeforeTheSessionLeavesTheNodeAlone) {
  Bench b(5000);
  ASSERT_TRUE(b.begin());
  b.sender.cancel();
  b.step();
  EXPECT_EQ(b.sender.state(), FAILED);
  EXPECT_EQ(b.sender.reason(), CANCELLED);
  EXPECT_EQ(b.air.sent, 0);
}

TEST(LdfuSender, SilentHostEndsWithoutAbortAndALaterSessionResumes) {
  Bench b(100000);
  ASSERT_TRUE(b.begin());
  b.host_until = 40000;
  b.run(300000);
  EXPECT_EQ(b.sender.state(), FAILED);
  EXPECT_EQ(b.sender.reason(), HOST_TIMEOUT);
  EXPECT_EQ(b.air.node.aborts, 0);
  uint32_t kept = b.air.node.base;
  EXPECT_GT(kept, 100u);

  // a new session right away: the node still holds the old one and does not beacon
  Sender second;
  b.host_until = 0xFFFFFFFF;
  ASSERT_TRUE(second.begin(&b.air, b.p, b.air.now));
  uint32_t first_offset = 0;
  while (second.active()) {
    b.air.now += 1;
    b.air.node.tick(b.air.now, b.air.to_sender);
    uint32_t off = second.have();
    if (off < b.image.size() && off < second.limit()) {
      if (!first_offset) first_offset = off;
      size_t n = b.image.size() - off < 170 ? b.image.size() - off : 170;
      second.feed(off, &b.image[off], n);
    }
    second.loop(b.air.now);
    ASSERT_LT(b.air.now, 600000u);
  }
  EXPECT_EQ(second.state(), DONE) << (int)second.reason() << " " << (int)second.nodeStatus();
  EXPECT_EQ(first_offset, kept * CHUNK_LEN);   // continued, not from the start
  EXPECT_EQ(b.air.node.erases, 1);
  EXPECT_EQ(b.air.node.flash, b.image);
}

TEST(LdfuSender, ResumesASuspendedSessionFromItsBeacon) {
  Bench b(60000);
  ASSERT_TRUE(b.begin());
  b.run(300000, [&] { return b.sender.progress(b.air.now).base > 120; });
  b.sender.stop(HOST_TIMEOUT);
  for (int i = 0; i < 70000; i++) {   // the node suspends and beacons again
    b.air.now++;
    b.air.node.tick(b.air.now, b.air.to_sender);
  }
  b.air.to_sender.clear();
  ASSERT_EQ(b.air.node.state, Node::SUSPENDED);
  ASSERT_TRUE(b.begin());
  b.run(300000);
  EXPECT_EQ(b.sender.state(), DONE);
  EXPECT_EQ(b.air.node.erases, 1);
  EXPECT_EQ(b.air.node.flash, b.image);
}

// Another sender with a wider window left chunks ahead of `base` in the node:
// they are skipped, whatever the size of the buffer (LDFU_BUF_CHUNKS).
TEST(LdfuSender, ResumesPastChunksTheNodeAlreadyHolds) {
  Bench b(60000);
  ASSERT_TRUE(b.begin());
  b.run(300000, [&] { return b.sender.progress(b.air.now).base > 120; });
  b.sender.stop(HOST_TIMEOUT);
  Node& n = b.air.node;
  uint32_t held = n.base;
  for (uint32_t k = held + 1; k <= held + 31; k++) {
    memcpy(&n.flash[k * CHUNK_LEN], &b.image[k * CHUNK_LEN], CHUNK_LEN);
    n.got[k] = true;
    n.bitmap |= 1u << (k - held - 1);
  }
  for (int i = 0; i < 70000; i++) {
    b.air.now++;
    n.tick(b.air.now, b.air.to_sender);
  }
  b.air.to_sender.clear();
  ASSERT_TRUE(b.begin());
  b.run(300000);
  EXPECT_EQ(b.sender.state(), DONE) << (int)b.sender.reason();
  EXPECT_EQ(n.flash, b.image);
  EXPECT_EQ(b.sender.progress(b.air.now).data_frames, (60000 + 239) / 240u - held - 31);
}

TEST(LdfuSender, NodeThatDiesIsReportedLost) {
  Bench b(100000);
  ASSERT_TRUE(b.begin());
  b.run(300000, [&] { return b.sender.progress(b.air.now).base > 50; });
  b.air.node.silent = true;
  b.run(100000);
  EXPECT_EQ(b.sender.state(), FAILED);
  EXPECT_EQ(b.sender.reason(), NODE_LOST);
}

TEST(LdfuSender, NodeResetMidTransferEndsWithBadState) {
  Bench b(100000);
  ASSERT_TRUE(b.begin());
  b.run(300000, [&] { return b.sender.progress(b.air.now).base > 50; });
  b.air.node.state = Node::IDLE_S;
  b.air.node.session = 0;
  b.run(30000);
  EXPECT_EQ(b.sender.state(), FAILED);
  EXPECT_EQ(b.sender.reason(), NODE_STATUS);
  EXPECT_EQ(b.sender.nodeStatus(), ST_BAD_STATE);
}

TEST(LdfuSender, LostFinishAckAndNoMoreBeaconsIsProbablyDone) {
  Bench b(20000);
  b.air.node.lose_finish_ack = true;
  ASSERT_TRUE(b.begin());
  b.run(300000);
  EXPECT_EQ(b.sender.state(), DONE);
  EXPECT_EQ(b.sender.reason(), PROBABLY_DONE);
}

TEST(LdfuSender, DamagedImageIsRefusedByTheNode) {
  Bench b(20000);
  b.air.node.expect[100] ^= 1;
  ASSERT_TRUE(b.begin());
  b.run(300000);
  EXPECT_EQ(b.sender.state(), FAILED);
  EXPECT_EQ(b.sender.nodeStatus(), ST_BAD_CRC);
  EXPECT_EQ(b.air.node.aborts, 1);
}

TEST(LdfuSender, HostDataIsTakenOnlyInOrderAndWithinTheBuffer) {
  Bench b(100000);
  ASSERT_TRUE(b.begin());
  EXPECT_EQ(b.sender.limit(), 0u);   // no session yet
  uint8_t chunk[170] = {};
  EXPECT_EQ(b.sender.feed(0, chunk, sizeof(chunk)), 0);
  b.host_rate = 0;
  b.run(60000, [&] { return b.sender.state() == ERASE; });
  EXPECT_EQ(b.sender.limit(), (uint32_t)BUF_LEN);
  EXPECT_EQ(b.sender.feed(170, chunk, sizeof(chunk)), -1);   // a gap
  EXPECT_EQ(b.sender.feed(0, &b.image[0], 170), 170);
  EXPECT_EQ(b.sender.feed(0, &b.image[0], 170), 0);          // a repeat
  EXPECT_EQ(b.sender.feed(100, &b.image[100], 170), 100);    // overlapping: the new part
  EXPECT_EQ(b.sender.have(), 270u);
  while (b.sender.have() < BUF_LEN) b.sender.feed(b.sender.have(), &b.image[b.sender.have()], 170);
  EXPECT_EQ(b.sender.have(), (uint32_t)BUF_LEN);             // full
  b.host_rate = 170;
  b.run(300000);
  EXPECT_EQ(b.sender.state(), DONE);
  EXPECT_EQ(b.air.node.flash, b.image);
}

TEST(LdfuSender, SlowHostStillGetsThere) {
  Bench b(20000);
  b.host_rate = 1;   // 1 byte per ms: a window every few seconds, flushed partly
  ASSERT_TRUE(b.begin());
  b.run(300000);
  EXPECT_EQ(b.sender.state(), DONE);
  EXPECT_EQ(b.air.node.flash, b.image);
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
