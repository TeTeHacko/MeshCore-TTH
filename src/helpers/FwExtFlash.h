// CUSTOM (TeTeHacko): the external NOR flash of the XIAO nRF52840 (all variants),
// SenseCAP Solar and Wio Tracker L1 -- P25Q16H, 2 MB, the same six pins on all three
// (their variant.h, PIN_QSPI_*) -- behind the fwr_ext_*() calls of FwRollback.h.
//
// Plain one-bit SPI in software on purpose: no SDK driver, no DMA and no QSPI
// peripheral anyone could leave running, and small enough for the bootloader, which
// carries a byte-identical copy of this file. ~120 instructions per byte.
// Include it in exactly one source file, after the nRF register definitions.
#pragma once
#include "FwRollback.h"

#ifndef FWX_SCK // all on port 0
#define FWX_SCK 21
#define FWX_CS  25
#define FWX_IO0 20 // MOSI
#define FWX_IO1 24 // MISO
#define FWX_IO2 22 // /WP: high
#define FWX_IO3 23 // /HOLD: high
#endif

static void fwx_out(uint32_t pin) {
  NRF_P0->OUTSET = 1u << pin;
  NRF_P0->PIN_CNF[pin] = (GPIO_PIN_CNF_DIR_Output << GPIO_PIN_CNF_DIR_Pos) |
                         (GPIO_PIN_CNF_INPUT_Disconnect << GPIO_PIN_CNF_INPUT_Pos);
}

static uint8_t fwx_byte(uint8_t out) {
  uint8_t in = 0;
  for (int bit = 7; bit >= 0; bit--) {
    if (out >> bit & 1)
      NRF_P0->OUTSET = 1u << FWX_IO0;
    else
      NRF_P0->OUTCLR = 1u << FWX_IO0;
    NRF_P0->OUTSET = 1u << FWX_SCK;
    in = (uint8_t)(in << 1 | (NRF_P0->IN >> FWX_IO1 & 1));
    NRF_P0->OUTCLR = 1u << FWX_SCK;
  }
  return in;
}

static void fwx_begin(uint8_t cmd) {
  NRF_P0->OUTCLR = 1u << FWX_CS;
  fwx_byte(cmd);
}

static void fwx_end(void) {
  NRF_P0->OUTSET = 1u << FWX_CS;
}

static void fwx_addr(uint8_t cmd, uint32_t addr) {
  fwx_begin(cmd);
  fwx_byte((uint8_t)(addr >> 16));
  fwx_byte((uint8_t)(addr >> 8));
  fwx_byte((uint8_t)addr);
}

static void fwx_cmd(uint8_t cmd) {
  fwx_begin(cmd);
  fwx_end();
}

static bool fwx_ready(void) {
  // at least 16 bits per poll: > 0.3 s, a sector erase takes 8 ms
  for (uint32_t i = 0; i < 100000; i++) {
    fwx_begin(0x05); // read status
    uint8_t s = fwx_byte(0);
    fwx_end();
    if (!(s & 1)) return true;
  }
  return false;
}

// Wakes the chip and asks who it is. A missing one reads all zeros or all ones.
bool fwr_ext_open(void) {
  fwx_out(FWX_CS);
  fwx_out(FWX_IO0);
  fwx_out(FWX_IO2);
  fwx_out(FWX_IO3);
  fwx_out(FWX_SCK);
  NRF_P0->OUTCLR = 1u << FWX_SCK;
  NRF_P0->PIN_CNF[FWX_IO1] = (GPIO_PIN_CNF_INPUT_Connect << GPIO_PIN_CNF_INPUT_Pos) |
                             (GPIO_PIN_CNF_PULL_Pullup << GPIO_PIN_CNF_PULL_Pos);
  fwx_cmd(0xAB); // release from deep power-down
  for (volatile uint32_t i = 0; i < 2000; i++) {
  } // > 60 us
  fwx_begin(0x9F); // JEDEC id
  uint8_t maker = fwx_byte(0);
  fwx_byte(0);
  uint8_t capacity = fwx_byte(0); // 2^n bytes
  fwx_end();
  return maker != 0x00 && maker != 0xFF && capacity >= 0x15 && capacity <= 0x18 && fwx_ready();
}

// Deep power-down (~1 uA) and the pins as after a reset, except CS: it stays high,
// as initVariant() leaves it.
void fwr_ext_close(void) {
  static const uint8_t idle[] = { FWX_SCK, FWX_IO0, FWX_IO1, FWX_IO2, FWX_IO3 };
  fwx_cmd(0xB9);
  for (uint32_t i = 0; i < sizeof(idle); i++)
    NRF_P0->PIN_CNF[idle[i]] = GPIO_PIN_CNF_INPUT_Disconnect << GPIO_PIN_CNF_INPUT_Pos;
}

void fwr_ext_read(uint32_t addr, uint8_t *dst, uint32_t len) {
  fwx_addr(0x03, addr);
  while (len--)
    *dst++ = fwx_byte(0);
  fwx_end();
}

bool fwr_ext_erase(uint32_t addr) {
  fwx_cmd(0x06); // write enable
  fwx_addr(0x20, addr);
  fwx_end();
  return fwx_ready();
}

bool fwr_ext_write(uint32_t addr, const uint8_t *src, uint32_t len) {
  while (len) {
    uint32_t n = 256 - (addr & 255); // one page program does not cross a 256 B page
    if (n > len) n = len;
    fwx_cmd(0x06);
    fwx_addr(0x02, addr);
    for (uint32_t i = 0; i < n; i++)
      fwx_byte(src[i]);
    fwx_end();
    if (!fwx_ready()) return false;
    addr += n;
    src += n;
    len -= n;
  }
  return true;
}
