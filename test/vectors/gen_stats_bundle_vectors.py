#!/usr/bin/env python3
"""Reference encoder/decoder + generator of test/vectors/stats_bundle_vectors.json.

Wire format of the "stats bundle" request (REQ_TYPE_STATS_BUNDLE 0xF1, see
src/helpers/StatsBundle.h and docs/stats-bundle.md) and the `prefs_crc16`
canonical serialization. test/test_stats_bundle hard-codes the same cases and
expected bytes; keep the two in step. `--check` verifies that the JSON on disk
is what this script would write. Python 3 stdlib only, so the Ansible collection
and the exporter can lift the functions as they are.
"""
import json
import pathlib
import sys

VERSION = 1
PAGE_MAX = 150
MODE = {"block": 0, "throttle": 1, "dry": 2}
KIND_ORDER = "acnpr"  # sorted by ASCII letter anyway

STATUS_IDS = {
    "batt_mv": 1, "temp_dc": 2, "uptime": 3, "air_tx": 4, "air_rx": 5, "noise": 6, "rssi": 7,
    "snr4": 8, "tx_queue": 9, "recv": 10, "sent": 11, "sent_flood": 12, "sent_direct": 13,
    "recv_flood": 14, "recv_direct": 15, "err_events": 16, "direct_dups": 17, "flood_dups": 18,
    "recv_errors": 19, "tx_start_fail": 20, "tx_timeout": 21, "charge_out": 22, "charge_in": 23,
}
ZIGZAG = {"temp_dc", "noise", "rssi", "snr4"}
FAIR_IDS = {"group": 24, "sender": 25, "advert": 26, "window": 27}
ID_RULES_AUTO, ID_RULES_STATIC, ID_PREFS_CRC, ID_PWR, ID_N_COUNTERS = 32, 33, 34, 35, 36
ID_COUNTERS, ID_RULE, ID_ENV_LPP = 40, 41, 42
ENV_MAX = 128   # longest env record body (SB_ENV_MAX)
SELF_CHANNEL = 1   # LPP channel of the node itself (battery, MCU temperature): not in the env record

# CayenneLPP: type -> (name, data size, signed, divisor); divisor 1 = raw integer
LPP_TYPES = {
    0: ("digital_input", 1, False, 1), 1: ("digital_output", 1, False, 1),
    2: ("analog_input", 2, True, 100), 3: ("analog_output", 2, True, 100),
    100: ("generic", 4, False, 1), 101: ("luminosity", 2, False, 1), 102: ("presence", 1, False, 1),
    103: ("temperature", 2, True, 10), 104: ("humidity", 1, False, 2), 115: ("pressure", 2, False, 10),
    116: ("voltage", 2, False, 100), 117: ("current", 2, False, 1000), 118: ("frequency", 4, False, 1),
    120: ("percentage", 1, False, 1), 121: ("altitude", 2, True, 1), 125: ("concentration", 2, False, 1),
    128: ("power", 2, False, 1), 130: ("distance", 4, False, 1000), 131: ("energy", 4, False, 1000),
    132: ("direction", 2, False, 1), 133: ("unixtime", 4, False, 1), 142: ("switch", 1, False, 1),
    # multi-value types are kept as raw bytes
    113: ("accelerometer", 6, None, 1), 134: ("gyrometer", 6, None, 1), 135: ("colour", 3, None, 1),
    136: ("gps", 9, None, 1),
}


def crc16_ccitt_false(data: bytes) -> int:
    crc = 0xFFFF
    for b in data:
        crc ^= b << 8
        for _ in range(8):
            crc = ((crc << 1) ^ 0x1021) & 0xFFFF if crc & 0x8000 else (crc << 1) & 0xFFFF
    return crc


# ---- varint ----------------------------------------------------------------

def varint(x: int) -> bytes:
    out = bytearray()
    while x >= 0x80:
        out.append((x & 0x7F) | 0x80)
        x >>= 7
    out.append(x)
    return bytes(out)


def zigzag(x: int) -> int:
    return ((x << 1) ^ (x >> 31)) & 0xFFFFFFFF


def unzigzag(x: int) -> int:
    return (x >> 1) ^ -(x & 1)


def read_varint(b: bytes, pos: int):
    x = 0
    for shift in range(0, 35, 7):
        c = b[pos]
        pos += 1
        x |= (c & 0x7F) << shift
        if not c & 0x80:
            return x, pos
    raise ValueError("varint too long")


# ---- CayenneLPP (the env record) -------------------------------------------

def lpp_exclude(buf: bytes, skip: int = SELF_CHANNEL, max_len: int = ENV_MAX) -> bytes:
    """The readings of an LPP buffer except channel `skip`, whole readings, <= max_len bytes;
    stops at an unknown type (what the firmware puts in the env record, sbLppExclude)."""
    out, p = b"", 0
    while p + 2 <= len(buf):
        t = LPP_TYPES.get(buf[p + 1])
        if t is None or p + 2 + t[1] > len(buf):
            break
        if buf[p] != skip:
            if len(out) + 2 + t[1] > max_len:
                break
            out += buf[p:p + 2 + t[1]]
        p += 2 + t[1]
    return out


def lpp_decode(buf: bytes):
    """[{channel, type, name, value}] ; value is a number (scaled), or hex for multi-value types.
    Stops at an unknown type. Same scaling as the Cayenne LPP / meshcore telemetry decoder."""
    out, p = [], 0
    while p + 2 <= len(buf):
        t = LPP_TYPES.get(buf[p + 1])
        if t is None or p + 2 + t[1] > len(buf):
            break
        name, size, signed, div = t
        raw = buf[p + 2:p + 2 + size]
        if signed is None:
            val = raw.hex()
        else:
            n = int.from_bytes(raw, "big", signed=signed)
            val = n / div if div != 1 else n
        out.append({"channel": buf[p], "type": buf[p + 1], "name": name, "value": val})
        p += 2 + size
    return out


# ---- flow rules (same canonical order and CRC as flow_rules_vectors) -------

def sort_key(e):
    return (ord(e["kind"]), bytes.fromhex(e["key"]))


def canonical(e) -> bytes:
    key = bytes.fromhex(e["key"])
    secs = e.get("secs", 0) if e["mode"] == "throttle" else 0
    return (e["kind"].encode() + bytes([len(key)]) + key + bytes([MODE[e["mode"]]])
            + secs.to_bytes(2, "big") + e.get("expires", 0).to_bytes(4, "big"))


def rules_crc(entries, auto: bool):
    sel = sorted((e for e in entries if bool(e.get("auto", False)) == auto), key=sort_key)
    return len(sel), crc16_ccitt_false(b"".join(canonical(e) for e in sel))


# ---- encoder ---------------------------------------------------------------

def scalar(id_: int, val: int) -> bytes:
    return bytes([id_ << 2]) + varint(val)


def blob(id_: int, body: bytes) -> bytes:
    return bytes([(id_ << 2) | 1]) + varint(len(body)) + body


def rule_record(slot: int, e) -> bytes:
    key = bytes.fromhex(e["key"])
    left = e.get("remain", 0)  # vectors run with an invalid clock: left = remain
    mf = MODE[e["mode"]] | (4 if e.get("auto") else 0) | (8 if e.get("expires") else 0) | (16 if left else 0)
    b = varint(slot) + e["kind"].encode() + bytes([len(key)]) + key + bytes([mf])
    if e["mode"] == "throttle":
        b += varint(e["secs"])
    if e.get("expires"):
        b += varint(e["expires"])
    if left:
        b += varint(left)
    return b


def records(case):
    """The ordered record stream of one bundle; (bytes, splittable_counters) pieces."""
    recs = []
    for name, id_ in STATUS_IDS.items():
        if name == "temp_dc":
            if "temp_dc" in case["status"]:
                recs.append(scalar(id_, zigzag(case["status"]["temp_dc"])))
            continue
        v = case["status"].get(name, 0)
        if v:
            recs.append(scalar(id_, zigzag(v) if name in ZIGZAG else v))
    env = bytes.fromhex(case.get("env", ""))
    if env and len(env) > ENV_MAX:
        env = b""
    if not case["admin"]:
        if env:
            recs.append(blob(ID_ENV_LPP, env))
        return recs, []
    for name, id_ in FAIR_IDS.items():
        v = case.get("fair", {}).get(name, 0)
        if v:
            recs.append(scalar(id_, v))
    entries = sorted(case["rules"], key=sort_key)
    ca, ra = rules_crc(entries, True)
    cs, rs = rules_crc(entries, False)
    recs.append(scalar(ID_RULES_AUTO, (ca << 16) | ra))
    recs.append(scalar(ID_RULES_STATIC, (cs << 16) | rs))
    recs.append(scalar(ID_PREFS_CRC, case["prefs_crc"]))
    if case.get("pwr"):
        recs.append(scalar(ID_PWR, case["pwr"]))
    trip = [varint(i) + varint(e.get("dropped", 0)) + varint(e.get("passed", 0))
            for i, e in enumerate(entries) if e.get("dropped", 0) or e.get("passed", 0)]
    if trip:
        recs.append(scalar(ID_N_COUNTERS, len(trip)))
    if env:   # sensors ahead of the counters and rules: page 0 is read every scrape
        recs.append(blob(ID_ENV_LPP, env))
    return recs, (trip, [blob(ID_RULE, rule_record(i, e)) for i, e in enumerate(entries)])


def encode_pages(case, max_len=PAGE_MAX):
    """All pages (list of bytes) of a bundle, `max_len` bytes at most each."""
    recs, rest = records(case)
    pages = [[]]
    used = [2]
    pre = b""
    if case["admin"]:
        ents = sorted(case["rules"], key=sort_key)
        ca, ra = rules_crc(ents, True)
        cs, rs = rules_crc(ents, False)
        # opens every page after the first, so a reader sees a change between pages
        pre = scalar(ID_RULES_AUTO, (ca << 16) | ra) + scalar(ID_RULES_STATIC, (cs << 16) | rs)

    def add(rec):
        if used[-1] + len(rec) > max_len and used[-1] > 2 + len(pre):
            pages.append([pre] if pre else [])
            used.append(2 + len(pre))
        pages[-1].append(rec)
        used[-1] += len(rec)

    for r in recs:
        add(r)
    if rest:
        trip, meta = rest
        body = b""
        for t in trip:
            n = len(body) + len(t)
            fits = used[-1] + 1 + len(varint(n)) + n <= max_len
            if body and not fits:
                add(blob(ID_COUNTERS, body))
                body = b""
            body += t
        if body:
            add(blob(ID_COUNTERS, body))
        for m in meta:
            add(m)
    n = len(pages)
    return [bytes([VERSION, (i << 4) | n]) + b"".join(p) for i, p in enumerate(pages)]


# ---- decoder ---------------------------------------------------------------

def decode_page(b: bytes):
    if len(b) < 2 or b[0] != VERSION:
        raise ValueError("bad version")
    out = {"page": b[1] >> 4, "pages": b[1] & 15, "scalars": {}, "counters": [], "rules": []}
    pos = 2
    while pos < len(b):
        key = b[pos]
        pos += 1
        id_, wt = key >> 2, key & 3
        if wt == 0:
            v, pos = read_varint(b, pos)
            out["scalars"][id_] = v
        elif wt == 1:
            n, pos = read_varint(b, pos)
            body = b[pos:pos + n]
            pos += n
            if id_ == ID_COUNTERS:
                q = 0
                while q < len(body):
                    s, q = read_varint(body, q)
                    d, q = read_varint(body, q)
                    p, q = read_varint(body, q)
                    out["counters"].append((s, d, p))
            elif id_ == ID_RULE:
                out["rules"].append(decode_rule(body))
            elif id_ == ID_ENV_LPP:
                out["env"] = body.hex()
                out["env_lpp"] = lpp_decode(body)
        else:
            raise ValueError("bad wire type")
    return out


def decode_rule(b: bytes):
    slot, q = read_varint(b, 0)
    kind, klen = chr(b[q]), b[q + 1]
    q += 2
    key = b[q:q + klen].hex()
    q += klen
    mf = b[q]
    q += 1
    r = {"slot": slot, "kind": kind, "key": key, "mode": ["block", "throttle", "dry"][mf & 3], "auto": bool(mf & 4)}
    if mf & 3 == 1:
        r["secs"], q = read_varint(b, q)
    if mf & 8:
        r["expires"], q = read_varint(b, q)
    if mf & 16:
        r["left"], q = read_varint(b, q)
    assert q == len(b)
    return r


# ---- prefs CRC -------------------------------------------------------------

def round1000(x: float) -> int:
    return int(x * 1000.0 + 0.5)


def region_name(s) -> bytes:
    """Canonical region name: one leading '#' dropped, "*" (the root) / None = empty, <= 31 B."""
    if not s:
        return b""
    if s[0] == "#":
        s = s[1:]
    return b"" if s == "*" else s.encode()[:31]


def regions_canonical(home, regions) -> bytes:
    """home name, count, then each region (name, parent, flood) sorted by (name, parent) bytes.
    Inventory: mc_region_home (default "*") and mc_regions {name, parent (default "*"), flood (default true)}."""
    ent = sorted((region_name(r["name"]), region_name(r.get("parent")), 1 if r.get("flood", True) else 0)
                 for r in regions)
    ln = lambda b: bytes([len(b)]) + b  # noqa: E731
    out = ln(region_name(home)) + bytes([len(ent)])
    for n, par, fl in ent:
        out += ln(n) + ln(par) + bytes([fl])
    return out


def prefs_canonical(p) -> bytes:
    name = p["name"].encode()[:31]
    u32 = lambda v: v.to_bytes(4, "big")  # noqa: E731
    return (bytes([2]) + u32(round1000(p["freq_mhz"])) + u32(round1000(p["bw_khz"]))
            + bytes([p["sf"], p["cr"], p["tx_dbm"] & 0xFF, len(name)]) + name
            + bytes([p["advert_interval"], p["flood_advert_interval"], p["flood_max"],
                     p["flood_max_unscoped"], p["flood_max_advert"], p["path_hash_mode"],
                     p["disable_fwd"], p["powersaving"], p["rx_boosted_gain"], p["rxps_enabled"]])
            + u32(p["rxps_rx_us"]) + u32(p["rxps_sleep_us"])
            + bytes([p["rxps_level"], p["rxps_preamble"], p["bridge_enabled"]])
            + regions_canonical(p.get("home", "*"), p.get("regions", [])))


PREFS_CASES = [
    ("cz_repeater", dict(freq_mhz=869.432, bw_khz=62.5, sf=8, cr=8, tx_dbm=22, name="mast-three",
                         advert_interval=0, flood_advert_interval=0, flood_max=8, flood_max_unscoped=0,
                         flood_max_advert=3, path_hash_mode=1, disable_fwd=0, powersaving=1, rx_boosted_gain=1,
                         rxps_enabled=0, rxps_rx_us=0, rxps_sleep_us=0, rxps_level=0, rxps_preamble=0,
                         bridge_enabled=0, home="cz-ulk",
                         regions=[dict(name="cz"), dict(name="cz-ulk", parent="cz"),
                                  dict(name="cz-sudety", parent="cz"), dict(name="cs")])),
    # same map as cz_repeater, other insertion order and spelling (#, parent "*"): same canonical bytes
    ("cz_repeater_reordered", dict(freq_mhz=869.432, bw_khz=62.5, sf=8, cr=8, tx_dbm=22, name="mast-three",
                                   advert_interval=0, flood_advert_interval=0, flood_max=8, flood_max_unscoped=0,
                                   flood_max_advert=3, path_hash_mode=1, disable_fwd=0, powersaving=1,
                                   rx_boosted_gain=1, rxps_enabled=0, rxps_rx_us=0, rxps_sleep_us=0, rxps_level=0,
                                   rxps_preamble=0, bridge_enabled=0, home="#cz-ulk",
                                   regions=[dict(name="cs", parent="*"), dict(name="cz-sudety", parent="cz"),
                                            dict(name="cz-ulk", parent="#cz"), dict(name="#cz")])),
    ("rxps_node", dict(freq_mhz=869.432, bw_khz=62.5, sf=8, cr=8, tx_dbm=-9, name="x1-češ",
                       advert_interval=120, flood_advert_interval=12, flood_max=64, flood_max_unscoped=64,
                       flood_max_advert=64, path_hash_mode=2, disable_fwd=1, powersaving=0, rx_boosted_gain=0,
                       rxps_enabled=1, rxps_rx_us=7500, rxps_sleep_us=30000, rxps_level=2, rxps_preamble=16,
                       bridge_enabled=1, home="*",
                       regions=[dict(name="cz"), dict(name="cz-kvk", parent="cz", flood=False)])),
]

# ---- cases -----------------------------------------------------------------

STATUS = {"batt_mv": 3987, "temp_dc": 215, "uptime": 1234567, "air_tx": 842, "air_rx": 51234, "noise": -113,
          "rssi": -97, "snr4": -22, "tx_queue": 0, "recv": 148233, "sent": 9120, "sent_flood": 8011,
          "sent_direct": 1109, "recv_flood": 130011, "recv_direct": 18222, "err_events": 0, "direct_dups": 412,
          "flood_dups": 20991, "recv_errors": 3071, "tx_start_fail": 0, "tx_timeout": 2}

TWO_RULES = [
    {"kind": "c", "key": "2e", "mode": "throttle", "secs": 1800, "dropped": 416, "passed": 14, "remain": 604800},
    {"kind": "r", "key": "8b2c", "mode": "block", "auto": True, "expires": 1800000000, "dropped": 37},
]


# LPP as the node builds it: ch 1 = battery + MCU temp (not in the record), ch 2 = BME280-like sensor
LPP_FULL_3 = bytes.fromhex("01740190" "01670000" "026700e1" "02683c" "0273271c")
LPP_ENV_3 = lpp_exclude(LPP_FULL_3)   # temp 22.5 C, humidity 30 %, pressure 1001.2 hPa = 11 B
# a node with an external sensor, a power meter and many channels: 28 readings fill the record
LPP_ENV_BIG = b"".join(bytes([ch, 103]) + (200 + ch).to_bytes(2, "big") for ch in range(2, 2 + 31))


def many_rules(n, dropped, passed=0):
    return [{"kind": "a", "key": "%08x" % (0x11000000 + i), "mode": "throttle", "secs": 1800, "auto": i % 2 == 0,
             "expires": 1800000000 + i, "remain": 3600 * (i + 1), "dropped": dropped + i, "passed": passed}
            for i in range(n)]


def boundary_cases():
    """Page 0 of exactly 149/150/151 B (as if unlimited) -- found by search."""
    want = {149, 150, 151}
    found = {}
    for n in range(1, 17):
        for dropped in (1, 130, 20000, 3000000):
            for passed in (0, 1, 200):
                for fair in (0, 5, 200, 20000):
                    case = {"admin": True, "status": STATUS, "fair": {"group": fair, "sender": 12},
                            "prefs_crc": 0xBEEF, "pwr": 3, "rules": many_rules(n, dropped, passed)}
                    length = len(encode_pages(case, 10000)[0])
                    if length in want and length not in found:
                        found[length] = (n, dropped, passed, fair)
    return found


def cases():
    out = [
        ("guest", {"admin": False, "status": STATUS, "rules": TWO_RULES, "prefs_crc": 1}),
        ("guest_charge", {"admin": False, "status": {**STATUS, "charge_out": 123456, "charge_in": 7890},
                          "rules": TWO_RULES, "prefs_crc": 1}),
        ("admin_empty", {"admin": True, "status": {"batt_mv": 4012, "uptime": 90}, "prefs_crc": 0x1234,
                         "rules": []}),
        ("admin_two_rules", {"admin": True, "status": STATUS, "fair": {"group": 31, "sender": 4, "window": 120},
                             "prefs_crc": 0xBEEF, "pwr": 2, "rules": TWO_RULES}),
        ("admin_sensors", {"admin": True, "status": STATUS, "fair": {"group": 31, "sender": 4, "window": 120},
                           "prefs_crc": 0xBEEF, "pwr": 2, "rules": [], "env": LPP_ENV_3.hex()}),
        ("admin_sensors_two_rules", {"admin": True, "status": STATUS, "fair": {"group": 31, "sender": 4, "window": 120},
                                     "prefs_crc": 0xBEEF, "pwr": 2, "rules": TWO_RULES, "env": LPP_ENV_3.hex()}),
        ("admin_sensors_spill", {"admin": True, "status": STATUS, "fair": {"group": 31, "sender": 4, "window": 120},
                                 "prefs_crc": 0xBEEF, "pwr": 2, "rules": TWO_RULES, "env": LPP_ENV_BIG[:124].hex()}),
        ("readonly_sensors", {"admin": False, "status": STATUS, "rules": TWO_RULES, "prefs_crc": 1,
                              "env": LPP_ENV_3.hex()}),
        ("admin_16_rules", {"admin": True, "status": STATUS, "fair": {"group": 31, "sender": 4, "window": 120},
                            "prefs_crc": 0xBEEF, "pwr": 3, "rules": many_rules(16, 100000, 7)}),
    ]
    for length, (n, d, p, f) in sorted(boundary_cases().items()):
        out.append((f"boundary_{length}", {"admin": True, "status": STATUS, "fair": {"group": f, "sender": 12},
                                           "prefs_crc": 0xBEEF, "pwr": 3, "rules": many_rules(n, d, p),
                                           "unlimited_page0_len": length}))
    return out


def build():
    out = {
        "format": {"version": VERSION, "page_max": PAGE_MAX, "request": "F1 <page>"},
        "ids": {"status": STATUS_IDS, "fair": FAIR_IDS, "rules_auto": ID_RULES_AUTO, "rules_static": ID_RULES_STATIC,
                "prefs_crc": ID_PREFS_CRC, "pwr": ID_PWR, "n_counters": ID_N_COUNTERS, "counters": ID_COUNTERS,
                "rule": ID_RULE, "env_lpp": ID_ENV_LPP},
        "prefs": [],
        "cases": [],
    }
    for name, p in PREFS_CASES:
        blob_ = prefs_canonical(p)
        out["prefs"].append({"name": name, "prefs": p, "canonical": blob_.hex(),
                             "crc16": f"{crc16_ccitt_false(blob_):04X}"})
    for name, case in cases():
        pages = encode_pages(case) if case["admin"] else encode_pages(case)
        out["cases"].append({
            "name": name, "input": case,
            "pages": [{"len": len(p), "hex": p.hex(), "crc16": f"{crc16_ccitt_false(p):04X}"} for p in pages],
            "decoded": [decode_page(p) for p in pages],
        })
    return json.loads(json.dumps(out))   # tuple/int-key normalisation for stable output


def selftest():
    assert LPP_ENV_3.hex() == "026700e102683c0273271c", LPP_ENV_3.hex()
    assert [(r["name"], r["value"]) for r in lpp_decode(LPP_ENV_3)] == [
        ("temperature", 22.5), ("humidity", 30.0), ("pressure", 1001.2)]
    assert lpp_exclude(LPP_FULL_3 + b"\x09\xff\x00") == LPP_ENV_3   # unknown type stops the walk
    for name, case in cases():
        pages = encode_pages(case)
        assert all(len(p) <= PAGE_MAX for p in pages), name
        for p in pages:
            decode_page(p)


if __name__ == "__main__":
    selftest()
    path = pathlib.Path(__file__).with_name("stats_bundle_vectors.json")
    text = json.dumps(build(), indent=1, sort_keys=True) + "\n"
    if "--check" in sys.argv:
        sys.exit(0 if path.read_text() == text else 1)
    path.write_text(text)
    print(path)
