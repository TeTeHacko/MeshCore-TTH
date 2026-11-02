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

  strcpy(reply, "Err - filter [add|del <name>|list|clear|hash|age|dryrun]");
  return true;
}

#endif   // FILTER_CHANNEL_PSKS

// ---------------------------------------------------------------------------
// Keyless deny-forward by CHANNEL HASH -- independent of FILTER_CHANNEL_PSKS.
//
// The deny list above needs the PSK, so it can never touch a private channel.
// This one needs nothing: payload[0] of GRP_TXT/GRP_DATA is the channel hash,
// in the clear, and a repeater can refuse to re-air every packet carrying it.
// Born 14. 10. 2026 for 0x43 (one private chat+bot = 43 % of the airtime on
// the CZ mesh, reflooded all the way to remote-mast); FairnessLimiter only
// throttled it blindly, and its group bucket (hash & 0x1F) collides with
// 0x23/0x63/... anyway.
//
//   * Content-neutral and coarse: the hash is 1 byte, so a deny entry also
//     hits every OTHER channel whose key happens to hash to the same byte.
//     Check the analyzer for what else lives on a byte before denying it.
//   * Only forwarding by THIS node: reception and rxlog/pktfeed capture
//     (CoreScope feed) happen before routeRecvPacket(), so the evidence trail
//     stays intact.
//   * Runtime-editable over RF admin and persisted in prefs (f_dhash/f_dhash_n),
//     so an incident response is `filter hash add 43`, not a mast reflash.
//
// THROTTLE (tth #3, 2. 11. 2026): an entry may carry an interval --
// `filter hash add 43 60` lets one packet of that byte through per 60 s and
// drops the rest, so a chatty channel is tamed instead of cut off. The window
// state is RAM only (first match after boot passes) and only a pass moves it;
// see HashThrottle in src/helpers/ChannelGate.h. Interval 0 = block, as before.
//
// `filter dryrun on` counts every verdict of `filter` (hash, age, sender deny)
// but forwards anyway -- the way to try a new rule on a live mast.

bool MyMesh::filterHashDenied(const mesh::Packet* packet) {
  uint8_t n = _prefs.deny_hash_n;
  if (n == 0) return false;
  uint8_t type = packet->getPayloadType();
  if (type != PAYLOAD_TYPE_GRP_TXT && type != PAYLOAD_TYPE_GRP_DATA) return false;
  if (packet->payload_len < 1) return false;
  if (n > sizeof(_prefs.deny_hash)) n = sizeof(_prefs.deny_hash);
  for (int i = 0; i < n; i++) {
    if (_prefs.deny_hash[i] != packet->payload[0]) continue;
    uint16_t secs = _prefs.deny_hash_secs[i];
    if (secs != 0 && hash_throttle.pass(i, secs, millis())) {
      filter_hash_passed++;
      return false;
    }
    filter_hash_dropped++;
    return !_prefs.filter_dry_run;
  }
  return false;
}

// `filter hash` -- show list + counters (passed = let through by a throttle);
// `filter hash add <hex> [secs]` -- block (no secs / 0) or throttle to one
// packet per secs; re-adding a listed byte changes its interval;
// `filter hash del <hex>`; `filter hash clear`.
// Listing: `43` = blocked, `43/60` = throttled to one per 60 s. The Ansible
// module (tth.meshcore.meshcore_filter_hash) parses this line -- keep the
// "filter hash: dropped N, passed M, deny:" shape stable.
bool MyMesh::filterHashHandleCommand(const char* command, char* reply, int reply_max) {
  if (memcmp(command, "filter hash", 11) != 0 || (command[11] != 0 && command[11] != ' ')) return false;

  const char* arg = (command[11] == ' ') ? &command[12] : "";
  uint8_t n = _prefs.deny_hash_n;
  if (n > sizeof(_prefs.deny_hash)) n = sizeof(_prefs.deny_hash);

  if (strcmp(arg, "clear") == 0) {
    _prefs.deny_hash_n = 0;
    memset(_prefs.deny_hash, 0, sizeof(_prefs.deny_hash));
    memset(_prefs.deny_hash_secs, 0, sizeof(_prefs.deny_hash_secs));
    hash_throttle.reset();
    savePrefs();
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
    int at = -1;
    for (int i = 0; i < n; i++) {
      if (_prefs.deny_hash[i] == (uint8_t)v) { at = i; break; }
    }
    if (is_add) {
      if (at >= 0) {
        if (_prefs.deny_hash_secs[at] == (uint16_t)secs) { strcpy(reply, "Err - already listed"); return true; }
        _prefs.deny_hash_secs[at] = (uint16_t)secs;   // change of interval
        hash_throttle.reset(at);
      } else {
        if (n >= sizeof(_prefs.deny_hash)) { strcpy(reply, "Err - list full"); return true; }
        _prefs.deny_hash[n] = (uint8_t)v;
        _prefs.deny_hash_secs[n] = (uint16_t)secs;
        hash_throttle.reset(n);
        n++;
      }
    } else {
      if (at < 0) { strcpy(reply, "Err - not listed"); return true; }
      for (int i = at; i + 1 < n; i++) {
        _prefs.deny_hash[i] = _prefs.deny_hash[i + 1];
        _prefs.deny_hash_secs[i] = _prefs.deny_hash_secs[i + 1];
      }
      hash_throttle.remove(at);
      --n;
      _prefs.deny_hash[n] = 0;
      _prefs.deny_hash_secs[n] = 0;
    }
    _prefs.deny_hash_n = n;
    savePrefs();
    // fall through to the listing as the reply
  } else if (arg[0] != 0 && strcmp(arg, "list") != 0) {
    strcpy(reply, "Err - filter hash [add <hex> [secs]|del <hex>|list|clear]");
    return true;
  }

  int len = snprintf(reply, reply_max, "filter hash: dropped %u, passed %u, deny:",
                     filter_hash_dropped, filter_hash_passed);
  if (n == 0 && len < reply_max) len += snprintf(&reply[len], reply_max - len, " (nic)");
  for (int i = 0; i < n && len < reply_max; i++) {
    if (_prefs.deny_hash_secs[i]) {
      len += snprintf(&reply[len], reply_max - len, " %02X/%u", _prefs.deny_hash[i], _prefs.deny_hash_secs[i]);
    } else {
      len += snprintf(&reply[len], reply_max - len, " %02X", _prefs.deny_hash[i]);
    }
  }
  return true;
}

// `filter dryrun [on|off]` -- verdicts of `filter` (hash, age, sender deny)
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
