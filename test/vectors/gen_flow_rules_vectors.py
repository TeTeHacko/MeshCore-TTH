#!/usr/bin/env python3
"""Reference implementation + generator of test/vectors/flow_rules_vectors.json.

Canonical serialization and CRC of `filter flow` rule sets (see
src/helpers/FlowRules.h). The firmware test (test/test_flow_rules) hard-codes
the same cases and expected CRCs; keep the two in step. `--check` verifies that
the JSON on disk is what this script would write.
"""
import json
import pathlib
import sys

MODE = {"block": 0, "throttle": 1, "dry": 2}


def crc16_ccitt_false(data: bytes) -> int:
    crc = 0xFFFF
    for b in data:
        crc ^= b << 8
        for _ in range(8):
            crc = ((crc << 1) ^ 0x1021) & 0xFFFF if crc & 0x8000 else (crc << 1) & 0xFFFF
    return crc


def sort_key(e):
    # kind as ASCII letter, key bytewise, shorter first on a common prefix
    return (ord(e["kind"]), bytes.fromhex(e["key"]))


def canonical(e) -> bytes:
    key = bytes.fromhex(e["key"])
    secs = e.get("secs", 0) if e["mode"] == "throttle" else 0
    return (
        e["kind"].encode()
        + bytes([len(key)])
        + key
        + bytes([MODE[e["mode"]]])
        + secs.to_bytes(2, "big")
        + e.get("expires", 0).to_bytes(4, "big")
    )


def rules_crc16(entries, auto: bool):
    sel = sorted((e for e in entries if bool(e.get("auto", False)) == auto), key=sort_key)
    blob = b"".join(canonical(e) for e in sel)
    return len(sel), blob.hex(), f"{crc16_ccitt_false(blob):04X}"


CASES = [
    ("empty", []),
    ("one_static_channel", [{"kind": "c", "key": "43", "mode": "block"}]),
    (
        "insertion_order_does_not_matter",
        [
            {"kind": "p", "key": "c420", "mode": "block"},
            {"kind": "c", "key": "43", "mode": "throttle", "secs": 60},
            {"kind": "a", "key": "11223344", "mode": "dry"},
            {"kind": "r", "key": "1a2b", "mode": "block"},
            {"kind": "r", "key": "1a2b3c4d", "mode": "block"},
            {"kind": "n", "key": "99", "mode": "block"},
        ],
    ),
    (
        "auto_and_static_sets",
        [
            {"kind": "c", "key": "2e", "mode": "throttle", "secs": 300},
            {"kind": "r", "key": "8b2c", "mode": "block", "auto": True, "expires": 1800000000},
            {"kind": "r", "key": "8b2c02f8", "mode": "dry", "auto": True, "expires": 1800003600},
            {"kind": "p", "key": "5f14c420", "mode": "block"},
        ],
    ),
    (
        "r_three_byte_src_hop_any_dest",
        [
            {"kind": "r", "key": "2cf8bf", "mode": "block", "auto": True, "expires": 1800000000},
            {"kind": "r", "key": "8b2c", "mode": "throttle", "secs": 120},
            {"kind": "r", "key": "2cec10", "mode": "dry"},
            {"kind": "r", "key": "8b2cf8bf", "mode": "block"},
        ],
    ),
]


def build():
    out = {
        "crc16": {
            "name": "CRC-16/CCITT-FALSE",
            "poly": "1021",
            "init": "FFFF",
            "check_123456789": f"{crc16_ccitt_false(b'123456789'):04X}",
        },
        "cases": [],
    }
    for name, entries in CASES:
        ca, ha, ra = rules_crc16(entries, True)
        cs, hs, rs = rules_crc16(entries, False)
        out["cases"].append(
            {
                "name": name,
                "entries": entries,
                "sorted": [f'{e["kind"]}{e["key"]}' for e in sorted(entries, key=sort_key)],
                "auto": {"count": ca, "canonical": ha, "crc16": ra},
                "static": {"count": cs, "canonical": hs, "crc16": rs},
            }
        )
    return out


if __name__ == "__main__":
    path = pathlib.Path(__file__).with_name("flow_rules_vectors.json")
    text = json.dumps(build(), indent=2) + "\n"
    if "--check" in sys.argv:
        sys.exit(0 if path.read_text() == text else 1)
    path.write_text(text)
    print(path)
