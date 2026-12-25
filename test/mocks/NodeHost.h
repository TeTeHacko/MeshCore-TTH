#pragma once

// Host stand-ins that let a whole node role (examples/*/MyMesh.cpp,
// SensorMesh.cpp) compile and run natively: the board, the radio, the clock,
// Serial and the bits of the nRF52 core the role code touches. Include it
// FIRST in the test, before the role's .cpp.
//
// The upstream mocks in this directory stay as they are; what they lack for a
// whole role is added here.

#ifndef NRF52_PLATFORM
  #define NRF52_PLATFORM 1
#endif
#define NO_RETAINED_CLOCK 1

#include <Arduino.h>
#include <algorithm>
#include <cstdarg>
#include <cstdlib>
#include <cstring>

// --- Arduino / FreeRTOS -----------------------------------------------------
using std::max;
using std::min;
inline long min(long a, int b) { return a < b ? a : b; }   // Arduino's min() is a macro: mixed types are fine there
#ifndef PI
  #define PI 3.14159265358979323846
#endif
#ifndef constrain
  #define constrain(x, lo, hi) ((x) < (lo) ? (lo) : ((x) > (hi) ? (hi) : (x)))
#endif
#define POWER_RESETREAS_DOG_Msk 2
#define configTICK_RATE_HZ 1024
#define LORA_SF 8
#ifndef noInterrupts
  #define noInterrupts() ((void)0)
  #define interrupts() ((void)0)
#endif

inline uint32_t xTaskGetTickCount() { return (uint32_t)((uint64_t)g_mock_millis * configTICK_RATE_HZ / 1000); }
inline void randomSeed(unsigned long) {}
inline long random(long lo, long hi) { (void)hi; return lo; }   // no jitter: tests stay deterministic
inline long random(long hi) { return random(0L, hi); }

struct HostSerial : public Stream {
  using Print::print;
  size_t println() { return 0; }
  template <typename T> size_t println(T) { return 0; }
  size_t printf(const char*, ...) { return 0; }
};
inline HostSerial Serial;

inline char* ltoa(long v, char* buf, int base) {
  snprintf(buf, 12, base == 16 ? "%lx" : "%ld", v);
  return buf;
}

// --- CayenneLPP: the upstream mock has no setters ---------------------------
#define CayenneLPP CayenneLPPUpstreamMock
#include "CayenneLPP.h"
#undef CayenneLPP

#define LPP_TEMPERATURE 103
#define LPP_RELATIVE_HUMIDITY 104
#define LPP_BAROMETRIC_PRESSURE 115
#define LPP_VOLTAGE 116
#define LPP_CURRENT 117
#define LPP_ALTITUDE 121
#define LPP_POWER 128
// the rest of the types: `get`/`sensor` formatting in the real CommonCLI.cpp
#define LPP_DIGITAL_INPUT 0
#define LPP_DIGITAL_OUTPUT 1
#define LPP_ANALOG_INPUT 2
#define LPP_ANALOG_OUTPUT 3
#define LPP_GENERIC_SENSOR 100
#define LPP_LUMINOSITY 101
#define LPP_PRESENCE 102
#define LPP_ACCELEROMETER 113
#define LPP_FREQUENCY 118
#define LPP_PERCENTAGE 120
#define LPP_CONCENTRATION 125
#define LPP_DISTANCE 130
#define LPP_ENERGY 131
#define LPP_DIRECTION 132
#define LPP_UNIXTIME 133
#define LPP_GYROMETER 134
#define LPP_COLOUR 135
#define LPP_GPS 136
#define LPP_SWITCH 142
#define LPP_GPS_SIZE 9

// --- chip registers `get chip` reads ----------------------------------------
struct HostFicr { struct { uint32_t PART, VARIANT; } INFO; };
struct HostUicr { uint32_t APPROTECT; };
inline HostFicr host_ficr = {{0x52840, 0x41414630}};
inline HostUicr host_uicr = {0xFFFFFFFF};
#define NRF_FICR (&host_ficr)
#define NRF_UICR (&host_uicr)

class CayenneLPP {
  uint8_t _buf[1] = {0};
public:
  explicit CayenneLPP(size_t) {}
  void reset() {}
  uint8_t* getBuffer() { return _buf; }
  uint16_t getSize() const { return 0; }
  uint8_t addVoltage(uint8_t, float) { return 1; }
  uint8_t addTemperature(uint8_t, float) { return 1; }
};
