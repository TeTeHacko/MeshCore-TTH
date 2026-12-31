#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Send a firmware image to an LDFU node through a MeshCore companion.

The companion needs a WITH_LDFU_SENDER build (docs/ldfu-companion.md). First
put the node into radio DFU (`start ldfu ota`, console or remote admin); its
reply names the node id and the session token.

    ldfu_send.py --port /dev/serial/by-id/usb-... --reply-file reply.txt fw.zip
    LDFU_TOKEN=... ldfu_send.py --ble AA:BB:CC:DD:EE:FF --target 1A2B3C4D fw.zip
    ldfu_send.py --port /dev/serial/by-id/usb-... --status

fw.zip is the DFU package of the node's firmware (adafruit-nrfutil genpkg).
--reply-file holds the node's reply ("OK: LDFU id 1A2B3C4D f 869.525 token
...") and gives id, frequency and token at once; '-' reads it from stdin. The
token is never printed. Ctrl-C cancels the session (the node then waits in
radio DFU for a new START).

A BLE companion must be paired first (tools/ble_pair.py).
"""
from __future__ import annotations

import argparse
import asyncio
import hashlib
import json
import os
import re
import signal
import struct
import sys
import time
import zipfile
import zlib
from typing import Callable, NamedTuple

CMD_LDFU = 0x70
RESP_LDFU = 0x70
PUSH_LDFU = 0xB0
RESP_ERR = 1

SUB_BEGIN, SUB_DATA, SUB_STATUS, SUB_CANCEL = 1, 2, 3, 4

RESULTS = ["ok", "busy", "bad argument", "no session", "transport not authenticated", "offset"]
STATES = ["idle", "scan", "start", "erase", "data", "finish", "finish-silent", "abort", "done", "failed"]
REASONS = [
    "", "no answer to START", "node refused", "node lost", "host stopped sending", "cancelled",
    "bootloader too old", "no answer to FINISH, probably updated", "no answer to FINISH, node still beacons",
    "radio error",
]
NODE_STATUS = [
    "OK", "BUSY_ERASE", "BAD_TOKEN", "BAD_STATE", "BAD_PARAM", "TOO_LARGE",
    "DFU_ERROR", "INCOMPLETE", "BAD_CRC", "INVALID_IMAGE",
]
DONE, FAILED = STATES.index("done"), STATES.index("failed")
RESULT_OFFSET = RESULTS.index("offset")

INIT_MAX = 116       # the signed init packet of a locked bootloader; a plain one has 14 bytes
DATA_MAX = 170       # MAX_FRAME_SIZE 176 - command, subcommand, offset
IN_FLIGHT = 8        # DATA frames sent and not yet answered
NUS_RX = "6e400002-b5a3-f393-e0a9-e50e24dcca9e"  # write  (host -> node)
NUS_TX = "6e400003-b5a3-f393-e0a9-e50e24dcca9e"  # notify (node -> host)


def _name(table: list[str], i: int) -> str:
    return table[i] if i < len(table) else str(i)


class Image(NamedTuple):
    data: bytes      # application .bin
    init: bytes      # Nordic init packet .dat


class Status(NamedTuple):
    push: bool
    sub: int
    result: int
    state: int
    reason: int
    node_status: int
    have: int
    limit: int
    base: int
    total: int
    rssi: int
    rrssi: int
    board: int
    bl_version: int
    beacon_flags: int
    tx_frames: int
    data_frames: int
    airtime_ms: int
    elapsed_ms: int
    acks: int
    timeouts: int

    @property
    def over(self) -> bool:
        return self.state in (DONE, FAILED)

    def describe(self) -> str:
        text = _name(STATES, self.state)
        if self.reason:
            text += f": {_name(REASONS, self.reason)}"
        if self.reason == REASONS.index("node refused"):
            text += f" ({_name(NODE_STATUS, self.node_status)})"
        return text


_STATUS = struct.Struct("<6BIIHHbbHIBIIIIHH")


def parse_status(frame: bytes) -> Status | None:
    if len(frame) != _STATUS.size or frame[0] not in (RESP_LDFU, PUSH_LDFU):
        return None
    v = _STATUS.unpack(frame)
    return Status(v[0] == PUSH_LDFU, *v[1:])


def load_dfu_zip(path: str) -> Image:
    with zipfile.ZipFile(path) as z:
        app = json.loads(z.read("manifest.json"))["manifest"].get("application")
        if not app:
            raise ValueError(f"{path}: no application image (a bootloader package?)")
        data, init = z.read(app["bin_file"]), z.read(app["dat_file"])
    if not data or len(data) % 4:
        raise ValueError(f"{path}: image size {len(data)} is not a multiple of 4")
    if not 0 < len(init) <= INIT_MAX:
        raise ValueError(f"{path}: init packet of {len(init)} bytes")
    return Image(data, init)


def parse_node_reply(text: str) -> tuple[int, int, bytes]:
    """(node id, frequency in Hz, token) from the reply to `start ldfu ota`."""
    m = re.search(r"LDFU id ([0-9A-Fa-f]{8}) f (\d+(?:\.\d+)?) token ([0-9A-Fa-f]{16})", text)
    if not m:
        raise ValueError("not a `start ldfu ota` reply")
    return int(m[1], 16), round(float(m[2]) * 1e6), bytes.fromhex(m[3])


def begin_frame(image: Image, target: int, freq_hz: int, token: bytes) -> bytes:
    if len(token) != 8:
        raise ValueError("the token is 16 hex digits")
    return (
        struct.pack("<BBBII", CMD_LDFU, SUB_BEGIN, 0, freq_hz, target)
        + token
        + struct.pack("<II", len(image.data), zlib.crc32(image.data))
        + hashlib.sha256(image.data).digest()
        + bytes([len(image.init)])
        + image.init
    )


def data_frame(image: Image, offset: int, length: int) -> bytes:
    return struct.pack("<BBI", CMD_LDFU, SUB_DATA, offset) + image.data[offset:offset + length]


class Feeder:
    """Which part of the image goes next: from `have`, never past `limit`,
    a few frames ahead of the replies (docs/ldfu-companion.md)."""

    def __init__(self, size: int, chunk: int = DATA_MAX, window: int = IN_FLIGHT):
        self.size, self.chunk, self.window = size, chunk, window
        self.have = self.limit = self.sent = self.in_flight = 0
        self._rewound_at = -1
        self.rewinds = 0

    def on_status(self, st: Status) -> None:
        if not st.push and st.sub == SUB_DATA:
            self.in_flight = max(0, self.in_flight - 1)
        self.have, self.limit = st.have, st.limit
        # a frame was lost: go back once, the replies to the frames behind it say the same
        if st.result == RESULT_OFFSET and st.have != self._rewound_at:
            self.sent = self._rewound_at = st.have
            self.rewinds += 1
        self.sent = max(self.sent, st.have)   # a resumed session starts further on

    def next_frames(self) -> list[tuple[int, int]]:
        out = []
        end = min(self.limit, self.size)
        while self.in_flight < self.window and self.sent < end:
            n = min(self.chunk, end - self.sent)
            out.append((self.sent, n))
            self.sent += n
            self.in_flight += 1
        return out

    def stalled(self) -> None:
        """No reply for a while: send again from what the companion has."""
        if self.sent > self.have:
            self.rewinds += 1
        self.sent, self.in_flight, self._rewound_at = self.have, 0, -1


class SerialTransport:
    """USB companion protocol: '<' len16 payload out, '>' len16 payload in."""

    def __init__(self, port: str):
        self.port = port
        self.buf = b""
        self.data_max = DATA_MAX

    async def open(self) -> None:
        import serial

        self.s = serial.Serial()
        self.s.port, self.s.baudrate, self.s.timeout = self.port, 115200, 0
        self.s.write_timeout = 2
        self.s.dtr = True
        self.s.open()
        await asyncio.sleep(0.1)
        self.s.reset_input_buffer()

    async def send(self, payload: bytes) -> None:
        self.s.write(b"<" + struct.pack("<H", len(payload)) + payload)

    async def recv(self, timeout: float) -> bytes | None:
        end = time.monotonic() + timeout
        while True:
            start = self.buf.find(b">")
            if start >= 0 and len(self.buf) >= start + 3:
                n = struct.unpack_from("<H", self.buf, start + 1)[0]
                if n > 176:   # not a frame header
                    self.buf = self.buf[start + 1:]
                    continue
                if len(self.buf) >= start + 3 + n:
                    frame = self.buf[start + 3:start + 3 + n]
                    self.buf = self.buf[start + 3 + n:]
                    return frame
            got = self.s.read(4096)
            if got:
                self.buf += got
            elif time.monotonic() >= end:
                return None
            else:
                await asyncio.sleep(0.003)

    async def close(self) -> None:
        self.s.close()


class BleTransport:
    """Companion protocol over the Nordic UART service: one frame per write."""

    def __init__(self, address: str):
        self.address = address
        self.queue: asyncio.Queue[bytes] = asyncio.Queue()
        self.data_max = DATA_MAX

    async def open(self) -> None:
        from bleak import BleakClient, BleakScanner

        last: Exception | None = None
        for attempt in range(4):
            try:
                dev = await BleakScanner.find_device_by_address(self.address, timeout=15)
                if dev is None:
                    raise RuntimeError("not advertising (already connected?)")
                self.client = BleakClient(dev, timeout=30)
                await self.client.connect()
                break
            except Exception as e:  # noqa: BLE001
                last = e
                print(f"BLE connect {attempt + 1}: {type(e).__name__}: {e}", file=sys.stderr)
                await asyncio.sleep(3)
        else:
            raise SystemExit(f"cannot connect to {self.address}: {last}")
        acquire = getattr(getattr(self.client, "_backend", None), "_acquire_mtu", None)
        if acquire:
            await acquire()   # BlueZ reports 23 until asked
        self.mtu = self.client.mtu_size
        self.data_max = max(1, min(DATA_MAX, self.mtu - 3 - 6))
        if self.mtu - 3 < 120:
            raise SystemExit(f"BLE MTU {self.mtu} is too small for BEGIN")
        await self.client.start_notify(NUS_TX, lambda _h, d: self.queue.put_nowait(bytes(d)))

    async def send(self, payload: bytes) -> None:
        if len(payload) > self.mtu - 3:   # BEGIN with a signed init packet: 176 bytes
            raise SystemExit(f"BLE MTU {self.mtu} is too small for {len(payload)} bytes")
        await self.client.write_gatt_char(NUS_RX, payload, response=False)

    async def recv(self, timeout: float) -> bytes | None:
        try:
            return await asyncio.wait_for(self.queue.get(), timeout)
        except asyncio.TimeoutError:
            return None

    async def close(self) -> None:
        await self.client.disconnect()


class Unsupported(RuntimeError):
    pass


async def command(link, frame: bytes, timeout: float = 3.0, tries: int = 3) -> Status:
    """Send a command and wait for its status reply."""
    for _ in range(tries):
        await link.send(frame)
        end = time.monotonic() + timeout
        while time.monotonic() < end:
            got = await link.recv(end - time.monotonic())
            if got is None:
                break
            if len(got) == 2 and got[0] == RESP_ERR and got[1] == 1:
                raise Unsupported("this companion has no LDFU sender (WITH_LDFU_SENDER)")
            st = parse_status(got)
            if st and not st.push and st.sub == frame[1]:
                return st
    raise TimeoutError("no reply from the companion")


# A hook sees every status while a session runs and may return "cancel" (send
# CANCEL), "drop" (leave at once, as a host that disappears) or "reboot" (reset
# the companion, then leave). Used to test what the companion does then.
Hook = Callable[[Status], "str | None"]


async def transfer(link, image: Image, target: int, freq_hz: int, token: bytes,
                   hook: Hook | None = None, say: Callable[[str], None] = print,
                   cancel: asyncio.Event | None = None) -> Status | None:
    """Run one session. Returns the final status, None when a hook left early."""
    st = await command(link, begin_frame(image, target, freq_hz, token))
    if st.result:
        raise RuntimeError(f"BEGIN: {_name(RESULTS, st.result)}")
    feed = Feeder(len(image.data), chunk=link.data_max)
    t0 = heard = polled = fed = time.monotonic()
    state, shown = -1, t0
    asked_cancel = False
    while True:
        for offset, n in feed.next_frames():
            await link.send(data_frame(image, offset, n))
            fed = time.monotonic()
        got = await link.recv(0.05)
        now = time.monotonic()
        new = parse_status(got) if got else None
        if new:
            st, heard = new, now
            if st.have > feed.have or (not st.push and st.sub == SUB_DATA):
                fed = now
            feed.on_status(st)
            if st.state != state or now - shown >= 10:   # progress every 10 s, also a slow one
                state, shown = st.state, now
                say(f"[{now - t0:6.1f} s] {st.describe()}  chunk {st.base}/{st.total}, "
                    f"{st.timeouts} of {st.acks + st.timeouts} answers missed, rssi {st.rssi}/{st.rrssi} dBm")
            if st.over:
                return st
            action = hook(st) if hook else None
            if action == "drop":
                say(f"[{now - t0:6.1f} s] leaving (test)")
                return None
            if action == "reboot":
                say(f"[{now - t0:6.1f} s] CMD_REBOOT (test)")
                await link.send(bytes([19]) + b"reboot")
                await asyncio.sleep(0.5)
                return None
            if action == "cancel":
                cancel = cancel or asyncio.Event()
                cancel.set()
        if cancel and cancel.is_set() and not asked_cancel:
            asked_cancel = True
            say(f"[{now - t0:6.1f} s] CANCEL")
            await link.send(bytes([CMD_LDFU, SUB_CANCEL]))
        # DATA or its reply got lost: the pushes go on, so silence does not show it
        if feed.sent > feed.have and now - fed > 1.0:
            fed = now
            feed.stalled()
        # STATUS keeps the session when there is nothing to send
        if now - heard > 1.0 and now - polled > 1.0:
            polled = now
            await link.send(bytes([CMD_LDFU, SUB_STATUS]))
        if now - heard > 30:
            raise TimeoutError("the companion stopped answering")


def summary(st: Status, size: int, seconds: float) -> str:
    return (
        f"{st.describe()}\n"
        f"  {size} B in {seconds:.1f} s (companion: {st.elapsed_ms / 1000:.1f} s)\n"
        f"  data frames {st.data_frames} for {st.total} chunks, all frames {st.tx_frames}, "
        f"own air time {st.airtime_ms / 1000:.1f} s\n"
        f"  answers heard {st.acks}, waits that ran out {st.timeouts}\n"
        f"  node: board {st.board}, bootloader {st.bl_version >> 16}.{(st.bl_version >> 8) & 255}."
        f"{st.bl_version & 255}, rssi {st.rssi}/{st.rrssi} dBm"
    )


async def amain(a: argparse.Namespace) -> int:
    link = SerialTransport(a.port) if a.port else BleTransport(a.ble)
    target, freq, token = a.target, round(a.freq * 1e6), b""
    image = None
    if a.fw:
        image = load_dfu_zip(a.fw)
        if a.reply_file:
            text = sys.stdin.read() if a.reply_file == "-" else open(a.reply_file).read()
            target, freq, token = parse_node_reply(text)
        else:
            raw = open(a.token_file).read() if a.token_file else os.environ.get("LDFU_TOKEN", "")
            token = bytes.fromhex(raw.strip()) if raw.strip() else bytes(8)
        if target is None:
            raise SystemExit("--target or --reply-file is needed")
    await link.open()
    try:
        if a.cancel:
            st = await command(link, bytes([CMD_LDFU, SUB_CANCEL]))
            print(_name(RESULTS, st.result), "-", st.describe())
            return 1 if st.result else 0
        if a.status or not image:
            st = await command(link, bytes([CMD_LDFU, SUB_STATUS]))
            print(summary(st, st.have, st.elapsed_ms / 1000))
            return 0
        cancel = asyncio.Event()
        asyncio.get_running_loop().add_signal_handler(signal.SIGINT, cancel.set)
        print(f"{a.fw}: {len(image.data)} B to {target:08X} at {freq / 1e6:.3f} MHz")
        t0 = time.monotonic()
        final = await transfer(link, image, target, freq, token, cancel=cancel)
        assert final is not None   # only a test hook leaves early
        print(summary(final, len(image.data), time.monotonic() - t0))
        return 0 if final.state == DONE else 1
    finally:
        await link.close()


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    how = ap.add_mutually_exclusive_group(required=True)
    how.add_argument("--port", help="USB companion (/dev/serial/by-id/...)")
    how.add_argument("--ble", metavar="MAC", help="BLE companion")
    ap.add_argument("fw", nargs="?", help="DFU package (.zip) of the node's firmware")
    ap.add_argument("--target", type=lambda s: int(s, 16), help="node id (8 hex digits)")
    ap.add_argument("--freq", type=float, default=869.525, help="MHz (default %(default)s)")
    ap.add_argument("--token-file", help="file with the token; otherwise $LDFU_TOKEN, none = no token")
    ap.add_argument("--reply-file", help="the node's reply to `start ldfu ota` ('-' = stdin)")
    ap.add_argument("--status", action="store_true", help="show the companion's session")
    ap.add_argument("--cancel", action="store_true", help="cancel the running session")
    a = ap.parse_args()
    try:
        return asyncio.run(amain(a))
    except (Unsupported, TimeoutError, RuntimeError, ValueError, OSError) as e:
        print(f"error: {e}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
