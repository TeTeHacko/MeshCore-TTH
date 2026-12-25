#pragma once

#include_next <Arduino.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>

using std::max;
using std::min;

#define constrain(v, lo, hi) ((v) < (lo) ? (lo) : ((v) > (hi) ? (hi) : (v)))

inline void randomSeed(long) { }
inline long random(long lo, long) { return lo; }
inline char* ltoa(long v, char* buf, int) {
  sprintf(buf, "%ld", v);
  return buf;
}
