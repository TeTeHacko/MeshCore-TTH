#pragma once
#include <stddef.h>
#include <stdint.h>
// rweather/Crypto: only named by the software path of Identity::verify().
struct Ed25519 {
  static bool verify(const uint8_t*, const uint8_t*, const void*, size_t) { return false; }
};
