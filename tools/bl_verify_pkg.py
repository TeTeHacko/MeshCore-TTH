#!/usr/bin/env python3
"""Check a DFU zip the way the signed (SIGNED_FW) Adafruit bootloader will.

usage: bl_verify_pkg.py <package.zip> [key-file]

key-file  X||Y hex of the P-256 public key (default: tools/bl_allowed_key)

Mirrors src/dfu_init.c of adafruit/Adafruit_nRF52_Bootloader (>= 0.10.0):
device type 0x0052, the extended init packet marked ECDS (2), the ECDSA P-256
signature (r||s) over SHA-256 of the init packet up to and including the
image length and hash, and that length/hash against the image itself. Exit 0
only when the bootloader would take it -- so a package that a locked node
would refuse after the transfer is caught before it is published or sent.

An application package, or a SoftDevice + bootloader one (the bootloader's own
update), which must also carry device revision 52840.
"""
import sys

if len(sys.argv) < 2 or sys.argv[1] in ("-h", "--help"):
    print(__doc__.strip())
    sys.exit(0)

import hashlib
import json
import os
import struct
import zipfile

from ecdsa import BadSignatureError, NIST256p, VerifyingKey
from ecdsa.util import sigdecode_string

ADAFRUIT_DEVICE_TYPE = 0x0052
ADAFRUIT_DEV_REV = 52840  # nRF52840; required for SoftDevice / bootloader images
USES_ECDS = 2
EXT_SIGNED_LEN = 40  # identifier + image length + sha256


def fail(msg):
    print(f"REFUSED: {msg}")
    sys.exit(1)


def load_key(path):
    with open(path) as f:
        lines = [ln.strip() for ln in f if ln.strip() and not ln.startswith("#")]
    raw = bytes.fromhex(lines[0])
    if len(raw) != 64:
        fail(f"{path}: expected 64 bytes (X||Y), got {len(raw)}")
    return VerifyingKey.from_string(raw, curve=NIST256p)


def main():
    pkg = sys.argv[1]
    keyfile = sys.argv[2] if len(sys.argv) > 2 else os.path.join(os.path.dirname(__file__), "bl_allowed_key")
    vk = load_key(keyfile)
    with zipfile.ZipFile(pkg) as z:
        man = json.loads(z.read("manifest.json"))["manifest"]
        kinds = [k for k in ("application", "softdevice_bootloader", "bootloader", "softdevice") if k in man]
        if len(kinds) != 1:
            fail(f"expected one image, manifest has {sorted(man)}")
        kind = kinds[0]
        img = man[kind]
        init = z.read(img["dat_file"])
        image = z.read(img["bin_file"])

    # dfu_init_packet_t: device_type, device_rev, app_version, softdevice_len, softdevice[]
    if len(init) < 10:
        fail("init packet too short")
    dev_type, dev_rev, _app_ver, sd_len = struct.unpack_from("<HHIH", init, 0)
    if dev_type != ADAFRUIT_DEVICE_TYPE:
        fail(f"device type 0x{dev_type:04x}, the bootloader wants 0x{ADAFRUIT_DEVICE_TYPE:04x}")
    if kind != "application" and dev_rev != ADAFRUIT_DEV_REV:
        fail(f"{kind}: device revision {dev_rev}, the bootloader wants {ADAFRUIT_DEV_REV}")
    ext_start = 10 + 2 * sd_len
    ext = init[ext_start:]
    if len(ext) < EXT_SIGNED_LEN + 64:
        fail(f"extended init packet {len(ext)} B: not signed (plain CRC package?)")
    ident, img_len = struct.unpack_from("<II", ext, 0)
    if ident != USES_ECDS:
        fail(f"extended packet identifier {ident}, the bootloader wants {USES_ECDS} (ECDS)")
    signed = init[: ext_start + EXT_SIGNED_LEN]
    sig = ext[EXT_SIGNED_LEN : EXT_SIGNED_LEN + 64]
    try:
        vk.verify(sig, signed, hashfunc=hashlib.sha256, sigdecode=sigdecode_string)
    except BadSignatureError:
        fail(f"signature does not match {keyfile}")
    if img_len != len(image):
        fail(f"image is {len(image)} B, the signed init packet says {img_len}")
    if hashlib.sha256(image).digest() != ext[8:40]:
        fail("image sha256 does not match the signed init packet")
    print(f"OK: {os.path.basename(pkg)} ({kind}) signed by {os.path.basename(keyfile)}, image {len(image)} B")


if __name__ == "__main__":
    main()
