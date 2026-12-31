// `set pwr.*` must not answer OK when the threshold did not reach flash: it holds
// until the next reboot only, and on a mast that is a lost bootlock.

#include <gtest/gtest.h>
#include <Arduino.h>
#include <algorithm>
#include <cstring>

#define NRF52_PLATFORM 1
#define NRF52_POWER_MANAGEMENT 1
#define PWRMGT_RUNTIME 1
#define WITH_RX_POWERSAVING 1
#define LORA_SF 8
#define FIRMWARE_BUILD_EPOCH 0
#ifndef MAX_PATH_SIZE
  #define MAX_PATH_SIZE 64
#endif

// The shared LittleFS mock with rename() on top, which can be made to fail.
#define Adafruit_LittleFS MockFs
#include <Adafruit_LittleFS.h>
#undef Adafruit_LittleFS
class Adafruit_LittleFS : public MockFs {
public:
  bool fail_rename = false;
  bool rename(const char* from, const char* to) {
    if (fail_rename || !exists(from)) return false;
    files[to] = files[from];
    files.erase(from);
    return true;
  }
};

// Arduino and nRF52 names NodeMaintenance.cpp and RadioLibWrappers.cpp expect.
using std::min;
using std::max;
inline long random(long lo, long) { return lo; }
#define noInterrupts() ((void)0)
#define interrupts() ((void)0)
static struct { void printf(const char*, ...) {} } Serial;
static struct { uint32_t USBPULLUP; } g_usbd;
#define NRF_USBD (&g_usbd)
inline void NVIC_SystemReset() {}
inline uint32_t readResetReason() { return 0; }
extern "C" {
  void enterUf2Dfu(void) {}
  void enterSerialDfu(void) {}
  void enterOTADfu(void) {}
  uint32_t g_hardfault_record[4];
}
extern "C" void nrf52WakeFromISR() {}

#include "helpers/radiolib/RXPowerSaving.cpp"
#include "helpers/radiolib/RadioLibWrappers.cpp"
#include "helpers/NodeMaintenance.cpp"

// NodePrefs carries radio settings; no test command goes through them.
bool CommonRadioPrefs::setByKey(const char*, const char*) { return false; }
bool CommonRadioPrefs::getByKey(const char*, char*, size_t) { return false; }

// NRF52Board.cpp needs the SoftDevice: the boundary NodeMaintenance uses.
void NRF52Board::begin() {}
void NRF52Board::loop() {}
void NRF52Board::sleep(uint32_t) {}
void NRF52Board::powerOff() {}
void NRF52Board::shutdownPeripherals() {}
void NRF52Board::initiateShutdown(uint8_t) {}
float NRF52Board::getMCUTemperature() { return 0; }
bool NRF52Board::getBootloaderVersion(char*, size_t) { return false; }
bool NRF52Board::startOTAUpdate(const char*, char*) { return false; }
bool NRF52Board::startLdfuOTA(const char*, char*) { return false; }
bool NRF52Board::isExternalPowered() { return false; }
uint32_t NRF52Board::getResetReason() const { return 0; }
uint8_t NRF52Board::getShutdownReason() const { return 0; }
const char* NRF52Board::getResetReasonString(uint32_t) { return ""; }
const char* NRF52Board::getShutdownReasonString(uint8_t) { return "None"; }
bool NRF52Board::checkBootVoltage(const PowerMgtConfig*) { return true; }

namespace {

class Board : public NRF52Board {
public:
  Board() : NRF52Board(nullptr) {}
  uint16_t getBattMilliVolts() override { return 4200; }
  const char* getManufacturerName() const override { return "mock"; }
};

class Wrapper : public RadioLibWrapper {
public:
  Wrapper(PhysicalLayer& r, mesh::MainBoard& b) : RadioLibWrapper(r, b) {}
  bool isReceivingPacket() override { return false; }
  float getCurrentRSSI() override { return -120; }
  void setParams(float, float, uint8_t, uint8_t) override {}
};

struct Node {
  Adafruit_LittleFS fs;
  Board board;
  PhysicalLayer chip;
  Wrapper radio{chip, board};
  NodePrefs prefs;
  NodeMaintenance maint{board, radio};
  char reply[160] = "";

  Node() { maint.begin(&fs, &prefs, nullptr); }
  const char* cli(const char* command) {
    // handleCommand() compares fixed lengths with memcmp(), like on the node it
    // needs the command in a buffer longer than the text.
    char buf[160] = "";
    strncpy(buf, command, sizeof(buf) - 1);
    reply[0] = 0;
    EXPECT_TRUE(maint.handleCommand(0, buf, reply)) << command;
    return reply;
  }
};

struct Case { const char* command; const char* file; const char* text; };
const Case CASES[] = {
  { "set pwr.bootlock 3800", "/pwr_guard", "bootlock 3800 mV, cutoff off" },
  { "set pwr.cutoff 3100",   "/pwr_guard", "bootlock off, cutoff 3100 mV" },
  { "set pwr.rxgain 3600",   "/pwr_save",  "rxgain save <3600 mV, restore >=3750 mV" },
  { "set pwr.rxps 3500",     "/pwr_save",  "rxps save <3500 mV, restore >=3650 mV" },
  { "set pwr.rxgain off",    "/pwr_save",  "rxgain save off" },
};

void expectNotSaved(Node& n, const Case& c) {
  const std::string want = std::string("Error: not saved, applies only until reboot: ") + c.text;
  EXPECT_EQ(std::string(n.cli(c.command)), want);
}

}  // namespace

TEST(PwrSaveErrors, SavedValueAnswersOk) {
  for (const Case& c : CASES) {
    Node n;
    EXPECT_EQ(std::string(n.cli(c.command)), std::string("OK - ") + c.text);
    EXPECT_TRUE(n.fs.exists(c.file)) << c.command;
  }
}

TEST(PwrSaveErrors, FileThatDoesNotOpen) {
  for (const Case& c : CASES) {
    Node n;
    n.fs.fail_next_write_open = true;
    expectNotSaved(n, c);
    EXPECT_FALSE(n.fs.exists(c.file)) << c.command;
  }
}

TEST(PwrSaveErrors, ShortWrite) {
  for (const Case& c : CASES) {
    Node n;
    n.fs.short_next_write = 1;
    expectNotSaved(n, c);
    EXPECT_FALSE(n.fs.exists(c.file)) << c.command;
  }
}

TEST(PwrSaveErrors, RenameFailsAndTheOldValueStays) {
  Node n;
  n.cli("set pwr.bootlock 3400");
  const std::string before = n.fs.files["/pwr_guard"];
  n.fs.fail_rename = true;
  expectNotSaved(n, CASES[0]);
  EXPECT_EQ(n.fs.files["/pwr_guard"], before);
  // the new value is in force until the reboot, and `get pwr` says so
  EXPECT_NE(std::string(n.cli("get pwr")).find("bootlock 3800 mV"), std::string::npos);
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
