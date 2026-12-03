#pragma once

// CUSTOM (TeTeHacko): `filter flow` -- ONE table of forward-deny rules that
// replaces `filter hash` (kind c) and `filter path` (kind p) and adds the
// other ways one node can crowd a mesh out (tth #41, epic #45). Header-only and
// free of mesh/Arduino types so the table, the matching, the expiry and the
// rule CRC all run in the native tests; the glue (prefs, CLI, hook in
// allowPacketForward) lives in examples/simple_repeater/ChannelFilter.h.
//
// KINDS (FLOOD packets only; matched on what is in the clear)
//   c  channel byte        GRP_TXT / GRP_DATA payload[0]                  1 B
//   r  dest src [+hop]     REQ / RESPONSE / TXT_MSG / PATH payload[0..1]  2 B or 4 B
//   r  src +hop            same payload types, payload[1] only, ANY dest  3 B
//   n  dest [+hop]         ANON_REQ payload[0] (login flood)              1 B or 3 B
//   a  pubkey prefix       ADVERT payload[0..]                            4..8 B
//   p  relay in the path   any hop of path[]                              2..4 B
// "+hop" = the FIRST hop of the path, 2 bytes. The 3 B form of `r` is src(1) +
// hop(2): one requester asking many destinations through the same first relay
// takes ONE entry instead of one per destination. 0-hop packets and packets with
// 1-byte hops never match a rule that has it (a 1-byte hash collides with most
// of the mesh). Kind p ignores 1-byte hops entirely, for the same reason.
//
// ENTRY: mode (block | throttle <s> | dry), flag `auto` (1 bit: set by an agent,
// as opposed to static = inventory/hand), optional expiry, RAM counters.
//   * Entries are kept SORTED by (kind, key) -- kind as its ASCII letter, key
//     bytewise, shorter key first on a common prefix. Max FLOW_MAX = 24. The
//     index in that array is the `slot_id`; it moves on add/del.
//   * EXPIRY (two clocks, whichever comes first): absolute unix `expires`
//     (honoured only while the node clock is >= FLOW_CLOCK_VALID_FROM) and the
//     `remain` seconds that were left when the rule was last persisted,
//     counted down from boot by uptime. A cold start without GPS/bridge has a
//     clock behind by the age of the build, so the absolute time alone would
//     extend a block. `remain` is written only on add/change.
//   * Expired entries are REMOVED (the `auto` CRC changes with them).
//   * RULES CRC: CRC-16/CCITT-FALSE over the canonical serialization of the
//     sorted entries of one set (auto | static): per entry
//       kind(1, ASCII) klen(1) key(klen) mode(1: 0 block, 1 throttle, 2 dry)
//       throttle_secs(2, BE; 0 unless throttle) expires(4, BE; 0 = none)
//     Counters, `remain` and the auto flag are NOT part of it. The reference
//     implementation and vectors: test/vectors/flow_rules_vectors.json.

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// The table code is only ever called from a handful of places; left to the
// optimizer it was inlined into each of them (+23 KB of flash on nRF52).
#if defined(__GNUC__)
  #define FLOW_NOINLINE __attribute__((noinline))
#else
  #define FLOW_NOINLINE
#endif

#define FLOW_MAX              24
#define FLOW_KEY_MAX          8
#define FLOW_REC_LEN          22                // packed record, see flowPack()
#define FLOW_TTL_MAX          2000000UL         // ~23 days; keeps the ms countdown wrap-safe
#define FLOW_CLOCK_VALID_FROM 1767225600UL      // 2026-01-01, same as MSG_AGE_CLOCK_VALID_FROM

#define FLOW_KIND_C 'c'
#define FLOW_KIND_R 'r'
#define FLOW_KIND_N 'n'
#define FLOW_KIND_A 'a'
#define FLOW_KIND_P 'p'

#define FLOW_BLOCK    0
#define FLOW_THROTTLE 1
#define FLOW_DRY      2

#define FLOW_FLAG_AUTO 0x01

// Packet classes the glue maps payload types onto.
#define FLOW_PKT_OTHER  0
#define FLOW_PKT_GROUP  1   // GRP_TXT, GRP_DATA
#define FLOW_PKT_ADDR   2   // REQ, RESPONSE, TXT_MSG, PATH (dest, src, MAC)
#define FLOW_PKT_ANON   3   // ANON_REQ (dest, pubkey, MAC)
#define FLOW_PKT_ADVERT 4   // ADVERT (pubkey ...)

struct FlowPkt {
  uint8_t cls;
  const uint8_t* payload;
  uint8_t payload_len;
  const uint8_t* path;    // hop_count hashes of hash_size bytes
  uint8_t hash_size;
  uint8_t hop_count;
};

struct FlowRule {
  uint8_t kind;
  uint8_t klen;
  uint8_t key[FLOW_KEY_MAX];
  uint8_t mode;
  uint8_t flags;
  uint16_t secs;      // throttle interval
  uint32_t expires;   // absolute unix, 0 = none
  uint32_t remain;    // seconds left when last persisted, 0 = none
};

struct FlowEntry {
  FlowRule r;
  uint32_t dropped, passed;   // RAM only
  uint32_t last_ms;           // throttle window
  uint32_t deadline_ms;       // uptime countdown of `remain`
  uint8_t armed;
  uint8_t has_deadline;
};

inline bool flowClockValid(uint32_t now_unix) { return now_unix >= FLOW_CLOCK_VALID_FROM; }

inline bool flowKeyLenOk(uint8_t kind, uint8_t klen) {
  switch (kind) {
    case FLOW_KIND_C: return klen == 1;
    case FLOW_KIND_R: return klen == 2 || klen == 3 || klen == 4;
    case FLOW_KIND_N: return klen == 1 || klen == 3;
    case FLOW_KIND_A: return klen >= 4 && klen <= FLOW_KEY_MAX;
    case FLOW_KIND_P: return klen >= 2 && klen <= 4;
  }
  return false;
}

inline FLOW_NOINLINE uint16_t flowCrc16(uint16_t crc, const uint8_t* d, size_t n) {   // CCITT-FALSE
  while (n--) {
    crc ^= (uint16_t)(*d++) << 8;
    for (int i = 0; i < 8; i++) crc = (crc & 0x8000) ? (uint16_t)((crc << 1) ^ 0x1021) : (uint16_t)(crc << 1);
  }
  return crc;
}

// Canonical bytes of one rule (see header). Returns the length.
inline FLOW_NOINLINE uint8_t flowCanonical(const FlowRule& r, uint8_t* out) {
  uint8_t n = 0;
  out[n++] = r.kind;
  out[n++] = r.klen;
  for (uint8_t i = 0; i < r.klen; i++) out[n++] = r.key[i];
  out[n++] = r.mode;
  uint16_t s = (r.mode == FLOW_THROTTLE) ? r.secs : 0;
  out[n++] = (uint8_t)(s >> 8);
  out[n++] = (uint8_t)s;
  out[n++] = (uint8_t)(r.expires >> 24);
  out[n++] = (uint8_t)(r.expires >> 16);
  out[n++] = (uint8_t)(r.expires >> 8);
  out[n++] = (uint8_t)r.expires;
  return n;
}

// Fixed-size record for prefs (one hex blob per entry, FLOW_REC_LEN bytes).
inline FLOW_NOINLINE void flowPack(const FlowRule& r, uint8_t* o) {
  memset(o, 0, FLOW_REC_LEN);
  o[0] = r.kind; o[1] = r.klen;
  memcpy(&o[2], r.key, FLOW_KEY_MAX);
  o[10] = r.mode; o[11] = r.flags;
  o[12] = (uint8_t)(r.secs >> 8); o[13] = (uint8_t)r.secs;
  for (int i = 0; i < 4; i++) { o[14 + i] = (uint8_t)(r.expires >> (24 - 8 * i)); o[18 + i] = (uint8_t)(r.remain >> (24 - 8 * i)); }
}

inline FLOW_NOINLINE bool flowUnpack(const uint8_t* o, FlowRule& r) {
  memset(&r, 0, sizeof(r));
  r.kind = o[0]; r.klen = o[1];
  if (!flowKeyLenOk(r.kind, r.klen)) return false;
  memcpy(r.key, &o[2], FLOW_KEY_MAX);
  for (uint8_t i = r.klen; i < FLOW_KEY_MAX; i++) r.key[i] = 0;
  r.mode = o[10]; r.flags = o[11];
  if (r.mode > FLOW_DRY) return false;
  r.secs = ((uint16_t)o[12] << 8) | o[13];
  if (r.mode == FLOW_THROTTLE && r.secs == 0) return false;
  for (int i = 0; i < 4; i++) { r.expires = (r.expires << 8) | o[14 + i]; r.remain = (r.remain << 8) | o[18 + i]; }
  if (r.remain > FLOW_TTL_MAX) r.remain = FLOW_TTL_MAX;
  return true;
}

// Does the packet's path carry a hop that matches the prefix `k` (2..4 bytes)?
// Compared on the shorter of hop width and prefix; 1-byte hops never match.
inline bool flowRelayInPath(const FlowPkt& p, const uint8_t* key, uint8_t klen) {
  if (p.hash_size < 2 || p.path == NULL) return false;
  uint8_t k = klen > p.hash_size ? p.hash_size : klen;
  for (uint8_t h = 0; h < p.hop_count; h++) {
    if (memcmp(&p.path[h * p.hash_size], key, k) == 0) return true;
  }
  return false;
}

inline FLOW_NOINLINE bool flowRuleMatches(const FlowRule& r, const FlowPkt& p) {
  switch (r.kind) {
    case FLOW_KIND_C:
      return p.cls == FLOW_PKT_GROUP && p.payload_len >= 1 && p.payload[0] == r.key[0];
    case FLOW_KIND_R:
      if (r.klen == 3) {   // src + first hop, any destination
        if (p.cls != FLOW_PKT_ADDR || p.payload_len < 2 || p.payload[1] != r.key[0]) return false;
        if (p.hash_size < 2 || p.hop_count < 1 || p.path == NULL) return false;
        return memcmp(p.path, &r.key[1], 2) == 0;
      }
      // fall through
    case FLOW_KIND_N: {
      uint8_t base = (r.kind == FLOW_KIND_R) ? 2 : 1;
      if (p.cls != (r.kind == FLOW_KIND_R ? FLOW_PKT_ADDR : FLOW_PKT_ANON) || p.payload_len < base) return false;
      if (memcmp(p.payload, r.key, base) != 0) return false;
      if (r.klen > base) {   // first hop, 2 bytes
        if (p.hash_size < 2 || p.hop_count < 1 || p.path == NULL) return false;
        return memcmp(p.path, &r.key[base], 2) == 0;
      }
      return true;
    }
    case FLOW_KIND_A:
      return p.cls == FLOW_PKT_ADVERT && p.payload_len >= r.klen && memcmp(p.payload, r.key, r.klen) == 0;
    case FLOW_KIND_P:
      return flowRelayInPath(p, r.key, r.klen);
  }
  return false;
}

// (kind, key) order: kind byte, then key bytewise, shorter first.
inline int flowKeyCmp(uint8_t ka, const uint8_t* a, uint8_t la, uint8_t kb, const uint8_t* b, uint8_t lb) {
  if (ka != kb) return ka < kb ? -1 : 1;
  uint8_t m = la < lb ? la : lb;
  int c = memcmp(a, b, m);
  if (c != 0) return c < 0 ? -1 : 1;
  if (la == lb) return 0;
  return la < lb ? -1 : 1;
}

enum FlowResult { FLOW_OK, FLOW_CHANGED, FLOW_SAME, FLOW_FULL, FLOW_BAD, FLOW_NOT_FOUND };

class FlowTable {
public:
  FlowEntry e[FLOW_MAX];
  uint8_t n = 0;

  void clearAll() { n = 0; memset(e, 0, sizeof(e)); }

  FLOW_NOINLINE int find(uint8_t kind, const uint8_t* key, uint8_t klen) const {
    for (uint8_t i = 0; i < n; i++) {
      if (flowKeyCmp(e[i].r.kind, e[i].r.key, e[i].r.klen, kind, key, klen) == 0) return i;
    }
    return -1;
  }

  // Insert in order, or update in place. Counters survive an update; the
  // throttle window and the expiry countdown restart.
  FLOW_NOINLINE FlowResult add(const FlowRule& r, uint32_t now_ms) {
    if (!flowKeyLenOk(r.kind, r.klen) || r.mode > FLOW_DRY) return FLOW_BAD;
    if (r.mode == FLOW_THROTTLE && r.secs == 0) return FLOW_BAD;
    FlowRule nr = r;
    if (nr.mode != FLOW_THROTTLE) nr.secs = 0;
    for (uint8_t i = nr.klen; i < FLOW_KEY_MAX; i++) nr.key[i] = 0;
    int at = find(nr.kind, nr.key, nr.klen);
    FlowResult res = FLOW_OK;
    if (at >= 0) {
      const FlowRule& o = e[at].r;
      if (o.mode == nr.mode && o.secs == nr.secs && o.flags == nr.flags && o.expires == nr.expires &&
          o.remain == nr.remain) {
        return FLOW_SAME;
      }
      res = FLOW_CHANGED;
    } else {
      if (n >= FLOW_MAX) return FLOW_FULL;
      at = 0;
      while (at < n && flowKeyCmp(e[at].r.kind, e[at].r.key, e[at].r.klen, nr.kind, nr.key, nr.klen) < 0) at++;
      memmove(&e[at + 1], &e[at], (size_t)(n - at) * sizeof(FlowEntry));
      memset(&e[at], 0, sizeof(FlowEntry));
      n++;
    }
    e[at].r = nr;
    e[at].armed = 0;
    e[at].has_deadline = nr.remain > 0;
    e[at].deadline_ms = now_ms + nr.remain * 1000u;
    return res;
  }

  FLOW_NOINLINE FlowResult del(uint8_t kind, const uint8_t* key, uint8_t klen) {
    int at = find(kind, key, klen);
    if (at < 0) return FLOW_NOT_FOUND;
    removeAt(at);
    return FLOW_OK;
  }

  // which: 0 = auto only, 1 = static only, 2 = all. Returns how many went.
  FLOW_NOINLINE int clear(int which) {
    int removed = 0;
    for (int i = n - 1; i >= 0; i--) {
      bool is_auto = (e[i].r.flags & FLOW_FLAG_AUTO) != 0;
      if (which == 2 || (which == 0) == is_auto) { removeAt(i); removed++; }
    }
    return removed;
  }

  // Seconds left on entry i (min of both clocks); false = no expiry.
  FLOW_NOINLINE bool remaining(int i, uint32_t now_ms, uint32_t now_unix, uint32_t* secs) const {
    bool have = false;
    uint32_t best = 0;
    const FlowEntry& x = e[i];
    if (x.r.expires != 0 && flowClockValid(now_unix)) {
      best = x.r.expires > now_unix ? x.r.expires - now_unix : 0;
      have = true;
    }
    if (x.has_deadline) {
      int32_t d = (int32_t)(x.deadline_ms - now_ms);
      uint32_t s = d > 0 ? (uint32_t)d / 1000u : 0;
      if (!have || s < best) best = s;
      have = true;
    }
    if (secs) *secs = best;
    return have;
  }

  // Drop entries whose time is up. Returns how many (a change of the auto CRC).
  FLOW_NOINLINE int expire(uint32_t now_ms, uint32_t now_unix) {
    int removed = 0;
    for (int i = n - 1; i >= 0; i--) {
      const FlowEntry& x = e[i];
      bool gone = false;
      if (x.r.expires != 0 && flowClockValid(now_unix) && now_unix >= x.r.expires) gone = true;
      if (x.has_deadline && (int32_t)(now_ms - x.deadline_ms) >= 0) gone = true;
      if (gone) { removeAt(i); removed++; }
    }
    return removed;
  }

  // Count + CRC of one set: is_auto selects auto or static entries.
  FLOW_NOINLINE uint16_t crc(bool is_auto, int* count) const {
    uint16_t c = 0xFFFF;
    int k = 0;
    uint8_t buf[3 + FLOW_KEY_MAX + 7];
    for (uint8_t i = 0; i < n; i++) {
      if (((e[i].r.flags & FLOW_FLAG_AUTO) != 0) != is_auto) continue;
      c = flowCrc16(c, buf, flowCanonical(e[i].r, buf));
      k++;
    }
    if (count) *count = k;
    return c;
  }

  // true = do not forward. Every matching rule counts; block / closed throttle
  // window drop (the first such rule is charged), dry only counts. A throttle
  // window is spent only when no other rule vetoes the packet. global_dry
  // (`filter dryrun`) keeps all counting but never drops.
  FLOW_NOINLINE bool verdict(const FlowPkt& p, uint32_t now_ms, bool global_dry) {
    int drop_at = -1;
    uint32_t matched = 0;
    for (uint8_t i = 0; i < n; i++) {
      if (!flowRuleMatches(e[i].r, p)) continue;
      matched |= (uint32_t)1u << i;
      if (e[i].r.mode == FLOW_DRY) { e[i].dropped++; continue; }
      if (drop_at < 0 && !windowOpen(i, now_ms)) drop_at = i;
    }
    if (drop_at >= 0) {
      e[drop_at].dropped++;
      return !global_dry;
    }
    for (uint8_t i = 0; i < n; i++) {
      if (!(matched & ((uint32_t)1u << i)) || e[i].r.mode != FLOW_THROTTLE) continue;
      e[i].armed = 1;
      e[i].last_ms = now_ms;
      e[i].passed++;
    }
    return false;
  }

  uint32_t totalDropped(uint8_t kind) const {
    uint32_t s = 0;
    for (uint8_t i = 0; i < n; i++) if (e[i].r.kind == kind) s += e[i].dropped;
    return s;
  }
  uint32_t totalPassed(uint8_t kind) const {
    uint32_t s = 0;
    for (uint8_t i = 0; i < n; i++) if (e[i].r.kind == kind) s += e[i].passed;
    return s;
  }

private:
  bool windowOpen(int i, uint32_t now_ms) const {
    const FlowRule& r = e[i].r;
    if (r.mode == FLOW_DRY) return true;
    if (r.mode == FLOW_BLOCK) return false;
    return !e[i].armed || (uint32_t)(now_ms - e[i].last_ms) >= (uint32_t)r.secs * 1000u;
  }
  void removeAt(int at) {
    memmove(&e[at], &e[at + 1], (size_t)(n - at - 1) * sizeof(FlowEntry));
    n--;
    memset(&e[n], 0, sizeof(FlowEntry));
  }
};

// ---------------------------------------------------------------------------
// Parsing: `<kind> <hex> [block|throttle <s>|dry] [auto] [ttl <s>|expires <unix>]`

struct FlowSpec {
  FlowRule r;
  bool has_ttl, has_expires;
  uint32_t ttl;   // seconds
};

// "a1b2" / "0xA1B2" -> bytes; returns count (0 = invalid, odd digits, > max).
inline FLOW_NOINLINE uint8_t flowParseHex(const char* s, size_t slen, uint8_t* out, uint8_t max) {
  if (slen >= 2 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) { s += 2; slen -= 2; }
  if (slen == 0 || slen % 2 != 0 || slen > 2u * max) return 0;
  for (size_t i = 0; i < slen; i++) {
    char c = s[i];
    uint8_t v;
    if (c >= '0' && c <= '9') v = c - '0';
    else if (c >= 'a' && c <= 'f') v = c - 'a' + 10;
    else if (c >= 'A' && c <= 'F') v = c - 'A' + 10;
    else return 0;
    if (i % 2 == 0) out[i / 2] = v << 4; else out[i / 2] |= v;
  }
  return (uint8_t)(slen / 2);
}

// Split the next blank-separated token off *p. Returns its length (0 = none).
inline size_t flowToken(const char** p, const char** tok) {
  while (**p == ' ') (*p)++;
  *tok = *p;
  while (**p != 0 && **p != ' ') (*p)++;
  return (size_t)(*p - *tok);
}

inline bool flowTokIs(const char* t, size_t n, const char* w) { return strlen(w) == n && memcmp(t, w, n) == 0; }

// Parses a decimal into *v; false on junk / overflow past `max`.
inline bool flowParseNum(const char* t, size_t n, uint32_t max, uint32_t* v) {
  if (n == 0 || n > 10) return false;
  uint64_t x = 0;
  for (size_t i = 0; i < n; i++) {
    if (t[i] < '0' || t[i] > '9') return false;
    x = x * 10 + (t[i] - '0');
  }
  if (x > max) return false;
  *v = (uint32_t)x;
  return true;
}

// Kind + key only (for `del`). Returns NULL on success, else an error text.
inline const char* flowParseKey(const char** p, uint8_t* kind, uint8_t* key, uint8_t* klen) {
  const char* t;
  size_t n = flowToken(p, &t);
  if (n != 1 || (t[0] != 'c' && t[0] != 'r' && t[0] != 'n' && t[0] != 'a' && t[0] != 'p')) {
    return "Err - kind c|r|n|a|p";
  }
  *kind = (uint8_t)t[0];
  n = flowToken(p, &t);
  *klen = flowParseHex(t, n, key, FLOW_KEY_MAX);
  if (*klen == 0 || !flowKeyLenOk(*kind, *klen)) {
    return "Err - key: c 1B, r 2|3|4B, n 1|3B, a 4-8B, p 2-4B (hex)";
  }
  return NULL;
}

inline const char* flowParseAdd(const char* args, FlowSpec* s) {
  memset(s, 0, sizeof(*s));
  const char* p = args;
  uint8_t kind, key[FLOW_KEY_MAX], klen;
  const char* err = flowParseKey(&p, &kind, key, &klen);
  if (err) return err;
  s->r.kind = kind; s->r.klen = klen;
  memcpy(s->r.key, key, klen);
  bool mode_set = false;
  const char* t;
  size_t n;
  while ((n = flowToken(&p, &t)) > 0) {
    uint32_t v;
    if (flowTokIs(t, n, "block") || flowTokIs(t, n, "dry") || flowTokIs(t, n, "throttle")) {
      if (mode_set) return "Err - one mode only";
      mode_set = true;
      if (flowTokIs(t, n, "block")) s->r.mode = FLOW_BLOCK;
      else if (flowTokIs(t, n, "dry")) s->r.mode = FLOW_DRY;
      else {
        n = flowToken(&p, &t);
        if (!flowParseNum(t, n, 65535, &v) || v == 0) return "Err - throttle <1..65535 s>";
        s->r.mode = FLOW_THROTTLE;
        s->r.secs = (uint16_t)v;
      }
    } else if (flowTokIs(t, n, "auto")) {
      s->r.flags |= FLOW_FLAG_AUTO;
    } else if (flowTokIs(t, n, "ttl")) {
      n = flowToken(&p, &t);
      if (s->has_ttl || s->has_expires || !flowParseNum(t, n, FLOW_TTL_MAX, &v) || v == 0) {
        return "Err - ttl <1..2000000 s>, not with expires";
      }
      s->has_ttl = true; s->ttl = v;
    } else if (flowTokIs(t, n, "expires")) {
      n = flowToken(&p, &t);
      if (s->has_ttl || s->has_expires || !flowParseNum(t, n, 0xFFFFFFFFu, &v) || v == 0) {
        return "Err - expires <unix>, not with ttl";
      }
      s->has_expires = true; s->r.expires = v;
    } else {
      return "Err - [block|throttle <s>|dry] [auto] [ttl <s>|expires <unix>]";
    }
  }
  return NULL;
}

// Turn ttl / expires into the stored pair (expires, remain). NULL = ok.
inline const char* flowResolveExpiry(FlowSpec* s, uint32_t now_unix) {
  bool valid = flowClockValid(now_unix);
  if (s->has_ttl) {
    s->r.remain = s->ttl;
    s->r.expires = valid ? now_unix + s->ttl : 0;
  } else if (s->has_expires) {
    if (valid) {
      if (s->r.expires <= now_unix) return "Err - already expired";
      uint32_t left = s->r.expires - now_unix;
      s->r.remain = left > FLOW_TTL_MAX ? FLOW_TTL_MAX : left;
    } else {
      s->r.remain = 0;   // no usable clock: only the absolute time can end it
    }
  }
  return NULL;
}

// ---------------------------------------------------------------------------
// Replies (RF CLI limit 150 B). Formats are documented in docs/tth-commands.md.

#define FLOW_REPLY_MAX 150
#define FLOW_PAGE_ENTRIES 4

inline int flowHex(char* d, int max, const uint8_t* b, uint8_t len) {
  int n = 0;
  for (uint8_t i = 0; i < len && n + 2 < max; i++) n += snprintf(&d[n], max - n, "%02X", b[i]);
  return n;
}

// `a=<count>:<crc>` of both sets, shared by add|del|clear replies and list pages.
inline FLOW_NOINLINE int flowSummary(const FlowTable& t, char* d, int max) {
  int ca, cs;
  uint16_t ra = t.crc(true, &ca), rs = t.crc(false, &cs);
  return snprintf(d, max, "n=%d a=%d:%04X s=%d:%04X", (int)t.n, ca, ra, cs, rs);
}

// One entry: `<kind><hex>,<mode>,<A|S>,<dropped>/<passed>,<left>`
//   mode B | T<secs> | D ; left = seconds to expiry or `-`.
// worst = true renders the longest the counters / expiry can get, for page packing.
inline FLOW_NOINLINE int flowEntryText(const FlowTable& t, int i, uint32_t now_ms, uint32_t now_unix, bool worst, char* d,
                         int max) {
  const FlowEntry& x = t.e[i];
  int n = 0;
  d[n++] = (char)x.r.kind;
  n += flowHex(&d[n], max - n, x.r.key, x.r.klen);
  if (x.r.mode == FLOW_BLOCK) n += snprintf(&d[n], max - n, ",B");
  else if (x.r.mode == FLOW_DRY) n += snprintf(&d[n], max - n, ",D");
  else n += snprintf(&d[n], max - n, ",T%u", (unsigned)x.r.secs);
  uint32_t dr = x.dropped > 99999 ? 99999 : x.dropped, pa = x.passed > 99999 ? 99999 : x.passed;
  if (worst) dr = pa = 99999;
  n += snprintf(&d[n], max - n, ",%c,%u/%u,", (x.r.flags & FLOW_FLAG_AUTO) ? 'A' : 'S', (unsigned)dr, (unsigned)pa);
  uint32_t left;
  bool has = t.remaining(i, now_ms, now_unix, &left);
  if (!has) n += snprintf(&d[n], max - n, "-");
  else n += snprintf(&d[n], max - n, "%lu", (unsigned long)(worst ? 9999999UL : left));
  return n;
}

// Entries [from, to) of page `page` (1-based). Packing depends only on the
// rules (worst-case counters), never on the counters, so `of` is stable.
inline FLOW_NOINLINE int flowPageCount(const FlowTable& t, uint32_t now_ms, uint32_t now_unix) {
  char b[48];
  int pages = 0, i = 0;
  while (i < t.n || pages == 0) {
    int used = 0, k = 0;
    while (i < t.n && k < FLOW_PAGE_ENTRIES) {
      int w = flowEntryText(t, i, now_ms, now_unix, true, b, sizeof(b)) + 1;
      if (k > 0 && used + w > 112) break;
      used += w; k++; i++;
    }
    pages++;
    if (t.n == 0) break;
  }
  return pages;
}

// Returns false if page is out of range.
inline FLOW_NOINLINE bool flowListPage(const FlowTable& t, int page, uint32_t now_ms, uint32_t now_unix, char* d, int max) {
  int pages = flowPageCount(t, now_ms, now_unix);
  if (page < 1 || page > pages) return false;
  char b[48];
  int pg = 1, i = 0, from = 0, to = 0;
  while (pg <= page) {
    from = i;
    int used = 0, k = 0;
    while (i < t.n && k < FLOW_PAGE_ENTRIES) {
      int w = flowEntryText(t, i, now_ms, now_unix, true, b, sizeof(b)) + 1;
      if (k > 0 && used + w > 112) break;
      used += w; k++; i++;
    }
    to = i;
    pg++;
  }
  int len = snprintf(d, max, "flow %d/%d ", page, pages);
  len += flowSummary(t, &d[len], max - len);
  for (int j = from; j < to && len + 1 < max; j++) {
    d[len++] = ' ';
    len += flowEntryText(t, j, now_ms, now_unix, false, &d[len], max - len);
  }
  return true;
}
