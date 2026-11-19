// CUSTOM (TeTeHacko): which transport a companion frame came over, and where a
// sensitive reply goes. The v1.17 merge swapped SerialDualInterface for this
// class, whose isConnectionSecure() was the base class's `true`, so USB could
// export the private key and read or set the BLE PIN.
#include <gtest/gtest.h>
#include <string.h>
#include <deque>
#include <vector>
#include "helpers/MultiSerialInterface.h"

class FakeIface : public BaseSerialInterface {
public:
  bool enabled = false;
  std::deque<std::vector<uint8_t>> inbox;
  std::vector<std::vector<uint8_t>> sent;

  void enable() override { enabled = true; }
  void disable() override { enabled = false; }
  bool isEnabled() const override { return enabled; }
  bool isConnected() const override { return true; }
  bool isWriteBusy() const override { return false; }
  size_t writeFrame(const uint8_t src[], size_t len) override {
    sent.emplace_back(src, src + len);
    return len;
  }
  size_t checkRecvFrame(uint8_t dest[]) override {
    if (inbox.empty()) return 0;
    auto f = inbox.front();
    inbox.pop_front();
    memcpy(dest, f.data(), f.size());
    return f.size();
  }
};

struct MultiSerial : ::testing::Test {
  MultiSerialInterface multi;
  FakeIface ble, usb;
  uint8_t buf[MAX_FRAME_SIZE + 1];

  void SetUp() override {
    multi.addInterface(InterfaceType::Bluetooth, &ble);
    multi.addInterface(InterfaceType::USB, &usb);
    multi.enable();
  }
};

TEST_F(MultiSerial, NothingReceivedIsNotSecure) {
  EXPECT_FALSE(multi.isConnectionSecure());
}

TEST_F(MultiSerial, UsbFrameIsNotSecure) {
  usb.inbox.push_back({1, 2, 3});
  ASSERT_EQ(multi.checkRecvFrame(buf), 3u);
  EXPECT_FALSE(multi.isConnectionSecure());
}

TEST_F(MultiSerial, BleFrameIsSecure) {
  ble.inbox.push_back({1, 2, 3});
  ASSERT_EQ(multi.checkRecvFrame(buf), 3u);
  EXPECT_TRUE(multi.isConnectionSecure());
}

TEST_F(MultiSerial, FollowsTheLatestFrame) {
  ble.inbox.push_back({1});
  multi.checkRecvFrame(buf);
  usb.inbox.push_back({2});
  multi.checkRecvFrame(buf);
  EXPECT_FALSE(multi.isConnectionSecure());   // a BLE session does not bless a later USB frame
}

TEST_F(MultiSerial, ReplyGoesOnlyToTheRequestingTransport) {
  ble.inbox.push_back({1});
  multi.checkRecvFrame(buf);
  const uint8_t key[] = {0xAA, 0xBB};
  EXPECT_EQ(multi.writeReplyFrame(key, 2), 2u);
  EXPECT_EQ(ble.sent.size(), 1u);
  EXPECT_TRUE(usb.sent.empty());
}

TEST_F(MultiSerial, PushStillGoesEverywhere) {
  const uint8_t push[] = {0x83};
  multi.writeFrame(push, 1);
  EXPECT_EQ(ble.sent.size(), 1u);
  EXPECT_EQ(usb.sent.size(), 1u);
}

TEST_F(MultiSerial, NoReplyBeforeAnyRequest) {
  const uint8_t key[] = {0xAA};
  EXPECT_EQ(multi.writeReplyFrame(key, 1), 0u);
  EXPECT_TRUE(ble.sent.empty());
  EXPECT_TRUE(usb.sent.empty());
}

TEST_F(MultiSerial, RemovedTransportForgetsTheSource) {
  ble.inbox.push_back({1});
  multi.checkRecvFrame(buf);
  multi.removeInterface(&ble);
  const uint8_t key[] = {0xAA};
  EXPECT_EQ(multi.writeReplyFrame(key, 1), 0u);
}

TEST(MultiSerialUsbOnly, SingleTransportStaysTrusted) {
  MultiSerialInterface multi;
  FakeIface usb;
  multi.addInterface(InterfaceType::USB, &usb);
  multi.enable();
  uint8_t buf[MAX_FRAME_SIZE + 1];
  usb.inbox.push_back({1});
  multi.checkRecvFrame(buf);
  EXPECT_TRUE(multi.isConnectionSecure());   // nothing to pair over, as before v1.17
}

int main(int argc, char** argv) {
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
