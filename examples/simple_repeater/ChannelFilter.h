#pragma once

// CUSTOM (TeTeHacko): channel-message deny list -- not part of upstream
// simple_repeater. Included at the bottom of MyMesh.cpp, after ChannelCommon.h.
//
// WHAT THIS IS (and is not)
//
// A repeater that knows a channel's PSK (FILTER_CHANNEL_PSKS, see
// ChannelCommon.h) decrypts each GRP_TXT on it and refuses to FORWARD messages
// whose "<sender>: " prefix is on a runtime deny list. Born 5. 9. 2026, when a
// runaway AI bot looped an 11-part Gemini quota dump onto #meshcore for hours
// and every repeater dutifully re-aired it.
//
//   * The sender name is just text inside the encrypted payload -- GRP_TXT
//     carries NO identity (only adverts do). Anyone can rename around this.
//     It is containment of a runaway/rude node, not security. (For the
//     content-neutral automatic layer, see FairnessLimiter.h.)
//   * Only forwarding by THIS node is affected. Reception, rxlog/pktfeed
//     capture (CoreScope feed) and the rest of the mesh are untouched.
//   * DIRECT-routed packets are not seen here (their forward is decided before
//     any decrypt, Mesh.cpp:94) -- channel messages flood, so in practice this
//     covers them.
//   * Upstream would not take this (privacy/no-censorship principles, see
//     issue #169 discussion) -- fork-only, do not upstream.
//
// The deny list lives in _prefs.filter_deny (comma-separated exact names,
// case-insensitive) so the stock savePrefs()/loadPrefs() machinery persists
// it, and it is editable at runtime over RF admin: an incident response is
// `filter add <name>`, not a mast reflash.

#ifdef FILTER_CHANNEL_PSKS

bool MyMesh::filterDenied(const char* sender) const {
  if (_prefs.filter_deny[0] == 0) return false;
  return chan_list_has(_prefs.filter_deny, sender);
}

// `filter` / `filter list` -- show state; `filter add|del <name>` -- edit;
// `filter clear` -- empty the list. Names may contain spaces (everything after
// the subcommand is the name); commas are the storage separator so they are
// rejected. Matching is exact and case-insensitive (chan_list_has).
bool MyMesh::filterHandleCommand(const char* command, char* reply, int reply_max) {
  if (memcmp(command, "filter", 6) != 0 || (command[6] != 0 && command[6] != ' ')) return false;

  if (memcmp(&command[6], " add ", 5) == 0) {
    const char* name = &command[11];
    int rc = chan_list_add(_prefs.filter_deny, sizeof(_prefs.filter_deny), name, strlen(name));
    if (rc == CHAN_LIST_OK) {
      savePrefs();
      snprintf(reply, reply_max, "OK - deny: %s", _prefs.filter_deny);
    } else if (rc == CHAN_LIST_DUP) {
      strcpy(reply, "Err - already listed");
    } else if (rc == CHAN_LIST_FULL) {
      strcpy(reply, "Err - list full");
    } else {
      strcpy(reply, "Err - bad name (empty, too long, or contains ',')");
    }
    return true;
  }

  if (memcmp(&command[6], " del ", 5) == 0) {
    if (chan_list_del(_prefs.filter_deny, &command[11])) {
      savePrefs();
      strcpy(reply, "OK");
    } else {
      strcpy(reply, "Err - not listed");
    }
    return true;
  }

  if (strcmp(&command[6], " clear") == 0) {
    _prefs.filter_deny[0] = 0;
    savePrefs();
    strcpy(reply, "OK - deny list cleared");
    return true;
  }

  if (command[6] == 0 || strcmp(&command[6], " list") == 0) {
    snprintf(reply, reply_max, "filter: %d chan, dropped %u, deny: %s",
             (int)num_known_channels, filter_dropped,
             _prefs.filter_deny[0] ? _prefs.filter_deny : "(nikdo)");
    return true;
  }

  strcpy(reply, "Err - filter [add|del <name>|list|clear|flow|hash|path|age|dryrun]");
  return true;
}

#endif   // FILTER_CHANNEL_PSKS

// ---------------------------------------------------------------------------
// Keyless deny-forward -- `filter flow` (tth #41, epic #45), independent of
// channel keys. ONE table of rules (FlowRules.h: kinds, matching, ordering,
// expiry, CRC, reply formats) replaces the former `filter hash` (14. 10. 2026,
// one private chat+bot = 43 % of CZ airtime) and `filter path` (tth #4); both
// stay as aliases onto kind c / kind p.
//
//   * Content-neutral and coarse: a channel byte also hits every OTHER channel
//     whose key hashes to it; a 2-byte hop collides rarely, a 1-byte never
//     matches. Check the analyzer before denying.
//   * Only forwarding by THIS node, only FLOOD: reception and rxlog/pktfeed
//     capture happen before routeRecvPacket(), so the evidence trail is intact.
//   * Persisted in prefs (f_fl0..f_fl15, one packed record each). The expiry
//     countdown is written only on add/change -- no periodic savePrefs() on a
//     solar node.
//   * `filter dryrun on` keeps every verdict count-only.

static_assert(sizeof(NodePrefs::flow_rec) == (size_t)FLOW_MAX * FLOW_REC_LEN, "flow_rec shape");

bool MyMesh::filterFlowDenied(const mesh::Packet* packet) {
  if (flow_table.n == 0 || !packet->isRouteFlood()) return false;
  uint8_t type = packet->getPayloadType();
  if (type == PAYLOAD_TYPE_TRACE) return false;   // its path field carries SNRs, not hops
  FlowPkt p;
  p.cls = FLOW_PKT_OTHER;
  switch (type) {
    case PAYLOAD_TYPE_GRP_TXT:
    case PAYLOAD_TYPE_GRP_DATA: p.cls = FLOW_PKT_GROUP; break;
    case PAYLOAD_TYPE_REQ:
    case PAYLOAD_TYPE_RESPONSE:
    case PAYLOAD_TYPE_TXT_MSG:
    case PAYLOAD_TYPE_PATH: p.cls = FLOW_PKT_ADDR; break;
    case PAYLOAD_TYPE_ANON_REQ: p.cls = FLOW_PKT_ANON; break;
    case PAYLOAD_TYPE_ADVERT: p.cls = FLOW_PKT_ADVERT; break;
  }
  p.payload = packet->payload;
  p.payload_len = packet->payload_len > 255 ? 255 : (uint8_t)packet->payload_len;
  p.path = packet->path;
  p.hash_size = packet->getPathHashSize();
  p.hop_count = packet->getPathHashCount();
  uint32_t now_ms = millis();
  flow_table.expire(now_ms, getRTCClock()->getCurrentTime());
  return flow_table.verdict(p, now_ms, _prefs.filter_dry_run != 0);
}

// prefs -> table. Then the one-time migration: entries still sitting in the
// legacy f_dhash*/f_dpath* prefs become static kind c / kind p rules and the
// legacy fields are zeroed, so it never runs twice.
void MyMesh::flowLoad() {
  flow_table.clearAll();
  uint32_t now_ms = millis();
  for (int i = 0; i < FLOW_MAX; i++) {
    FlowRule r;
    if (flowUnpack(_prefs.flow_rec[i], r)) flow_table.add(r, now_ms);
  }
  bool migrated = false;
  uint8_t nh = _prefs.deny_hash_n > sizeof(_prefs.deny_hash) ? sizeof(_prefs.deny_hash) : _prefs.deny_hash_n;
  for (uint8_t i = 0; i < nh; i++) {
    FlowRule r;
    memset(&r, 0, sizeof(r));
    r.kind = FLOW_KIND_C; r.klen = 1; r.key[0] = _prefs.deny_hash[i];
    r.secs = _prefs.deny_hash_secs[i];
    r.mode = r.secs ? FLOW_THROTTLE : FLOW_BLOCK;
    flow_table.add(r, now_ms);
    migrated = true;
  }
  uint8_t np = _prefs.deny_path_n > PATH_DENY_SLOTS ? PATH_DENY_SLOTS : _prefs.deny_path_n;
  for (uint8_t i = 0; i < np; i++) {
    FlowRule r;
    memset(&r, 0, sizeof(r));
    r.kind = FLOW_KIND_P; r.klen = _prefs.deny_path_len[i];
    if (!flowKeyLenOk(r.kind, r.klen)) continue;
    memcpy(r.key, _prefs.deny_path[i], r.klen);
    flow_table.add(r, now_ms);
    migrated = true;
  }
  if (_prefs.deny_hash_n || _prefs.deny_path_n) {
    _prefs.deny_hash_n = 0;
    _prefs.deny_path_n = 0;
    memset(_prefs.deny_hash, 0, sizeof(_prefs.deny_hash));
    memset(_prefs.deny_hash_secs, 0, sizeof(_prefs.deny_hash_secs));
    memset(_prefs.deny_path, 0, sizeof(_prefs.deny_path));
    memset(_prefs.deny_path_len, 0, sizeof(_prefs.deny_path_len));
    migrated = true;
  }
  flow_table.expire(now_ms, getRTCClock()->getCurrentTime());
  if (migrated) flowPersist();
}

// table -> prefs -> flash. The remaining time of expiring entries is written
// here and nowhere else (on add / del / clear / migration).
void MyMesh::flowPersist() {
  uint32_t now_ms = millis();
  memset(_prefs.flow_rec, 0, sizeof(_prefs.flow_rec));
  for (int i = 0; i < flow_table.n; i++) {
    FlowRule r = flow_table.e[i].r;
    if (flow_table.e[i].has_deadline) {
      int32_t d = (int32_t)(flow_table.e[i].deadline_ms - now_ms);
      r.remain = d > 1000 ? (uint32_t)d / 1000u : 1;
    }
    flowPack(r, _prefs.flow_rec[i]);
  }
  savePrefs();
}

// `filter flow list [page]` | `add <kind> <hex> [block|throttle <s>|dry] [auto]
// [ttl <s>|expires <unix>]` | `del <kind> <hex>` | `clear auto|static|all`.
// add|del|clear reply `OK <verb> n=<total> a=<n>:<crc16> s=<n>:<crc16>` (auto
// and static sets separately); list pages are formatted by flowListPage().
bool MyMesh::filterFlowHandleCommand(const char* command, char* reply, int reply_max) {
  if (memcmp(command, "filter flow", 11) != 0 || (command[11] != 0 && command[11] != ' ')) return false;
  const char* arg = (command[11] == ' ') ? &command[12] : "";
  while (*arg == ' ') arg++;
  uint32_t now_ms = millis(), now = getRTCClock()->getCurrentTime();
  flow_table.expire(now_ms, now);
  if (reply_max > FLOW_REPLY_MAX) reply_max = FLOW_REPLY_MAX;   // pages are packed for the RF limit

  if (arg[0] == 0 || strncmp(arg, "list", 4) == 0) {
    int page = 1;
    if (arg[0] != 0) {
      const char* p = arg + 4;
      const char* t;
      size_t n = flowToken(&p, &t);
      uint32_t v;
      if (n > 0 && (!flowParseNum(t, n, 99, &v) || v == 0)) {
        strcpy(reply, "Err - filter flow list [page]");
        return true;
      }
      if (n > 0) page = (int)v;
    }
    if (!flowListPage(flow_table, page, now_ms, now, reply, reply_max)) {
      snprintf(reply, reply_max, "Err - page 1..%d", flowPageCount(flow_table, now_ms, now));
    }
    return true;
  }

  const char* verb = NULL;
  if (strncmp(arg, "add ", 4) == 0) {
    FlowSpec s;
    const char* err = flowParseAdd(arg + 4, &s);
    if (!err) err = flowResolveExpiry(&s, now);
    if (err) { snprintf(reply, reply_max, "%s", err); return true; }
    FlowResult r = flow_table.add(s.r, now_ms);
    if (r == FLOW_FULL) { snprintf(reply, reply_max, "Err - full (%d)", FLOW_MAX); return true; }
    if (r == FLOW_BAD) { strcpy(reply, "Err - bad rule"); return true; }
    verb = r == FLOW_OK ? "add" : (r == FLOW_CHANGED ? "change" : "same");
    if (r != FLOW_SAME) flowPersist();
  } else if (strncmp(arg, "del ", 4) == 0) {
    const char* p = arg + 4;
    uint8_t kind, key[FLOW_KEY_MAX], klen;
    const char* err = flowParseKey(&p, &kind, key, &klen);
    if (err) { snprintf(reply, reply_max, "%s", err); return true; }
    if (flow_table.del(kind, key, klen) != FLOW_OK) { strcpy(reply, "Err - not listed"); return true; }
    flowPersist();
    verb = "del";
  } else if (strncmp(arg, "clear ", 6) == 0) {
    int which = strcmp(arg + 6, "auto") == 0 ? 0 : strcmp(arg + 6, "static") == 0 ? 1 : strcmp(arg + 6, "all") == 0 ? 2 : -1;
    if (which < 0) { strcpy(reply, "Err - filter flow clear auto|static|all"); return true; }
    if (flow_table.clear(which) > 0) flowPersist();
    verb = "clear";
  } else {
    strcpy(reply, "Err - filter flow [list [page]|add <kind> <hex> ...|del <kind> <hex>|clear auto|static|all]");
    return true;
  }
  int len = snprintf(reply, reply_max, "OK %s ", verb);
  flowSummary(flow_table, &reply[len], reply_max - len);
  return true;
}

// `filter hash` -- alias onto kind c (static rules), reply shape kept for the
// Ansible module tth.meshcore.meshcore_filter_hash: "filter hash: dropped N,
// passed M, deny: 43 2E/60" (`43` blocked, `43/60` throttled; a dry or auto
// entry made by `filter flow` shows as `43/dry` / is listed like the rest).
// dropped/passed are sums of the per-entry counters (RAM, reset by a reboot or
// by removing the entry). `filter hash clear` removes the STATIC c entries only.
bool MyMesh::filterHashHandleCommand(const char* command, char* reply, int reply_max) {
  if (memcmp(command, "filter hash", 11) != 0 || (command[11] != 0 && command[11] != ' ')) return false;

  const char* arg = (command[11] == ' ') ? &command[12] : "";
  uint32_t now_ms = millis();

  if (strcmp(arg, "clear") == 0) {
    for (int i = flow_table.n - 1; i >= 0; i--) {
      const FlowRule& r = flow_table.e[i].r;
      if (r.kind == FLOW_KIND_C && !(r.flags & FLOW_FLAG_AUTO)) flow_table.del(r.kind, r.key, r.klen);
    }
    flowPersist();
    strcpy(reply, "OK - hash deny list cleared");
    return true;
  }

  bool is_add = strncmp(arg, "add ", 4) == 0;
  bool is_del = strncmp(arg, "del ", 4) == 0;
  if (is_add || is_del) {
    const char* hex = arg + 4;
    if (hex[0] == '0' && (hex[1] == 'x' || hex[1] == 'X')) hex += 2;
    char* end;
    long v = strtol(hex, &end, 16);
    if (end == hex || (*end != 0 && *end != ' ') || end - hex > 2 || v < 0 || v > 0xFF) {
      strcpy(reply, "Err - 1 byte hex, e.g. 43");
      return true;
    }
    long secs = 0;
    if (*end == ' ') {
      if (is_del) { strcpy(reply, "Err - filter hash del <hex>"); return true; }
      const char* s = end + 1;
      secs = strtol(s, &end, 10);
      if (end == s || *end != 0 || secs < 0 || secs > 65535) {
        strcpy(reply, "Err - secs 0..65535 (0 = block)");
        return true;
      }
    }
    uint8_t key = (uint8_t)v;
    if (is_add) {
      FlowRule r;
      memset(&r, 0, sizeof(r));
      r.kind = FLOW_KIND_C; r.klen = 1; r.key[0] = key;
      r.secs = (uint16_t)secs;
      r.mode = secs ? FLOW_THROTTLE : FLOW_BLOCK;
      FlowResult res = flow_table.add(r, now_ms);
      if (res == FLOW_SAME) { strcpy(reply, "Err - already listed"); return true; }
      if (res == FLOW_FULL) { strcpy(reply, "Err - list full"); return true; }
    } else if (flow_table.del(FLOW_KIND_C, &key, 1) != FLOW_OK) {
      strcpy(reply, "Err - not listed");
      return true;
    }
    flowPersist();
    // fall through to the listing as the reply
  } else if (arg[0] != 0 && strcmp(arg, "list") != 0) {
    strcpy(reply, "Err - filter hash [add <hex> [secs]|del <hex>|list|clear]");
    return true;
  }

  int len = snprintf(reply, reply_max, "filter hash: dropped %u, passed %u, deny:",
                     (unsigned)flow_table.totalDropped(FLOW_KIND_C), (unsigned)flow_table.totalPassed(FLOW_KIND_C));
  bool any = false;
  for (int i = 0; i < flow_table.n && len < reply_max; i++) {
    const FlowRule& r = flow_table.e[i].r;
    if (r.kind != FLOW_KIND_C) continue;
    any = true;
    if (r.mode == FLOW_THROTTLE) len += snprintf(&reply[len], reply_max - len, " %02X/%u", r.key[0], r.secs);
    else if (r.mode == FLOW_DRY) len += snprintf(&reply[len], reply_max - len, " %02X/dry", r.key[0]);
    else len += snprintf(&reply[len], reply_max - len, " %02X", r.key[0]);
  }
  if (!any && len < reply_max) snprintf(&reply[len], reply_max - len, " (nic)");
  return true;
}

// `filter path [list]` -- drops + list; `filter path add <hex>` -- deny a relay
// by its pubkey prefix (4..8 hex digits = kind p, static); `filter path del <hex>`;
// `filter path clear` (static p entries only).
bool MyMesh::filterPathHandleCommand(const char* command, char* reply, int reply_max) {
  if (memcmp(command, "filter path", 11) != 0 || (command[11] != 0 && command[11] != ' ')) return false;

  const char* arg = (command[11] == ' ') ? &command[12] : "";
  uint32_t now_ms = millis();

  if (strcmp(arg, "clear") == 0) {
    for (int i = flow_table.n - 1; i >= 0; i--) {
      const FlowRule& r = flow_table.e[i].r;
      if (r.kind == FLOW_KIND_P && !(r.flags & FLOW_FLAG_AUTO)) flow_table.del(r.kind, r.key, r.klen);
    }
    flowPersist();
    strcpy(reply, "OK - path deny list cleared");
    return true;
  }

  bool is_add = strncmp(arg, "add ", 4) == 0;
  bool is_del = strncmp(arg, "del ", 4) == 0;
  if (is_add || is_del) {
    FlowRule r;
    memset(&r, 0, sizeof(r));
    r.kind = FLOW_KIND_P;
    const char* h = arg + 4;
    r.klen = flowParseHex(h, strlen(h), r.key, 4);
    if (!flowKeyLenOk(r.kind, r.klen)) {
      strcpy(reply, "Err - 2..4 byte hex prefix, e.g. c420");
      return true;
    }
    r.mode = FLOW_BLOCK;
    if (is_add) {
      FlowResult res = flow_table.add(r, now_ms);
      if (res == FLOW_SAME) { strcpy(reply, "Err - already listed"); return true; }
      if (res == FLOW_FULL) { strcpy(reply, "Err - list full"); return true; }
    } else if (flow_table.del(r.kind, r.key, r.klen) != FLOW_OK) {
      strcpy(reply, "Err - not listed");
      return true;
    }
    flowPersist();
    // fall through to the listing as the reply
  } else if (arg[0] != 0 && strcmp(arg, "list") != 0) {
    strcpy(reply, "Err - filter path [add <hex>|del <hex>|list|clear]");
    return true;
  }

  int len = snprintf(reply, reply_max, "filter path: dropped %u%s, deny:", (unsigned)flow_table.totalDropped(FLOW_KIND_P),
                     _prefs.filter_dry_run ? " DRY-RUN" : "");
  bool any = false;
  for (int i = 0; i < flow_table.n && len + 1 < reply_max; i++) {
    const FlowRule& r = flow_table.e[i].r;
    if (r.kind != FLOW_KIND_P) continue;
    any = true;
    reply[len++] = ' ';
    reply[len] = 0;
    len += flowHex(&reply[len], reply_max - len, r.key, r.klen);
  }
  if (!any && len < reply_max) snprintf(&reply[len], reply_max - len, " (nic)");
  return true;
}

// `filter dryrun [on|off]` -- verdicts of `filter` (hash, path, age, sender deny)
// are counted but the packet is forwarded anyway. Persisted (f_dry).
// `filter age [<min>|off]` -- refuse to forward a group text the node can
// DECRYPT (channels of FILTER_CHANNEL_PSKS) whose sender timestamp is older
// than <min> minutes by THIS node's clock (1..10080). Off by default.
//   * It judges the sender's clock: a companion that never got a time sync
//     stamps 2024 and is dropped. On the CZ mesh 2. 11. 2026 every one of the
//     5/2026 messages older than 10 min was such a clock, none a reflood --
//     hence opt-in, and days rather than minutes.
//   * Inactive while our own clock reads before 2026 (RTC-less boot). A clock
//     running AHEAD is not detected and makes everything look old -- check the
//     drift (tools/fw_status.py) before turning it on.
bool MyMesh::filterMiscHandleCommand(const char* command, char* reply, int reply_max) {
  if (strcmp(command, "filter dryrun") == 0 || strcmp(command, "filter dryrun on") == 0
      || strcmp(command, "filter dryrun off") == 0) {
    if (command[13] == ' ') {
      _prefs.filter_dry_run = (command[15] == 'n') ? 1 : 0;
      savePrefs();
      snprintf(reply, reply_max, "OK - filter dry-run %s", _prefs.filter_dry_run ? "on" : "off");
    } else {
      snprintf(reply, reply_max, "filter dry-run %s", _prefs.filter_dry_run ? "on" : "off");
    }
    return true;
  }

  if (memcmp(command, "filter age", 10) != 0 || (command[10] != 0 && command[10] != ' ')) return false;
#ifndef FILTER_CHANNEL_PSKS
  strcpy(reply, "Err - no channel keys in this build (FILTER_CHANNEL_PSKS)");
  return true;
#else
  const char* arg = (command[10] == ' ') ? &command[11] : "";
  bool changed = false;
  if (strcmp(arg, "off") == 0) {
    _prefs.filter_age_min = 0;
    changed = true;
  } else if (arg[0] != 0) {
    char* end;
    long v = strtol(arg, &end, 10);
    if (end == arg || *end != 0 || v < 0 || v > MSG_AGE_MAX_MINUTES) {
      snprintf(reply, reply_max, "Err - filter age <1..%d min>|off", MSG_AGE_MAX_MINUTES);
      return true;
    }
    _prefs.filter_age_min = (uint16_t)v;
    changed = true;
  }
  if (changed) savePrefs();

  if (_prefs.filter_age_min == 0) {
    snprintf(reply, reply_max, "%sfilter age off, dropped %u", changed ? "OK - " : "", filter_age_dropped);
  } else {
    uint32_t now = getRTCClock()->getCurrentTime();
    snprintf(reply, reply_max, "%sfilter age %um%s%s, dropped %u", changed ? "OK - " : "",
             _prefs.filter_age_min, _prefs.filter_dry_run ? " DRY-RUN" : "",
             now < MSG_AGE_CLOCK_VALID_FROM ? " (clock not set, inactive)" : "", filter_age_dropped);
  }
  return true;
#endif
}
