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


def compile_host(tmp, public):
    for name in "Arduino Mesh Identity SHA256 esp_ota_ops esp_image_format esp_timer".split():
        (tmp / (name + ".h")).touch()
    lib = tmp / "ota.so"
    subprocess.run([
        "g++", "-shared", "-fPIC", "-std=c++17", "-O1", "-I", str(tmp),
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

    args = SimpleNamespace(package=tmp / "delta", apply=False, downgrade=False, cancel=False)
    asyncio.run(client.update(transport, args))
    assert not lib.chosen()
    lib.tick(0, 3600)
    cmd(6, b"\0", 14)
    lib.tick(0, 4000)
    cmd(6, b"\0")
    lib.tick(2000, 3600)
    for _ in range(4):
        lib.tick(100, 4000)
    assert cmd(3)[4] == 14 and not lib.chosen()
    cmd(4)
    assert cmd(3)[3] == 0
    print("authentication, flow control, resume through Python client, battery OK")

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
    cmd(6, b"\1")
    print("signature, target, base, damaged delta, size, readback and downgrade OK")

    def cli(line):
        lib.command(line.encode(), buf, 1)
        return buf.value

    def binary(data):
        n = lib.binary(data, len(data), buf)
        return buf.raw[:n]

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
