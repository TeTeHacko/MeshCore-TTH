"""Host tests. Run with Python 3.12+, cryptography, detools, g++ and OpenSSL headers."""
import asyncio
import binascii
import ctypes
import hashlib
import random
import struct
import subprocess
import sys
import tempfile
import zlib
from pathlib import Path
from types import SimpleNamespace

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
import ota_companion as client
import ota_pack as pack


def digest(data):
    return hashlib.sha256(data).digest()


def compile_host(tmp, public, delay=None):
    for name in "Arduino Mesh Identity SHA256 esp_ota_ops esp_image_format esp_timer".split():
        (tmp / (name + ".h")).touch()
    lib = tmp / ("ota.so" if delay is None else f"crash{delay}.so")
    flags = [] if delay is None else ["-DFW_OTA_TEST_CRASH=1"]
    if delay:
        flags.append(f"-DFW_OTA_TEST_CRASH_DELAY_S={delay}")
    subprocess.run([
        "g++", *flags, "-shared", "-fPIC", "-std=c++17", "-O1", "-I", str(tmp),
        "-I", str(ROOT / "src/helpers"), "-DFW_OTA=1", "-DESP32_PLATFORM",
        '-DFW_OTA_TARGET="test"', '-DFIRMWARE_VERSION="v1"', "-DFIRMWARE_BUILD_EPOCH=10",
        f'-DFW_OTA_PUBKEY="{public}"', str(Path(__file__).with_name("host.cpp")),
        str(ROOT / "src/helpers/FwPatch.cpp"), "-lcrypto", "-o", str(lib),
    ], check=True)
    return ctypes.CDLL(str(lib))


def tests(tmp, key, lib, real=None):
    rng = random.Random(7)
    base = b"\xe9" + bytes(11) + b"\x09\x00" + bytes(9) + b"\x01" + rng.randbytes(14600)
    raw = base[:4090] + rng.randbytes(632) + base[4132:]
    if real:
        base, raw = (Path(f).read_bytes() for f in real)
    patch = pack.make_delta(base, raw)
    full = zlib.compress(raw, 9, wbits=-15)

    def signed(blob=patch, fmt=2, epoch=11, target="test", source=base, dest=raw):
        img = pack.Image(dest, "v2", target, epoch)
        return pack.manifest(fmt, img, blob, digest(source) if fmt == 2 else bytes(32), str(key)) + blob

    delta = signed()
    whole = signed(full, 1)
    buf = ctypes.create_string_buffer(256)

    def reset(cut=0, flip=0):
        lib.reset(base, len(base), cut, flip)

    def frame(data, auth=1):
        n = lib.request(data, len(data), buf, auth)
        return buf.raw[:n]

    def cmd(op, body=b"", result=0):
        out = frame(bytes([0x71, op]) + body)
        assert out[2] == result, (op, out[:6])
        return out

    def begin(pkg):
        return struct.pack("<I8s", len(pkg), digest(pkg)[:8])

    def chunk(pkg, off, n):
        return struct.pack("<I", off) + pkg[off:off+n]

    def send(pkg, error=0):
        s = cmd(1, begin(pkg))
        while s[3] == 1:
            off, end = struct.unpack_from("<II", s, 6)
            if off == len(pkg):
                cmd(5)
                lib.tick(0, 4000)
                cmd(4, result=1)
                lib.tick(0, 4000)
                s = cmd(3)
                break
            assert end > off
            s = cmd(2, chunk(pkg, off, end - off))
            if s[3] == 4:
                lib.tick(0, 4000)
                s = cmd(3)
        assert not lib.chosen()
        if error:
            assert s[3] == 3 and s[4] == error, s[:6]
        else:
            assert s[3] == 2 and lib.matches(raw, len(raw)), s[:6]

    def apply():
        assert cmd(6, b"\0")[3] == 6
        assert not lib.chosen()
        lib.tick(2000, 4000)
        for _ in range(4):
            lib.tick(100, 4000)

    if real:
        for pkg in (delta, whole):
            reset()
            send(pkg)
            apply()
            assert lib.chosen()
        print(f"real image OK, {len(raw)} bytes, delta {len(delta)}, full {len(whole)}")
        return

    reset()
    for op in range(7):
        assert frame(bytes([0x71, op]), 0)[2] == 4
    cmd(1, struct.pack("<I8s", 2**32-1, bytes(8)), 6)
    cmd(1, begin(delta))
    cmd(2, chunk(delta, 160, 96), 5)
    cmd(2, chunk(delta, 0, 160))
    cmd(2, chunk(delta, 0, 160))
    cmd(2, chunk(delta, 128, 96), 5)
    cmd(2, chunk(whole, 0, 160), 5)
    cmd(1, begin(whole), 3)
    assert int.from_bytes(cmd(1, begin(delta))[6:10], "little") == 160
    (tmp / "delta").write_bytes(delta)

    async def transport(data):
        lib.tick(1, 4000)
        return frame(data)

    args = SimpleNamespace(package=tmp / "delta", apply=False, downgrade=False, cancel=False,
                           confirm_external_power=False)
    asyncio.run(client.update(transport, args))
    assert not lib.chosen()
    lib.tick(0, 3600)
    cmd(6, b"\2", 3)
    cmd(6, b"\4", 2)
    assert cmd(6, b"\0", 14)[4] == 14
    lib.tick(0, 4000)
    cmd(6, b"\0")
    lib.tick(2000, 3600)
    for _ in range(4):
        lib.tick(100, 4000)
    assert cmd(3)[4] == 14 and not lib.chosen()
    cmd(4)
    assert cmd(3)[3] == 0
    reset()
    send(delta)
    lib.tick(0, 0)
    assert cmd(0)[140] & 16
    cmd(6, b"\2", 3)  # refusal for a cancelled package does not carry over
    cmd(6, b"\0", 14)
    assert frame(b"\x71\x06\x02", 0)[2] == 4

    async def charger(data):
        lib.tick(1, 0)
        return frame(data)

    args.apply = args.confirm_external_power = True
    asyncio.run(client.update(charger, args))
    lib.tick(2000, 0)
    for _ in range(4):
        lib.tick(100, 0)
    assert lib.chosen()
    print("authentication, flow control, resume, battery and explicit external power OK")

    for bad, code in (
        (delta[:192] + bytes(64) + patch, 7), (signed(target="other"), 8),
        (signed(source=b"wrong"), 9), (delta[:-1] + bytes([delta[-1] ^ 1]), 12),
        (signed(b"bad patch"), 13), (signed(dest=bytes(pack.ESP_SLOT+1)), 6),
        (signed(dest=bytes(len(raw))), 13),
    ):
        reset()
        send(bad, code)
    reset(flip=1)
    send(delta, 13)
    reset()
    send(signed(epoch=10))
    cmd(6, b"\0", 10)
    lib.tick(0, 0)
    cmd(6, b"\1", 14)
    cmd(6, b"\2", 10)
    cmd(6, b"\3")
    print("signature, target, base, damaged delta, size, readback and downgrade OK")

    def cli(line):
        lib.command(line.encode(), buf, 1)
        return buf.value

    def binary(data):
        n = lib.binary(data, len(data), buf)
        return buf.raw[:n]

    reset()
    lib.startTrial()
    assert lib.awake()
    for op in range(7):
        reply = cmd(op, begin(delta) if op == 1 else b"", 1)
        assert reply[3] == 7 and reply[28:32] == bytes(4)
        if op == 0:
            assert reply[36:68] == digest(base) and not reply[140]
    assert b"trial boot" in cli("fw status") and b"trial boot" in cli("fw begin 512")
    assert lib.sample(0, 1) == 1
    for second in range(1, 60):
        assert lib.sample(1000, int(second not in (30, 31))) == 1

    async def trial_status(data):
        reply = frame(data)
        lib.sample(1000, 1)
        return reply

    asyncio.run(client.update(trial_status, SimpleNamespace(cancel=False, package=None)))
    assert not lib.awake() and cmd(0)[3] == 0
    cmd(1, begin(delta))
    for stalled in (True, False):
        reset()
        lib.startTrial()
        for _ in range(55):
            assert lib.sample(1000, 1) == 1
        if stalled:
            assert lib.sample(3000, 1) == 1
        else:
            for _ in range(4):
                assert lib.sample(1000, 0) == 1
        assert lib.sample(0, 1) == 1
        for _ in range(59):
            assert lib.sample(1000, 1) == 1
        assert lib.sample(1000, 1) == 2
    reset()
    lib.startTrial()
    assert lib.sample(179999, 0) == 1 and lib.sample(1, 0) == 3
    print("trial INFO/STATUS and busy, brief TX, loop stall, RX loss and 180 s reset OK")

    reset()
    cli("fw begin 512")
    assert lib.awake()
    lib.tick(30001, 4000)
    assert not lib.awake()
    binary(b"\xf0m")
    assert lib.awake()
    cli("fw abort")
    assert not lib.awake()
    for pkg, expected in ((whole, b"full image"), (signed(epoch=9), b"not newer"), (delta, b"ready")):
        reset()
        assert cli("fw begin 57345").startswith(b"ERR")
        assert cli(f"fw begin {len(pkg)} 42").startswith(b"OK")
        for off in [128, 128, 0, *range(256, len(pkg), 128)]:
            data = pkg[off:off+128]
            head = struct.pack("<HIB", 42, off, len(data))
            crc = binascii.crc_hqx(head + data, 65535)
            binary(b"\xf0w" + head + struct.pack("<H", crc) + data)
            lib.tick(1, 4000)
        if expected == b"ready":
            assert binary(b"\xf0m")[3:5] == bytes(2)
            cli("fw verify")
            lib.tick(1, 4000)
            lib.tick(1, 4000)
            assert cli("fw apply force").startswith(b"ERR")
        assert expected in cli("fw status"), cli("fw status")
    print("mesh binary chunks, duplicates, gaps, full and older rejection OK")

    for pkg in (whole, delta):
        reset()
        send(pkg)
        count = lib.steps()
        apply()
        assert lib.chosen() and lib.boot(1, 0) == 2
        for cut in range(1, count+4):
            reset(cut)
            send(pkg, 13 if cut <= count else 0)
            if cut > count:
                apply()
            if cut == count+3:
                assert lib.chosen() and lib.boot(1, 0) == 3
            else:
                assert not lib.chosen()
        for rx, crash in ((0, 0), (1, 1)):
            reset()
            send(pkg)
            apply()
            assert lib.boot(rx, crash) == 3
        print(f"format {pkg[4]} all {count+3} fault points, trial, crash, RX timeout OK")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as name:
        tmp = Path(name)
        key = tmp / "key"
        pack.cmd_keygen(SimpleNamespace(key=key))
        lib = compile_host(tmp, pack.pub_hex(pack.load_key(key)))
        if sys.argv[1:2] == ["--bootloader-dir"]:
            # Use PlatformIO's actual esptool and its Python dependencies.
            pio = Path.home() / ".platformio"
            subprocess.run([pio / "penv/bin/python", Path(__file__).with_name("bootloader.py"),
                            tmp / "ota.so", sys.argv[2], pio / "packages/tool-esptoolpy"], check=True)
        else:
            tests(tmp, key, lib, sys.argv[1:] or None)
            if len(sys.argv) == 1:
                for delay in (0, 10, 45):
                    crash = compile_host(tmp, pack.pub_hex(pack.load_key(key)), delay)
                    crash.reset(b"A", 1, 0, 0)
                    crash.startTrial()
                    for _ in range(delay):
                        assert crash.sample(999, 1) == 1
                    assert crash.sample(delay, 1) == 3 and crash.panicCount() == 1
                print("trial-only panic at 0, 10 and 45 s OK")
