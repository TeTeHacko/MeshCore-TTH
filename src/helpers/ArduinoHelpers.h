#pragma once

#include <Mesh.h>
#include <Arduino.h>

// Ported from upstream PR #3595 (still open there), fixes #3565.
/**
 * Monotonic elapsed-time accumulator that is wrap-safe on every platform.
 *
 * On the Adafruit nRF52 core, millis() is tick2ms(xTaskGetTickCount()): a 32-bit
 * FreeRTOS tick counter at configTICK_RATE_HZ (1024 Hz) scaled by 1000/1024. So
 * millis() wraps at 2^32 * 1000 / 1024 = 4,194,304,000 ms (48.544 days), NOT at
 * 2^32 ms. A uint32 subtraction across that wrap yields a phantom
 * 2^32 - 4,194,304,000 = 100,663,296 ms (27 h 57 m 43 s) of elapsed time.
 * Measuring in raw ticks, which really do wrap at 2^32, is exact.
 */
class MonotonicMillis {
  uint64_t _total;   // ticks on nRF52, milliseconds elsewhere
#if defined(NRF52_PLATFORM)
  uint32_t _prev;
#else
  unsigned long _prev;
#endif
public:
  MonotonicMillis() { reset(); }

  void reset() {
    _total = 0;
#if defined(NRF52_PLATFORM)
    _prev = xTaskGetTickCount();
#else
    _prev = millis();
#endif
  }

  void update() {
#if defined(NRF52_PLATFORM)
    uint32_t now = xTaskGetTickCount();
#else
    uint32_t now = millis();
#endif
    _total += (uint32_t)(now - _prev);   // both counters wrap at exactly 2^32
    _prev = now;
  }

  uint64_t getMillis() const {
#if defined(NRF52_PLATFORM)
    return (_total * 1000) / configTICK_RATE_HZ;
#else
    return _total;
#endif
  }
};

#if defined(NRF52_PLATFORM) && !defined(NO_RETAINED_CLOCK)
// CUSTOM (TeTeHacko): the wall clock survives a warm reset (`reboot`, `dfu`,
// watchdog, reset pin) in RAM the startup code does not touch. NRF52Board.cpp
// holds the record in .noinit -- placed by the linker after .bss, NOT at the top
// of RAM: the Adafruit bootloader runs before every boot with its stack starting
// at 0x20040000, and an earlier fixed record at 0x2003FFE0 came back overwritten
// (7. 8. 2026). Approach from weebl2000/meshcore 9a561fd7.
#define RETAINED_CLOCK_NOINIT 1
extern "C" {
  extern uint32_t g_retained_clock[3];        // magic, time, ~time
  extern uint8_t g_retained_clock_status;     // RetainedClockStatus, for the boot printout
  uint32_t readResetReason(void);             // latched by the core's init()
}
#define RETAINED_CLOCK_MAGIC 0xC10CB0DE
enum RetainedClockStatus { RC_NOT_YET, RC_EMPTY, RC_POWER_ON, RC_NOT_NEWER, RC_RESTORED };
#endif

class VolatileRTCClock : public mesh::RTCClock {
  uint32_t base_time;
  MonotonicMillis elapsed;
#ifdef RETAINED_CLOCK_NOINIT
  bool restore_pending = true;
  uint32_t last_saved = 0;

  static void save(uint32_t t) {
    g_retained_clock[1] = t;
    g_retained_clock[2] = ~t;
    g_retained_clock[0] = RETAINED_CLOCK_MAGIC;   // magic last: a reset mid-write leaves it invalid
  }
  // Not in the constructor: static constructors run before the core's init()
  // latches RESETREAS, so the reset reason would still read 0 there.
  void restoreOnce() {
    if (!restore_pending) return;
    restore_pending = false;
    uint32_t t = g_retained_clock[1];
    bool valid = g_retained_clock[0] == RETAINED_CLOCK_MAGIC && g_retained_clock[2] == ~t;
    if (!valid) { g_retained_clock_status = RC_EMPTY; return; }
    // No reset bit = power-on/brownout: RAM may still hold the record through a
    // short outage, but it is stale by however long the power was gone.
    if (readResetReason() == 0) { g_retained_clock_status = RC_POWER_ON; return; }
    if (t <= base_time + elapsed.getMillis() / 1000) { g_retained_clock_status = RC_NOT_NEWER; return; }
    base_time = t; elapsed.reset();
    g_retained_clock_status = RC_RESTORED;
  }
#endif
public:
  // FIRMWARE_BUILD_EPOCH = compile time when the build is stamped, else upstream's
  // 15 May 2024 literal. See the define in MeshCore.h for why this matters.
  VolatileRTCClock() { base_time = FIRMWARE_BUILD_EPOCH; }
  uint32_t getCurrentTime() override {
#ifdef RETAINED_CLOCK_NOINIT
    restoreOnce();
#endif
    return base_time + elapsed.getMillis() / 1000;
  }
  void setCurrentTime(uint32_t time) override {
    base_time = time; elapsed.reset();
#ifdef RETAINED_CLOCK_NOINIT
    restore_pending = false;   // an explicit set wins over whatever was retained
    save(time); last_saved = time;
#endif
  }

  void tick() override {
    elapsed.update();
#ifdef RETAINED_CLOCK_NOINIT
    restoreOnce();
    uint32_t t = base_time + elapsed.getMillis() / 1000;
    if (t != last_saved) { save(t); last_saved = t; }
#endif
  }
};

class ArduinoMillis : public mesh::MillisecondClock {
public:
  unsigned long getMillis() override { return millis(); }
};

class StdRNG : public mesh::RNG {
public:
  void begin(long seed) { randomSeed(seed); }
  void random(uint8_t* dest, size_t sz) override {
    for (int i = 0; i < sz; i++) {
      dest[i] = (::random(0, 256) & 0xFF);
    }
  }
};
