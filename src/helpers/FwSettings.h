// CUSTOM (TeTeHacko): order of the bootloader settings rewrite in `fw apply`.
#pragma once
#include <stdint.h>

// Writes the erased settings page with word 0 (bank_0 + CRC) LAST. Until then
// bank_0 reads 0xFFFF and the bootloader starts the application, which is still
// untouched. Written first, a power cut left bank_0 valid with bank_0_size
// still 0xFFFFFFFF: the bootloader ran its CRC over 4 GB into a HardFault that
// only SWD clears.
// Always inlined, so the RAM-resident callers make no call into flash.
// test/test_fwsettings cuts after every word.
template <typename Write> __attribute__((always_inline)) static inline void
fwu_write_settings(Write write, uint32_t addr, const uint8_t *page, uint32_t len) {
  write(addr + 4, page + 4, len - 4);
  write(addr, page, 4);
}
