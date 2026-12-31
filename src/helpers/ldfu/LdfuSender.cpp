// SPDX-License-Identifier: MIT
// LDFU sender, see LdfuSender.h.
// Session logic derived from the LDFU updater 1.2.2, src/session.cpp
// (MIT License, Copyright (c) 2026 MeshCore Czech (mesh-cz)).
#include "LdfuSender.h"

#include <string.h>

namespace ldfu {

static uint32_t rd32(const uint8_t* p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static uint16_t rd16(const uint8_t* p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static void wr32(uint8_t* p, uint32_t v) {
  p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}
static void wr16(uint8_t* p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }

bool Sender::begin(Radio* radio, const Params& p, uint32_t now) {
  if (p.size == 0 || (p.size & 3) || p.size > 1024u * 1024u) return false;
  if (p.init_len == 0 || p.init_len > INIT_MAX) return false;

  _radio = radio;
  _p = p;
  _now = _t0 = _timer = _last_ack = now;
  _state = SCAN;
  _phase = P_LISTEN;
  _wait = SCAN_WAIT_MS;
  _reason = NONE;
  _node_status = ST_OK;
  _update = true;
  _session = 0;
  _ctl_seq = 0xF000;
  _cancel = false;
  _have_beacon = false;
  memset(_nonce, 0, sizeof(_nonce));
  _total = (uint16_t)((p.size + CHUNK_LEN - 1) / CHUNK_LEN);
  _base = 0;
  _bitmap = 0;
  _have = 0;
  _rssi = _rrssi = 0;
  _board = 0;
  _bl_version = 0;
  _beacon_flags = 0;
  _tx_frames = _data_frames = 0;
  _tx_air_us = 0;
  _acks = _timeouts = 0;
  return true;
}

void Sender::loop(uint32_t now) {
  _now = now;
  if (!active()) return;

  if (_phase != P_TX && _phase != P_TX_WINDOW) {
    uint8_t f[MAX_FRAME];
    int8_t rssi = 0;
    int n = _radio->receive(f, sizeof(f), &rssi);
    if (n > 0) onFrame(f, (size_t)n, rssi);
    if (!active()) return;
  }

  // a cancel request takes effect between two transmissions
  if (_cancel && _state != ABORTING && _phase != P_TX && _phase != P_TX_WINDOW) {
    if (_state == SCAN || _state == START) {
      finish(false, CANCELLED);      // no session yet, nothing to abort
      return;
    }
    if (_state == DATA || _state == FINISH) {
      abortSession(CANCELLED, _node_status);
    }
    // ERASE: the node does not listen until the erase is over, see P_WAIT
  }

  switch (_phase) {
    case P_LISTEN:
      if (elapsed(_timer, _wait)) {
        if (_state == SCAN) {
          startTransfer();   // no beacon: maybe the node is in a session, START tells
        } else {
          finish(true, PROBABLY_DONE);
        }
      }
      break;

    case P_LBT:
      if (elapsed(_timer, _wait)) {
        if (_radio->channelRssi() <= LBT_BUSY_DBM || elapsed(_timer, LBT_MAX_MS)) {
          if (_after == P_TX_WINDOW) {
            _win_i = 0;
            sendNextData();
          } else {
            sendRequest();
          }
        } else {
          _wait = (_now - _timer) + _radio->random(20, 101);
        }
      }
      break;

    case P_TX:
    case P_TX_WINDOW:
      if (_radio->sendDone()) {
        if (_phase == P_TX_WINDOW && ++_win_i < _win_n) {
          sendNextData();
          break;
        }
        if (_phase == P_TX_WINDOW) {
          _wait_seq = _win[_win_n - 1];
          _req_type = T_DATA_ACKREQ;
          _wait = ACK_WAIT_MS;
          _tries = 0;
        }
        _phase = P_ACK;
        _timer = _now;
      } else if (elapsed(_timer, TX_TIMEOUT_MS)) {
        _radio->sendAbort();
        finish(false, RADIO_ERROR);
      }
      break;

    case P_ACK:
      if (elapsed(_timer, _wait)) onTimeout();
      break;

    case P_FILL:
      fillWindow();
      break;

    case P_WAIT:
      if (!elapsed(_timer, _wait)) break;
      if (_after == P_ACK) {   // the erase is over
        if (_cancel) {
          abortSession(CANCELLED, _node_status);
          break;
        }
        _tries = 0;
        _last_ack = _now;
        request(T_POLL, ACK_WAIT_MS);
      } else if (_after == P_FILL) {
        nextWindow();
      } else {
        request(T_POLL, ACK_WAIT_MS);
      }
      break;
  }
}

void Sender::cancel() {
  if (active()) _cancel = true;
}

void Sender::stop(Reason why) {
  if (!active()) return;
  if (_phase == P_TX || _phase == P_TX_WINDOW) _radio->sendAbort();
  finish(false, why);
}

void Sender::finish(bool ok, Reason why) {
  _state = ok ? DONE : FAILED;
  _reason = why;
  _end = _now;
  _update = true;
  memset(_p.token, 0, sizeof(_p.token));
  memset(_start, 0, sizeof(_start));
}

void Sender::abortSession(Reason why, uint8_t node_status) {
  _reason = why;
  _node_status = node_status;
  _state = ABORTING;
  _update = true;
  _tries = 0;
  request(T_ABORT, ACK_WAIT_MS);
}

void Sender::request(uint8_t type, uint32_t wait_ms) {
  _req_type = type;
  listenBeforeTalk(P_TX);
  _ack_wait = wait_ms;   // applied once the frame is on air
}

void Sender::listenBeforeTalk(Phase after) {
  _after = after;
  _phase = P_LBT;
  _timer = _now;
  _wait = 0;
}

bool Sender::transmit(uint8_t type, uint16_t seq, const uint8_t* payload, size_t len) {
  uint8_t f[MAX_FRAME];
  f[0] = type;
  f[1] = (type == T_START) ? 0 : _session;
  wr32(&f[2], _p.target);
  wr16(&f[6], seq);
  if (len) memcpy(&f[HDR_LEN], payload, len);
  if (!_radio->send(f, HDR_LEN + len)) return false;
  _tx_frames++;
  _tx_air_us += (uint64_t)(HDR_LEN + len + 9) * 160;   // preamble, sync, length, CRC; 50 kbps
  return true;
}

void Sender::sendRequest() {
  uint16_t seq = _ctl_seq++;
  if (_ctl_seq < 0xF000) _ctl_seq = 0xF000;
  _wait_seq = seq;
  _wait = _ack_wait;
  _phase = P_TX;
  _timer = _now;
  bool start = _req_type == T_START;
  if (!transmit(_req_type, seq, start ? _start : nullptr, start ? _start_len : 0)) finish(false, RADIO_ERROR);
}

void Sender::onFrame(const uint8_t* f, size_t n, int8_t rssi) {
  if (n < HDR_LEN || rd32(&f[2]) != _p.target) return;
  if (f[0] == T_BEACON) {
    onBeacon(f, n, rssi);
  } else if (f[0] == T_ACK && n >= HDR_LEN + 24 && _phase == P_ACK) {
    const uint8_t* p = &f[HDR_LEN];
    if (rd16(&p[14]) != _wait_seq) return;   // late answer to an earlier frame
    Ack a;
    a.status = p[0];
    a.session = p[1];
    a.base = rd16(&p[2]);
    a.bitmap = rd32(&p[4]);
    a.hold_ms = rd32(&p[8]);
    a.rssi_remote = (int8_t)p[12];
    a.rssi = rssi;
    memcpy(a.nonce, &p[16], NONCE_LEN);
    onAck(a);
  }
}

void Sender::onBeacon(const uint8_t* f, size_t n, int8_t rssi) {
  const uint8_t* p = &f[HDR_LEN];
  if (_state == FINISH_SILENT) {
    finish(false, STILL_BEACONS);
    return;
  }
  if (_state != SCAN && _state != START) return;   // a lost session shows as BAD_STATE
  if (n < HDR_LEN + 1) return;
  if (p[0] < 2) {
    finish(false, OLD_PROTOCOL);
    return;
  }
  if (n < HDR_LEN + 31) return;
  _have_beacon = true;
  _board = rd16(&p[1]);
  _bl_version = rd32(&p[3]);
  _beacon_flags = p[7];
  _rssi = rssi;
  _rrssi = (int8_t)p[22];
  if (_state == SCAN) {
    memcpy(_nonce, &p[23], NONCE_LEN);
    startTransfer();
  } else if (memcmp(_nonce, &p[23], NONCE_LEN) != 0) {
    memcpy(_nonce, &p[23], NONCE_LEN);
    signStart();
  }
}

void Sender::startTransfer() {
  buildStart();
  _state = START;
  _update = true;
  _start_round = 0;
  _tries = 0;
  _start_t0 = _now;
  request(T_START, START_WAIT_MS);
}

void Sender::buildStart() {
  _start[0] = 2;       // protocol version
  _start[1] = 0x01;    // resume: the node keeps a session only when size, CRC32 and SHA-256 match
  _start[2] = 0x04;    // application
  wr32(&_start[3], _p.size);
  wr32(&_start[7], _p.crc32);
  memcpy(&_start[11], _p.sha256, SHA_LEN);
  _start[43] = _p.init_len;
  memcpy(&_start[44], _p.init, _p.init_len);
  _start_len = 44 + _p.init_len + MAC_LEN;
  signStart();
}

// START proof (protocol 2.4): the token never goes on the air.
void Sender::signStart() {
  uint8_t msg[NONCE_LEN + 4 + 44 + INIT_MAX];
  size_t signed_len = _start_len - MAC_LEN;
  memcpy(msg, _nonce, NONCE_LEN);
  wr32(&msg[NONCE_LEN], _p.target);
  memcpy(&msg[NONCE_LEN + 4], _start, signed_len);
  _radio->hmac(_p.token, msg, NONCE_LEN + 4 + signed_len, &_start[signed_len]);
}

void Sender::onAck(const Ack& a) {
  _acks++;
  _rssi = a.rssi;
  _rrssi = a.rssi_remote;
  _last_ack = _now;
  if (_state != ABORTING) _node_status = a.status;

  switch (_state) {
    case START:
      onStartAck(a);
      break;
    case ERASE:
      if (a.status != ST_OK) {
        abortSession(NODE_STATUS, a.status);
      } else {
        _state = DATA;
        _update = true;
        takeBase(a.base, a.bitmap);
        nextWindow();
      }
      break;
    case DATA:
      onDataAck(a);
      break;
    case FINISH:
      if (a.status == ST_OK) {
        finish(true, NONE);
      } else if (a.status == ST_INCOMPLETE) {
        _state = DATA;
        takeBase(a.base, a.bitmap);
        nextWindow();
      } else {
        abortSession(NODE_STATUS, a.status);
      }
      break;
    case ABORTING:
      finish(false, _reason);
      break;
    default:
      break;
  }
}

void Sender::onStartAck(const Ack& a) {
  // A nonce the node has used up meanwhile (another START, its reset, no beacon
  // heard) gives BAD_TOKEN with a new nonce: prove it again with that one. A
  // wrong token gives BAD_TOKEN with the same nonce.
  if (a.status == ST_BAD_TOKEN && memcmp(a.nonce, _nonce, NONCE_LEN) != 0 && _start_round < 2) {
    _start_round++;
    memcpy(_nonce, a.nonce, NONCE_LEN);
    signStart();
    _tries = 0;
    _start_t0 = _now;
    request(T_START, START_WAIT_MS);
    return;
  }
  _session = a.session;
  _update = true;
  if (a.status == ST_BUSY_ERASE) {
    _state = ERASE;
    takeBase(0, 0);
    _phase = P_WAIT;
    _after = P_ACK;   // poll once the erase is over
    _timer = _now;
    _wait = a.hold_ms + 1000;
  } else if (a.status == ST_OK) {   // resumed
    _state = DATA;
    takeBase(a.base, a.bitmap);
    nextWindow();
  } else {
    finish(false, NODE_STATUS);
  }
}

void Sender::onDataAck(const Ack& a) {
  if (a.status != ST_OK) {
    abortSession(NODE_STATUS, a.status);
    return;
  }
  takeBase(a.base, a.bitmap);
  _update = true;
  if (a.hold_ms) {
    _phase = P_WAIT;
    _after = P_FILL;
    _timer = _now;
    _wait = a.hold_ms;
  } else {
    nextWindow();
  }
}

// The node holds everything below `base`: release it. A node ahead of the host
// (resumed session) or behind our buffer moves the offset the host continues at.
void Sender::takeBase(uint16_t base, uint32_t bitmap) {
  if (base > _total) base = _total;
  uint32_t start = (uint32_t)base * CHUNK_LEN;
  if (start > _p.size) start = _p.size;
  if (start > _have || base < _base) _have = start;
  _base = base;
  _bitmap = bitmap;
}

void Sender::onTimeout() {
  _tries++;
  _timeouts++;
  if (_state == START) {
    if (_tries < START_TRIES || !elapsed(_start_t0, START_PATIENCE_MS)) {
      request(T_START, START_WAIT_MS);
    } else {
      finish(false, NO_ANSWER);
    }
  } else if (_state == ABORTING) {
    if (_tries < 3) request(T_ABORT, ACK_WAIT_MS);
    else finish(false, _reason);
  } else if (_state == FINISH) {
    if (_tries < 3) {
      request(T_FINISH, FINISH_WAIT_MS);
    } else {
      // no answer: an accepted image starts and the node stops beaconing
      _state = FINISH_SILENT;
      _update = true;
      _phase = P_LISTEN;
      _timer = _now;
      _wait = 10000;
    }
  } else if (elapsed(_last_ack, NODE_TIMEOUT_MS)) {
    finish(false, NODE_LOST);
  } else if (_tries > POLL_TRIES) {
    _phase = P_WAIT;
    _after = P_TX;
    _timer = _now;
    _wait = POLL_PAUSE_MS;
  } else {
    request(T_POLL, ACK_WAIT_MS);
  }
}

uint32_t Sender::chunkEnd(uint32_t k) const {
  uint32_t end = (k + 1) * CHUNK_LEN;
  return end < _p.size ? end : _p.size;
}

void Sender::nextWindow() {
  _tries = 0;
  if (_base >= _total) {
    _state = FINISH;
    _update = true;
    request(T_FINISH, FINISH_WAIT_MS);
    return;
  }
  _phase = P_FILL;
  _fill_t0 = _last_data = _now;
  fillWindow();
}

// A window: the missing chunks from `base` on, the last one asks for an ACK.
void Sender::fillWindow() {
  uint8_t n = 0;
  bool starved = false;
  for (uint32_t k = _base; k < _total && k <= (uint32_t)_base + WINDOW_MAX && n < WINDOW; k++) {
    if (k != _base && ((_bitmap >> (k - _base - 1)) & 1u)) continue;
    if (chunkEnd(k) > _have) {
      starved = true;
      break;
    }
    _win[n++] = (uint16_t)k;
  }
  if (n > 0 && (!starved || elapsed(_fill_t0, 500))) {
    _win_n = n;
    listenBeforeTalk(P_TX_WINDOW);
  } else if (n == 0 && elapsed(_last_data, HOST_TIMEOUT_MS)) {
    stop(HOST_TIMEOUT);   // no ABORT: the node keeps what it has and offers to resume
  }
}

void Sender::sendNextData() {
  uint32_t k = _win[_win_i];
  uint32_t off = k * CHUNK_LEN;
  _phase = P_TX_WINDOW;
  _timer = _now;
  _data_frames++;
  // chunks never wrap: the buffer is a multiple of the chunk length
  if (!transmit(_win_i + 1 == _win_n ? T_DATA_ACKREQ : T_DATA, (uint16_t)k, &_buf[off % BUF_LEN], chunkEnd(k) - off)) {
    finish(false, RADIO_ERROR);
  }
}

uint32_t Sender::limit() const {
  if (_state != ERASE && _state != DATA && _state != FINISH) return _have;
  uint32_t end = (uint32_t)_base * CHUNK_LEN + BUF_LEN;
  return end < _p.size ? end : _p.size;
}

int Sender::feed(uint32_t offset, const uint8_t* data, size_t len) {
  if (offset > _have) return -1;
  uint32_t skip = _have - offset;
  if (skip >= len) return 0;
  data += skip;
  len -= skip;
  uint32_t lim = limit();
  if (lim <= _have) return 0;
  if (len > lim - _have) len = lim - _have;
  for (size_t done = 0; done < len;) {
    size_t at = (_have + done) % BUF_LEN;
    size_t part = BUF_LEN - at;
    if (part > len - done) part = len - done;
    memcpy(&_buf[at], data + done, part);
    done += part;
  }
  _have += len;
  _last_data = _now;
  return (int)len;
}

Progress Sender::progress(uint32_t now) const {
  Progress p;
  p.base = _base;
  p.total = _total;
  p.rssi = _rssi;
  p.rrssi = _rrssi;
  p.board = _board;
  p.bl_version = _bl_version;
  p.beacon_flags = _beacon_flags;
  p.tx_frames = _tx_frames;
  p.data_frames = _data_frames;
  p.tx_airtime_ms = (uint32_t)(_tx_air_us / 1000);
  p.elapsed_ms = (_state == IDLE) ? 0 : (active() ? now : _end) - _t0;
  p.acks = _acks;
  p.timeouts = _timeouts;
  return p;
}

}  // namespace ldfu
