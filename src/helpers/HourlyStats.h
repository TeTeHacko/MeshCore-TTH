#pragma once

// CUSTOM (TeTeHacko): per-hour totals of a repeater's radio counters over the
// last 24 hours, for `stats-hourly`. The counters themselves (Dispatcher,
// radio driver, mesh tables) only ever grow since boot, so "did this node stop
// hearing or sending, and when" needed someone polling them -- a mast without
// an exporter, or a node someone reaches only as admin over the mesh, had no
// answer. Here the node keeps the history itself: one bucket per UTC hour,
// fed once a minute with the cumulative counters, which it turns into deltas.
//
// Plain C++ without Arduino, so the native tests can drive it. The Store is
// meant to live in RAM the startup code does not touch (.noinit on nRF52, see
// MyMesh.cpp), so the history survives a warm reset (`reboot`, watchdog,
// fault) -- exactly when it is wanted. A magic plus checksum rejects garbage
// after a power cut or a firmware with a different layout.

#include <stdint.h>
#include <stdio.h>
#include <string.h>

namespace hourly {

enum Field : uint8_t { RX, TX, RXERR, TXFAIL, TXTO, DUP, TXAIR, RXAIR, NUM_FIELDS };

// CLI names, in Field order. Airtime fields are kept in ms, printed in seconds.
static const char* const FIELD_NAMES[NUM_FIELDS] = {"rx", "tx", "rxerr", "txfail", "txto", "dup", "txair", "rxair"};

static const int HOURS = 24;
static const uint32_t MAGIC = 0x48535431;            // "HST1" -- change with any layout change
static const uint32_t CLOCK_FLOOR = 1735689600;      // 2025-01-01: earlier = the clock was never set

struct Counters {
  uint32_t v[NUM_FIELDS];   // cumulative since boot (airtime in ms)
};

struct Bucket {
  uint32_t hour;            // epoch / 3600, 0 = empty
  uint32_t v[NUM_FIELDS];
};

struct Store {
  uint32_t magic;
  uint32_t check;           // FNV-1a over head and buckets
  uint32_t head;            // index of the newest bucket
  Bucket b[HOURS];
};

// Field name -> index, or -1.
inline int fieldIndex(const char* name) {
  for (int i = 0; i < NUM_FIELDS; i++) {
    if (strcmp(name, FIELD_NAMES[i]) == 0) return i;
  }
  return -1;
}

// epoch -> UTC day, month, hour (H. Hinnant's civil_from_days), no libc time.
inline void utcDayMonthHour(uint32_t epoch, int* day, int* month, int* hour) {
  *hour = (int)((epoch / 3600) % 24);
  int32_t z = (int32_t)(epoch / 86400) + 719468;
  int32_t era = z / 146097;
  uint32_t doe = (uint32_t)(z - era * 146097);
  uint32_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
  uint32_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
  uint32_t mp = (5 * doy + 2) / 153;
  *day = (int)(doy - (153 * mp + 2) / 5 + 1);
  *month = (int)(mp < 10 ? mp + 3 : mp - 9);
}

class HourlyStats {
  Store* _s = nullptr;
  Counters _last;
  bool _have_last = false;

  uint32_t checksum() const {
    uint32_t h = 2166136261u;
    const uint8_t* p = (const uint8_t*)&_s->head;
    size_t n = sizeof(_s->head) + sizeof(_s->b);
    for (size_t i = 0; i < n; i++) {
      h ^= p[i];
      h *= 16777619u;
    }
    return h;
  }
  void seal() { _s->check = checksum(); }

  const Bucket* find(uint32_t hour) const {
    if (hour == 0) return nullptr;   // 0 marks an empty bucket
    for (int i = 0; i < HOURS; i++) {
      if (_s->b[i].hour == hour) return &_s->b[i];
    }
    return nullptr;
  }

public:
  // Adopts the store if it holds a valid history (a warm reset), else clears it.
  // Returns true when the history survived.
  bool begin(Store* store) {
    _s = store;
    _have_last = false;
    if (_s->magic == MAGIC && _s->head < HOURS && _s->check == checksum()) return true;
    reset();
    return false;
  }

  void reset() {
    memset(_s, 0, sizeof(*_s));
    _s->magic = MAGIC;
    seal();
  }

  // Feed the cumulative counters. The first call after boot counts everything
  // since boot; a counter that went down (`clear stats`) restarts from zero.
  // While the clock is unset nothing is booked, so the counts land in the first
  // real hour instead of under a date from 2024.
  void update(uint32_t epoch, const Counters& now) {
    if (epoch < CLOCK_FLOOR) return;
    uint32_t h = epoch / 3600;
    Bucket* cur = &_s->b[_s->head];
    if (cur->hour == 0) {
      cur->hour = h;
    } else if (h > cur->hour) {
      _s->head = (_s->head + 1) % HOURS;
      cur = &_s->b[_s->head];
      memset(cur, 0, sizeof(*cur));
      cur->hour = h;
    }
    // h < cur->hour: the clock went back -- keep adding to the newest bucket
    for (int i = 0; i < NUM_FIELDS; i++) {
      uint32_t base = _have_last ? _last.v[i] : 0;
      cur->v[i] += (now.v[i] >= base) ? now.v[i] - base : now.v[i];
    }
    _last = now;
    _have_last = true;
    seal();
  }

  // One field, newest hour first:   "rx 15/12 17h: 123,456,-,..."
  // All fields (field < 0):         "UTC 15/12 17h, newest first" + "rx: ..." per field
  // "-" = no data for that hour (node off, or clock not yet set). Values stop
  // where the reply runs out of room, never mid-number. `now` picks the newest
  // hour shown; with the clock unset the newest bucket's hour is used.
  int format(char* out, int max_len, int field, uint32_t now) const {
    uint32_t top = (now >= CLOCK_FLOOR) ? now / 3600 : _s->b[_s->head].hour;
    if (top == 0) {   // clock never set and nothing booked yet
      return snprintf(out, max_len, "no data yet: the clock is not set");
    }
    int day, month, hr;
    utcDayMonthHour(top * 3600, &day, &month, &hr);
    int n = 0;
    int first = field < 0 ? 0 : field;
    int last = field < 0 ? NUM_FIELDS - 1 : field;
    if (field < 0) {
      n = snprintf(out, max_len, "UTC %d/%d %dh, newest first", day, month, hr);
      if (n >= max_len) n = max_len - 1;
    }
    for (int f = first; f <= last && n < max_len - 1; f++) {
      char head[32];
      int hl = (field < 0) ? snprintf(head, sizeof(head), "\n%s:", FIELD_NAMES[f])
                           : snprintf(head, sizeof(head), "%s %d/%d %dh:", FIELD_NAMES[f], day, month, hr);
      if (n + hl >= max_len) break;
      memcpy(out + n, head, hl);
      n += hl;
      for (int k = 0; k < HOURS; k++) {
        char num[16];
        const Bucket* b = (top >= (uint32_t)k) ? find(top - k) : nullptr;
        int nl;
        if (!b) {
          nl = snprintf(num, sizeof(num), "%s-", k ? "," : " ");
        } else {
          uint32_t v = b->v[f];
          if (f == TXAIR || f == RXAIR) v = (v + 500) / 1000;
          nl = snprintf(num, sizeof(num), "%s%lu", k ? "," : " ", (unsigned long)v);
        }
        if (n + nl >= max_len) break;
        memcpy(out + n, num, nl);
        n += nl;
      }
    }
    out[n] = 0;
    return n;
  }
};

}  // namespace hourly
