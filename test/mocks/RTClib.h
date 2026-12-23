#pragma once

#include <cstdint>

// Only what the node roles print in logs; the value is not under test.
class DateTime {
public:
  explicit DateTime(uint32_t = 0) {}
  int year() const { return 2026; }
  int month() const { return 1; }
  int day() const { return 1; }
  int hour() const { return 0; }
  int minute() const { return 0; }
  int second() const { return 0; }
  uint32_t unixtime() const { return 0; }
};
