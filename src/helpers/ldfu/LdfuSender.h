// SPDX-License-Identifier: MIT
// LDFU sender: one update of a node with an LDFU bootloader over the radio,
// with the image streamed in by a host while it is sent.
//
// The session logic (frames, START proof, windows, retries, timeouts) is derived
// from the LDFU updater 1.2.2, src/session.cpp and src/config.h
// (https://github.com/mesh-cz/ldfu-updater, MIT License,
// Copyright (c) 2026 MeshCore Czech (mesh-cz)). Protocol: LDFU docs/PROTOCOL.md,
// version 2 (https://github.com/mesh-cz/LDFU). Rewritten here as a non-blocking
// state machine without Arduino, so that it runs inside the companion loop and in
// host tests; version 1 bootloaders (token in clear) are refused.
#pragma once

#include <stddef.h>
#include <stdint.h>

#ifndef LDFU_BUF_CHUNKS
  #define LDFU_BUF_CHUNKS 48   // image chunks held for the host (240 B each)
#endif

namespace ldfu {

constexpr uint32_t DEFAULT_FREQ_HZ = 869525000u;
constexpr size_t CHUNK_LEN = 240;
// Chunks per window; all but the last one of a window go unanswered. The node
// buffers 32 and the updater sends 16, but measured with a XIAO companion and
// bootloader 1.1.0 the node heard nothing more for seconds after a DATA frame it
// did not answer, so by default every chunk asks for an ACK.
#ifndef LDFU_WINDOW
  #define LDFU_WINDOW 1
#endif
constexpr size_t WINDOW = LDFU_WINDOW;
constexpr size_t WINDOW_MAX = 32;
constexpr size_t HDR_LEN = 8;
constexpr size_t MAX_FRAME = 255;
constexpr size_t TOKEN_LEN = 8;
constexpr size_t NONCE_LEN = 8;
constexpr size_t MAC_LEN = 16;
constexpr size_t SHA_LEN = 32;
constexpr size_t INIT_MAX = 116;             // a signed init packet; a plain one has 14
constexpr size_t BUF_LEN = LDFU_BUF_CHUNKS * CHUNK_LEN;
// A window of 1 only ever sends the node's first missing chunk, so a small buffer
// does; a wider one may resend any of the WINDOW_MAX chunks after it.
static_assert(LDFU_BUF_CHUNKS > (LDFU_WINDOW > 1 ? WINDOW_MAX : 1),
              "the buffer must cover every chunk a window may resend");

enum FrameType : uint8_t {
  T_BEACON = 0x01, T_START = 0x10, T_DATA = 0x12, T_DATA_ACKREQ = 0x13,
  T_FINISH = 0x14, T_ABORT = 0x15, T_POLL = 0x16, T_ACK = 0x20,
};

enum NodeStatus : uint8_t {
  ST_OK = 0, ST_BUSY_ERASE, ST_BAD_TOKEN, ST_BAD_STATE, ST_BAD_PARAM, ST_TOO_LARGE,
  ST_DFU_ERROR, ST_INCOMPLETE, ST_BAD_CRC, ST_INVALID_IMAGE,
};

// Timing (protocol sections 5, 6.2)
constexpr uint32_t SCAN_WAIT_MS = 12000;     // beacons every 3 s, every 10 s after an hour
constexpr uint32_t ACK_WAIT_MS = 300;
constexpr uint32_t FINISH_WAIT_MS = 5000;    // the node hashes the whole image first
constexpr uint32_t START_WAIT_MS = 1000;
constexpr unsigned START_TRIES = 5;
constexpr uint32_t START_PATIENCE_MS = 30000;
constexpr unsigned POLL_TRIES = 10;
constexpr uint32_t POLL_PAUSE_MS = 2000;
constexpr uint32_t NODE_TIMEOUT_MS = 60000;
constexpr uint32_t HOST_TIMEOUT_MS = 15000;  // no image data while the radio waits for it
constexpr uint32_t LBT_MAX_MS = 1000;
constexpr int LBT_BUSY_DBM = -95;
constexpr uint32_t TX_TIMEOUT_MS = 500;      // a full frame is 41 ms at 50 kbps

// What the engine needs from the board. All calls return at once.
class Radio {
public:
  virtual ~Radio() {}
  virtual bool send(const uint8_t* frame, size_t len) = 0;   // starts a transmission
  virtual bool sendDone() = 0;                               // true once, then receiving again
  virtual void sendAbort() = 0;                              // the transmission never finished
  virtual int receive(uint8_t* buf, size_t cap, int8_t* rssi) = 0;   // 0 = nothing
  virtual int channelRssi() = 0;
  virtual uint32_t random(uint32_t min, uint32_t max) = 0;   // [min, max)
  // first MAC_LEN bytes of HMAC-SHA256(key, msg)
  virtual void hmac(const uint8_t key[TOKEN_LEN], const uint8_t* msg, size_t len, uint8_t out[MAC_LEN]) = 0;
};

struct Params {
  uint32_t target;              // node id, from its `start ldfu ota` reply
  uint8_t token[TOKEN_LEN];
  uint32_t size;                // image .bin, a multiple of 4
  uint32_t crc32;
  uint8_t sha256[SHA_LEN];
  uint8_t init[INIT_MAX];       // Nordic init packet (.dat)
  uint8_t init_len;
};

enum State : uint8_t {
  IDLE = 0, SCAN, START, ERASE, DATA, FINISH, FINISH_SILENT, ABORTING, DONE, FAILED,
};

enum Reason : uint8_t {
  NONE = 0,
  NO_ANSWER,      // START never answered
  NODE_STATUS,    // the node refused, see nodeStatus()
  NODE_LOST,      // no acknowledgement for NODE_TIMEOUT_MS
  HOST_TIMEOUT,   // the host stopped sending image data
  CANCELLED,
  OLD_PROTOCOL,   // bootloader speaks protocol 1 (token in clear)
  PROBABLY_DONE,  // FINISH unanswered and the node stopped beaconing
  STILL_BEACONS,  // FINISH unanswered and the node still beacons
  RADIO_ERROR,    // the radio could not be set up or a transmission never finished
};

struct Progress {
  uint16_t base, total;
  int8_t rssi, rrssi;           // the node at us, us at the node
  uint16_t board;
  uint32_t bl_version;
  uint8_t beacon_flags;
  uint32_t tx_frames, data_frames, tx_airtime_ms, elapsed_ms;
  uint16_t acks, timeouts;      // answers heard, waits for one that ran out
};

class Sender {
public:
  // false: nonsense parameters (size, init packet)
  bool begin(Radio* radio, const Params& p, uint32_t now);
  void loop(uint32_t now);
  void cancel();                // ABORT to the node, then FAILED/CANCELLED
  void stop(Reason why);        // end without ABORT: the node suspends and stays resumable

  bool active() const { return _state != IDLE && _state != DONE && _state != FAILED; }
  State state() const { return _state; }
  Reason reason() const { return _reason; }
  uint8_t nodeStatus() const { return _node_status; }
  Progress progress(uint32_t now) const;
  // true once after every change the host should hear about
  bool takeUpdate() { bool u = _update; _update = false; return u; }

  // Image bytes from the host, in order. have() = next offset expected,
  // limit() = offset the buffer can take up to. Returns bytes accepted,
  // -1 when `offset` is ahead of have() (the host must go back to have()).
  int feed(uint32_t offset, const uint8_t* data, size_t len);
  uint32_t have() const { return _have; }
  uint32_t limit() const;

private:
  enum Phase : uint8_t {
    P_WAIT,          // waiting until _timer, then _after
    P_LISTEN,        // SCAN, FINISH_SILENT
    P_LBT,           // channel check before _after
    P_TX,            // a control frame is on air
    P_ACK,           // waiting for its ACK
    P_FILL,          // DATA: waiting for the host to fill the window
    P_TX_WINDOW,     // DATA frames going out
  };
  struct Ack {
    uint8_t status, session;
    uint16_t base;
    uint32_t bitmap, hold_ms;
    int8_t rssi_remote, rssi;
    uint8_t nonce[NONCE_LEN];
  };

  void enter(State s);
  void fail(Reason why);
  void finish(bool ok, Reason why);
  void abortSession(Reason why, uint8_t node_status);
  void request(uint8_t type, uint32_t wait_ms);   // LBT, then the frame
  void listenBeforeTalk(Phase after);
  bool transmit(uint8_t type, uint16_t seq, const uint8_t* payload, size_t len);
  void sendRequest();
  void onFrame(const uint8_t* f, size_t n, int8_t rssi);
  void onBeacon(const uint8_t* f, size_t n, int8_t rssi);
  void onAck(const Ack& a);
  void onStartAck(const Ack& a);
  void onDataAck(const Ack& a);
  void onTimeout();
  void startTransfer();
  void nextWindow();
  void fillWindow();
  void sendNextData();
  void buildStart();
  void signStart();
  void takeBase(uint16_t base, uint32_t bitmap);
  uint32_t chunkEnd(uint32_t k) const;
  bool elapsed(uint32_t since, uint32_t ms) const { return _now - since >= ms; }

  Radio* _radio = nullptr;
  Params _p = {};
  State _state = IDLE;
  Reason _reason = NONE;
  uint8_t _node_status = ST_OK;
  Phase _phase = P_WAIT, _after = P_WAIT;
  bool _update = false;

  uint32_t _now = 0, _t0 = 0, _end = 0;
  uint32_t _timer = 0;        // start of the current wait
  uint32_t _wait = 0;         // its length
  uint32_t _ack_wait = 0;     // for the control frame being sent
  uint32_t _last_ack = 0;     // last ACK of the node
  uint32_t _last_data = 0;    // last image bytes taken from the host
  uint32_t _start_t0 = 0;     // first START of this round
  uint32_t _fill_t0 = 0;

  uint8_t _session = 0;
  uint16_t _ctl_seq = 0xF000, _wait_seq = 0;
  uint8_t _req_type = 0;
  unsigned _tries = 0;
  unsigned _start_round = 0;
  bool _cancel = false;

  bool _have_beacon = false;
  uint8_t _nonce[NONCE_LEN] = {};
  uint8_t _start[44 + INIT_MAX + MAC_LEN];
  size_t _start_len = 0;

  uint16_t _base = 0, _total = 0;
  uint32_t _bitmap = 0;
  uint32_t _have = 0;

  uint16_t _win[WINDOW];
  uint8_t _win_n = 0, _win_i = 0;

  int8_t _rssi = 0, _rrssi = 0;
  uint16_t _board = 0;
  uint32_t _bl_version = 0;
  uint8_t _beacon_flags = 0;
  uint32_t _tx_frames = 0, _data_frames = 0;
  uint16_t _acks = 0, _timeouts = 0;
  uint64_t _tx_air_us = 0;

  uint8_t _buf[BUF_LEN];   // ring, addressed by image offset % BUF_LEN
};

}  // namespace ldfu
