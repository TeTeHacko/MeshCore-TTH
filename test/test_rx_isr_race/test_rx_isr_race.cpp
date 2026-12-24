// #3999: a packet may arrive (DIO1 -> setFlag()) between any two accesses to the
// driver's shared `state`, and must still be delivered. recvRaw() used to re-arm
// the receiver over a packet that had come after its first check.
//
// The interrupt is raised at every access in turn. The hook needs no change in
// the driver: its only 8-bit `static volatile uint8_t state` becomes
// `static hooked:: uint8_t state` below, a class whose reads and writes count.
// test_rx_isr_race_rxps builds the same with WITH_RX_POWERSAVING.

#include <gtest/gtest.h>
#include <Arduino.h>
#include <algorithm>
#include <cstring>

#define LORA_SF 8
using std::max;
using std::min;
inline long random(long lo, long) { return lo; }

namespace {
bool g_masked = false;   // interrupts disabled
int g_access = 0;        // accesses to `state` so far
int g_fire_at = -1;      // raise DIO1 at this one
void raiseDio1();
}  // namespace
#undef noInterrupts
#undef interrupts
#define noInterrupts() ((void)(g_masked = true))
#define interrupts() ((void)(g_masked = false))

#include <helpers/radiolib/RadioLibWrappers.h>   // before `volatile` is redefined
#ifdef WITH_RX_POWERSAVING
  #include "helpers/radiolib/RXPowerSaving.cpp"
#endif

namespace hooked {
using uint32_t = ::uint32_t;
class uint8_t {
  ::uint8_t _v;
  static void access() {
    if (g_access++ != g_fire_at) return;
    if (g_masked) { g_fire_at = g_access; return; }   // stays pending until the next access
    raiseDio1();
  }
public:
  uint8_t(int v) : _v((::uint8_t)v) {}
  operator int() const { access(); return _v; }
  uint8_t& operator=(int v) { access(); _v = (::uint8_t)v; return *this; }
  uint8_t& operator&=(int v) { access(); _v &= v; return *this; }
  uint8_t& operator|=(int v) { _v |= v; return *this; }   // only the ISR sets bits
};
}  // namespace hooked

#define volatile hooked::
#include "helpers/radiolib/RadioLibWrappers.cpp"
#undef volatile

namespace {

struct Board : public mesh::MainBoard {
  uint8_t getStartupReason() const override { return BD_STARTUP_NORMAL; }
  uint16_t getBattMilliVolts() override { return 3800; }
  const char* getManufacturerName() const override { return "mock"; }
  void reboot() override {}
};

struct Chip : public PhysicalLayer {
  void (*isr)() = nullptr;
  RadioLibIrqFlags_t irq = 0;
  bool listening = false, in_buffer = false;
  int received = 0, delivered = 0;

  void packetArrives() {
    if (!listening) return;   // nobody listening: no packet to lose
    irq |= 1UL << RADIOLIB_IRQ_RX_DONE;
    in_buffer = true;
    received++;
    isr();
  }
  void setPacketReceivedAction(void (*f)()) override { isr = f; }
  int16_t standby() override { listening = false; return RADIOLIB_ERR_NONE; }
  int16_t clearIrqFlags(RadioLibIrqFlags_t f) override { irq &= ~f; return RADIOLIB_ERR_NONE; }
  RadioLibIrqFlags_t getIrqFlags() override { return irq; }
  bool checkIrq(uint8_t bit) override { return irq >> bit & 1; }
  int16_t startReceive() override {   // a new receive drops what was not read
    irq = 0;
    in_buffer = false;
    listening = true;
    return RADIOLIB_ERR_NONE;
  }
  size_t getPacketLength(bool) override { return in_buffer ? 20 : 0; }
  int16_t readData(uint8_t*, size_t) override {
    delivered += in_buffer;
    in_buffer = false;
    irq = 0;
    return RADIOLIB_ERR_NONE;
  }
};

struct Driver : public RadioLibWrapper {
  using RadioLibWrapper::RadioLibWrapper;
  bool isReceivingPacket() override { return false; }
  void setParams(float, float, uint8_t, uint8_t) override {}
  float getCurrentRSSI() override { return -110; }
};

Chip* g_chip;
void raiseDio1() { g_chip->packetArrives(); }

TEST(RxIsrRace, PacketIsDeliveredWheneverDio1Fires) {
  int tried = 0;
  for (int at = 0;; at++) {
    ASSERT_LT(at, 1000);
    Chip chip;
    Board board;
    Driver driver(chip, board);
    uint8_t buf[256];
    g_chip = &chip;
    g_fire_at = -1;
    g_masked = false;
    driver.begin();
    for (int i = 0; i < 2; i++) driver.recvRaw(buf, 255);

    g_access = 0;
    g_fire_at = at;
    for (int i = 0; i < 6; i++) driver.recvRaw(buf, 255);
    if (g_access <= at) break;   // past the last access: every one was tried
    for (int i = 0; i < 3; i++) driver.recvRaw(buf, 255);
    if (chip.received == 0) continue;
    tried++;
    EXPECT_EQ(chip.delivered, chip.received) << "lost, DIO1 at access #" << at << " to `state`";
  }
  EXPECT_GE(tried, 6);   // the hook is in place and recvRaw() was really interrupted
}

}  // namespace

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
