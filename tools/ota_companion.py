#!/usr/bin/env python3
"""Signed update of the local companion (docs/companion-fw-update.md).

Requires pyserial for USB or bleak for an already paired BLE peer.
Repeat the same command after disconnect to resume. No mesh commands.
"""
import argparse
import asyncio
import hashlib
import struct
import time
from contextlib import asynccontextmanager
from pathlib import Path

CMD = 0x71
INFO, BEGIN, DATA, STATUS, CANCEL, VERIFY, APPLY = range(7)
ERRORS = ("ok", "busy", "bad argument", "wrong state", "authentication",
          "offset", "space", "signature", "target", "base", "older or equal",
          "manifest", "payload hash", "image/patch", "battery", "storage/bootloader")


def error(n):
    return ERRORS[n] if n < len(ERRORS) else f"unknown error {n}"


def serial_reply(port, frame):
    port.write(struct.pack("<cH", b"<", len(frame)) + frame)
    end = time.monotonic() + 5
    while time.monotonic() < end:
        if port.read(1) != b">":
            continue
        header = port.read(2)
        if len(header) != 2:
            continue
        n = int.from_bytes(header, "little")
        if 0 < n <= 176:
            data = port.read(n)
            if data[:2] == frame[:2] and len(data) == n:
                return data
    raise TimeoutError("no update reply")


@asynccontextmanager
async def connect(args):
    if args.port:
        import serial
        with serial.Serial(args.port, 115200, timeout=0.5, write_timeout=5) as port:
            async def usb(frame):
                return await asyncio.to_thread(serial_reply, port, frame)
            yield usb
    else:
        from bleak import BleakClient

        async with BleakClient(args.ble) as client:
            suffix = "-b5a3-f393-e0a9-e50e24dcca9e"
            queue = asyncio.Queue()
            await client.start_notify("6e400003" + suffix,
                                      lambda _, data: queue.put_nowait(bytes(data)))

            async def ble(frame):
                await client.write_gatt_char("6e400002" + suffix, frame, response=True)
                while True:
                    data = await queue.get()
                    if data[:2] == frame[:2]:
                        return data
            yield ble


class Reply:
    def __init__(self, data, op):
        if len(data) not in (32, 144) or data[:2] != bytes([CMD, op]) or data[5] != 1:
            raise ValueError("invalid update reply or unsupported protocol")
        self.result, self.state, self.reason = data[2:5]
        if self.result not in (0, 1):
            if self.result == 14:
                raise ValueError("battery refused, check power supply. Only for a battery-free "
                                 "device on stable external power, retry with --confirm-external-power")
            raise ValueError(error(self.result))
        self.have, self.limit, self.total, self.id, self.mv, self.capacity = struct.unpack_from(
            "<III8sHI", data, 6)
        if op == INFO:
            if len(data) != 144:
                raise ValueError("short INFO")
            self.epoch, self.base, target, version, self.size, self.caps = struct.unpack_from(
                "<I32s48s20sII", data, 32)
            self.target = target.rstrip(b"\0")
            self.version = version.rstrip(b"\0")


async def update(exchange, args):
    async def request(op, body=b""):
        frame = bytes([CMD, op]) + body
        return Reply(await asyncio.wait_for(exchange(frame), 6), op)

    async def poll(op=STATUS):
        end = time.monotonic() + 195
        trial = False
        while time.monotonic() < end:
            status = await request(op)
            if status.state == 7 and not trial:
                print("trial boot, waiting for 60 s of receiver operation (180 s deadline)", flush=True)
                trial = True
            if not status.result and status.state not in (4, 5, 7):
                return status
            await asyncio.sleep(0.5)
        raise TimeoutError("still busy")

    if args.cancel:
        status = await request(CANCEL)
        if status.state == 7:
            raise ValueError("trial boot, wait for confirmation")
        if status.result or status.state:
            raise ValueError("busy, retry CANCEL after verification")
        print("cancelled")
        return
    info = await poll(INFO)
    print(info.target.decode(), info.version.decode(), info.epoch, info.base.hex(),
          f"{info.mv} mV, state {info.state}, {info.have}/{info.total}, {error(info.reason)}, "
          f"capacity {info.capacity}, caps {info.caps:#x}")
    if info.state == 6:  # APPLY accepted, restart not happened yet: info.base is still the old image
        raise ValueError("apply pending, the node is about to restart; run again in a few seconds")
    if not args.package:
        return
    data = args.package.read_bytes()
    if (len(data) <= 256 or len(data) > info.capacity or data[:4] != b"MCFW"
            or data[4] not in (1, 2) or data[5] != 2
            or int.from_bytes(data[12:16], "little") != len(data) - 256
            or hashlib.sha256(data[256:]).digest() != data[48:80]):
        raise ValueError("invalid or oversized package")
    if info.target != data[80:128].rstrip(b"\0"):
        raise ValueError("wrong target")
    if data[4] == 2 and info.base != data[160:192]:
        raise ValueError("wrong delta base")
    if args.apply and not args.downgrade and int.from_bytes(data[156:160], "little") <= info.epoch:
        raise ValueError("older or equal build requires --downgrade")
    ident = hashlib.sha256(data).digest()[:8]
    if info.state and (info.id != ident or info.total != len(data)):
        raise ValueError("another transfer, use --cancel first")
    if args.confirm_external_power:
        if not info.caps & 16 or info.state != 2 or info.reason != 14:
            raise ValueError("external power confirmation requires a supported device and "
                             "a previous battery refusal for this verified package")
        print("confirmed battery-free device on stable external power, skipping voltage checks")
    s = await request(BEGIN, struct.pack("<I8s", len(data), ident))
    retries = 0
    while True:
        if s.id != ident or s.total != len(data):
            raise ValueError("transfer changed, reconnect")
        if s.result or s.state in (4, 5):
            s = await poll()
        elif s.state == 3:
            raise ValueError(f"{error(s.reason)}, use --cancel before retry")
        elif s.state == 2:
            break
        elif s.state != 1:
            raise ValueError(f"unexpected state {s.state}")
        elif s.have == len(data):
            s = await request(VERIFY)
        elif s.have < s.limit <= min(s.have + 160, len(data)):
            old = s.have
            try:
                s = await request(DATA, struct.pack("<I", old) + data[old:s.limit])
            except TimeoutError:
                s = await poll()
            retries = retries + 1 if s.have <= old else 0
            if retries > 3:
                raise TimeoutError("no progress, reconnect to resume")
            if s.have // 16384 != old // 16384:
                print(f"{s.have}/{len(data)}")
        else:
            raise ValueError("bad receive window")
    print("verified", data[16:48].hex())
    if args.apply:
        flags = int(args.downgrade) | (int(args.confirm_external_power) << 1)
        s = await request(APPLY, bytes([flags]))
        if s.state != 6:
            raise ValueError(error(s.reason or s.result))
        print("apply scheduled, reconnect without a package, wait for trial confirmation "
              "(up to 180 s) and compare INFO with the verified hash")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    link = parser.add_mutually_exclusive_group(required=True)
    link.add_argument("--port")
    link.add_argument("--ble")
    parser.add_argument("package", nargs="?", type=Path)
    parser.add_argument("--apply", action="store_true")
    parser.add_argument("--downgrade", action="store_true")
    parser.add_argument("--confirm-external-power", action="store_true",
                        help="after battery refusal only, confirm no battery connected and "
                             "stable independent power throughout the update")
    parser.add_argument("--cancel", action="store_true")
    args = parser.parse_args()
    if (args.cancel and args.package or args.apply and not args.package
            or (args.downgrade or args.confirm_external_power) and not args.apply):
        parser.error("use --cancel alone, --apply with package, confirmation flags with --apply")

    async def run():
        async with connect(args) as exchange:
            await update(exchange, args)

    try:
        asyncio.run(run())
    except (TimeoutError, ValueError, OSError) as exc:
        raise SystemExit(str(exc) or "timeout, reconnect to resume") from exc


if __name__ == "__main__":
    main()
