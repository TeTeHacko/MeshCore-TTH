// `set radio` copied its arguments into char tmp[132] with strcpy(); the command
// itself may be longer (160 bytes from the serial console, ~165 over the mesh).

#include "NodeHost.h"
#include <gtest/gtest.h>
#include <stdio.h>
#include <string>

#include "MeshHost.h"
#include "helpers/TxtDataHelpers.cpp"
#include "helpers/CommonRadioPrefs.cpp"
#include "helpers/radiolib/RadioLibWrappers.cpp"
extern "C" void nrf52WakeFromISR(void) {}

namespace {

struct Prefs : public CommonRadioPrefs {
  float freq = 869.432f, bw = 62.5f;
  uint8_t sf = 7, cr = 5;
  void structure() override { }
  float getFreq() const override { return freq; }
  void setFreq(float f) override { freq = f; }
  float getBandwidth() const override { return bw; }
  void setBandwidth(float b) override { bw = b; }
  uint8_t getSpreadFactor() const override { return sf; }
  void setSpreadFactor(uint8_t s) override { sf = s; }
  uint8_t getCodingRate() const override { return cr; }
  void setCodingRate(uint8_t c) override { cr = c; }
  float getAirtimeFactor() const override { return 1; }
  void setAirtimeFactor(float) override { }
  bool isCadEnabled() const override { return false; }
  void setCadEnabled(bool) override { }
  uint8_t getIntThresh() const override { return 0; }
  void setIntThresh(uint8_t) override { }
  uint8_t getRxGain() const override { return 0; }
  void setRxGain(uint8_t) override { }
  int8_t getTxPower() const override { return 14; }
  void setTxPower(int8_t) override { }
  float getRxDelay() const override { return 0; }
  void setRxDelay(float) override { }
  uint16_t getAgcResetInt() const override { return 0; }
  void setAgcResetInt(uint16_t) override { }
  uint8_t getHashMode() const override { return 1; }
  void setHashMode(uint8_t) override { }
  uint8_t getMultiAcks() const override { return 0; }
  void setMultiAcks(uint8_t) override { }
  float getFloodTxDelay() const override { return 0; }
  void setFloodTxDelay(float) override { }
  float getDirectTxDelay() const override { return 0; }
  void setDirectTxDelay(float) override { }
  uint8_t getFEMRxGain() const override { return 0; }
  void setFEMRxGain(uint8_t) override { }
  uint8_t getFEMTxGain() const override { return 0; }
  void setFEMTxGain(uint8_t) override { }
};

}  // namespace

TEST(RadioCli, SetRadioStillWorks) {
  Prefs p;
  char reply[160] = "";
  ASSERT_TRUE(p.handleCommand("set radio 868.5,125,9,6", 0, reply));
  EXPECT_STREQ(reply, "OK - reboot to apply");
  EXPECT_FLOAT_EQ(p.freq, 868.5f);
  EXPECT_FLOAT_EQ(p.bw, 125.0f);
  EXPECT_EQ(p.sf, 9);
  EXPECT_EQ(p.cr, 6);
}

// Every length a console line can have; without the bound the longer ones smash
// the stack (seen as an abort in [env:native_asan]).
TEST(RadioCli, OverlongSetRadioIsRefused) {
  for (size_t len = 100; len <= 250; len++) {
    Prefs p;
    char reply[160] = "";
    std::string cmd = "set radio 868.5,125,9,6";
    cmd += std::string(len - cmd.size(), 'x');
    ASSERT_TRUE(p.handleCommand(cmd.c_str(), 0, reply));
    EXPECT_STREQ(reply, "Error, invalid radio params") << len;
    EXPECT_FLOAT_EQ(p.freq, 869.432f) << len;
    EXPECT_EQ(p.sf, 7) << len;
  }
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
