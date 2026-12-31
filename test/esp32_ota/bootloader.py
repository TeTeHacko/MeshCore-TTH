"""Offline only. Exercise the installed esptool's image transform and the firmware check."""
import ctypes
import hashlib
import sys
from pathlib import Path
from types import SimpleNamespace

sys.path.insert(0, sys.argv[3])
from esptool import CHIP_DEFS
from esptool.cmds import _update_image_flash_params

lib = ctypes.CDLL(sys.argv[1])
check = lib.checkBootloader
check.argtypes = [ctypes.c_char_p, ctypes.c_size_t]
build = Path(sys.argv[2])
boot = (build / "bootloader.bin").read_bytes()
merged = (build / "firmware-merged.bin").read_bytes()


def transform(data, mode, freq, size):
    args = SimpleNamespace(chip="esp32s3", flash_mode=mode, flash_freq=freq, flash_size=size)
    return _update_image_flash_params(CHIP_DEFS[args.chip], 0, args, data)


direct = transform(boot, "dio", "80m", "8MB")
assert transform(boot, "qio", "80m", "8MB") == merged[:len(boot)]
# Web Custom Firmware and flash-wipe both use keep/keep/keep at zero.
assert transform(merged, "keep", "keep", "keep") == merged
for data in (direct, merged[:len(boot)]):
    assert len(data) == 15104 and data[:4].hex() == "e903023f" and data[23] == 1
    assert hashlib.sha256(data[:-32]).digest() == data[-32:]
    assert check(data, len(data))
    print(data[:4].hex(), hashlib.sha256(data).hexdigest())
assert not check(boot, len(boot) - 1)
for offset in (2, 3, 5000):
    foreign = bytearray(boot[:-32])
    foreign[offset] ^= 1
    foreign.extend(hashlib.sha256(foreign).digest())
    assert not check(bytes(foreign), len(foreign))
assert not check(boot[:-1] + bytes([boot[-1] ^ 1]), len(boot))
print("direct, merged, truncated, foreign header/code with valid trailer, damaged digest OK")
