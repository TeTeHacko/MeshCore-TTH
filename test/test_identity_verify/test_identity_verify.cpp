// Identity::verify() on the nRF52840 against a model of libnrf_cc310 0.9.13.
//
// The model keeps what the disassembly of EcEdwSignVerify does with the power of
// the CryptoCell: it is counted up on entry and down in the common exit
// (PkaFinishAndMutexUnlock) -- which one path skips, the one for an all-zero key.

#include <gtest/gtest.h>
#include <string.h>

#define USE_CC310_HW_CRYPTO 1
#include "nrf_cc310/include/crys_ec_edw_api.h"
#include "nrf_cc310/include/ssi_pal_mutex.h"

extern "C" { SaSi_PalMutex sasiAsymCryptoMutex = 0; }

namespace {
int cc310_power = 0;   // the library's power counter: the CryptoCell is off only at 0
int cc310_calls = 0;
}

extern "C" CRYSError_t CRYS_ECEDW_Verify(uint8_t* sig, size_t, uint8_t* pub_key, size_t pub_key_len,
                                         uint8_t*, size_t, CRYS_ECEDW_TempBuff_t*) {
  cc310_calls++;
  sasiAsymCryptoMutex = 1;
  cc310_power++;
  uint8_t any = 0;
  for (size_t i = 0; i < pub_key_len; i++) any |= pub_key[i];
  if (any == 0) return 0x00F02320;   // still powered, still locked
  cc310_power--;
  sasiAsymCryptoMutex = 0;
  return sig[0] == 0x5A ? CRYS_OK : 0x00F02320;
}

#include "../../src/Identity.cpp"

class IdentityVerify : public ::testing::Test {
protected:
  uint8_t key[PUB_KEY_SIZE], sig[SIGNATURE_SIZE], msg[40];
  void SetUp() override {
    cc310_power = cc310_calls = 0;
    sasiAsymCryptoMutex = 0;
    memset(key, 0, sizeof(key));
    memset(sig, 0, sizeof(sig));
    memset(msg, 0x11, sizeof(msg));
  }
  bool verify() { return mesh::Identity(key).verify(sig, msg, sizeof(msg)); }
};

TEST_F(IdentityVerify, AllZeroKeyLeavesTheCryptoCellOff) {
  EXPECT_FALSE(verify());
  EXPECT_EQ(cc310_power, 0);
  EXPECT_EQ(sasiAsymCryptoMutex, 0u);
}

// The library tests all 32 bytes, so must we: any other key, however odd, still
// goes to the hardware.
TEST_F(IdentityVerify, OnlyTheAllZeroKeyIsRefused) {
  for (int i = 0; i < PUB_KEY_SIZE; i++) {
    for (int bit : { 0x01, 0x80 }) {
      SetUp();
      key[i] = bit;
      sig[0] = 0x5A;
      EXPECT_TRUE(verify()) << i;
      sig[0] = 0;
      EXPECT_FALSE(verify()) << i;
      EXPECT_EQ(cc310_calls, 2) << i;
      EXPECT_EQ(cc310_power, 0) << i;
    }
  }
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
