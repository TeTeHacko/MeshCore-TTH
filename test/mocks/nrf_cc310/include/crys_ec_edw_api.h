#pragma once
#include <stddef.h>
#include <stdint.h>
typedef uint32_t CRYSError_t;
typedef uint32_t CRYS_ECEDW_TempBuff_t[8];
#define CRYS_OK 0
#define CRYS_ECEDW_MOD_SIZE_IN_BYTES 32
#define CRYS_ECEDW_SIGNATURE_BYTES 64
extern "C" CRYSError_t CRYS_ECEDW_Verify(uint8_t* sig, size_t sig_len, uint8_t* pub_key, size_t pub_key_len,
                                         uint8_t* msg, size_t msg_len, CRYS_ECEDW_TempBuff_t* tmp);
