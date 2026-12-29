#!/usr/bin/env python3
"""Recompute the idle-current tables of 29. 12. 2026 from the files next to this script.

    python3 compute.py            # prints the tables of result.md

x4: integrated readout (ina_fast, 1 s windows), I = sum(isum_raw) * 2.5 uV / (sum(n) * R) - 0.17 mA.
x8: slow readout (0.25 mA step, ~1 sample/s), I = mean + 0.18 mA.
Uncertainty of a cell: type A = SEM of 1-minute block means; type B = shunt 1 % and gain
0.1 % (rectangular), x8 also the 0.25 mA step (+-0.125 mA rectangular, the noise may not
dither it fully). Differences between cells of one board cancel shunt, gain and zero.
"""
import gzip
import math
import statistics
from pathlib import Path

HERE = Path(__file__).parent
ZERO = {"x4": -0.17, "x8": +0.18}
BAD_V = (81.9, 40.96, 7.04)  # known bad reads of the meter

# cell -> condition of x4, condition of x8 (R0 = public observer-ota image, R0n = the same
# without FW_OTA, R1 = R0 + RPT_BLE_CONN_LED=1, C0 = public BLE companion, C-old = the
# companion x8 carried before, ps = powersaving)
ON, OFF = "R0 ps on", "R0 ps off"
CONDITIONS = {
    "c1-x4on-x8comp": (ON, "C-old"), "c2-x4off-x8comp": (OFF, "C-old"),
    "d1-x4on-x8off": (ON, OFF), "d2-x4off-x8on": (OFF, ON),
    "d3-x4off-x8on": (OFF, ON), "d4-x4on-x8off": (ON, OFF),
    "e0-led-R0": (ON, ON), "e1-led-R1": (ON, "R1 ps on (LED)"),
    "e2-led-R0": (ON, ON), "e3-led-R1": (ON, "R1 ps on (LED)"),
    "f1-x4R0-x8C0": (ON, "C0"), "f2-x4R0n-x8R0": ("R0n ps on", ON),
    "f3-x4R0-x8C0": (ON, "C0"), "f4-x4R0n-x8R0": ("R0n ps on", ON),
}
# x4 only, in one run: meter with the MOSFET off, node running, node after `poweroff`
POWEROFF = ("a4-zero", "a4-on", "a4-off")


def rows(name):
    with gzip.open(HERE / name, "rt") as f:
        return [ln.rstrip("\n").split("\t") for ln in f if not ln.startswith("#")]


fast = [(float(r[0]), int(r[1]), int(r[2]), float(r[3]), float(r[4])) for r in rows("ina_fast.tsv.gz")]
slow = [(float(r[0]), float(r[2]) * 1000, float(r[3]), float(r[4]) * 1000) for r in rows("sensors.tsv.gz")]
cells = [ln.split("\t") for ln in (HERE / "cells.tsv").read_text().splitlines() if not ln.startswith("#")]


def bad(mA, volt):
    return abs(mA - 63.8) < 0.01 or any(abs(volt - v) < 0.05 for v in BAD_V)


def blocks(samples, t0, t1):
    """samples (t, sum, count) -> mean of every full minute"""
    out = {}
    for t, s, n in samples:
        if t0 <= t < t1:
            b = out.setdefault(int((t - t0) // 60), [0.0, 0.0])
            b[0] += s
            b[1] += n
    return [s / n for k, (s, n) in sorted(out.items()) if n and k < int((t1 - t0 + 1) // 60)]


def cell(board, t0, t1):
    if board == "x4":
        raw = [(t, isum * 2.5e-3 / (shunt / 1000), n, v) for t, n, isum, shunt, v in fast if t0 <= t < t1]
        dropped = sum(bad(s / n, v) for t, s, n, v in raw)
        sel = [(t, s, n) for t, s, n, v in raw if not bad(s / n, v)]
    else:
        raw = [(t, i8, v8) for t, i4, v8, i8 in slow if t0 <= t < t1]
        dropped = sum(bad(i, v) for t, i, v in raw)
        sel = [(t, i, 1) for t, i, v in raw if not bad(i, v)]
    m = blocks(sel, t0, t1)
    mean = statistics.fmean(m) + ZERO[board]
    sem = statistics.stdev(m) / math.sqrt(len(m))
    typeb = [0.01 * mean / math.sqrt(3), 0.001 * mean / math.sqrt(3)]
    if board == "x8":
        typeb.append(0.125 / math.sqrt(3))
    u = math.sqrt(sem ** 2 + sum(x * x for x in typeb))
    return mean, sem, 2 * u, len(m), dropped


RESULT_S = 0.0335  # one integrated INA226 result (8.244 ms x 4)


def airtime_ms(payload, sf, bw=62.5, cr=5, preamble=32):
    tsym = (2 ** sf) / bw
    de = 1 if tsym > 16 else 0
    nsym = 8 + max(math.ceil((8 * (payload + 2) - 4 * sf + 28 + 16) / (4 * (sf - 2 * de))) * cr, 0)
    return (preamble + 4.25 + nsym) * tsym


def transmit():
    """Bursts of every train: threshold 8 mA over the idle quartile; a burst is integrated
    with one window on each side. Charge and current are over the idle current of the train
    (the CPU stays awake while a train is pending), total = plateau + x4 zero."""
    trains = {}
    for k, tx, radio, payload, t, n, isum, imax, vmin in rows("tx.tsv.gz"):
        trains.setdefault((int(k), int(tx), radio, int(payload)), []).append(
            (int(isum) * 2.5e-3 / 0.01 / int(n), int(n) * RESULT_S, float(imax) * 1000, float(vmin)))
    print(f"\n{'dBm':>4} {'freq':8} {'SF':>2} {'B':>4} {'total mA':>8} {'peak':>6} {'over idle':>9} "
          f"{'mC/pkt':>7} {'ms (mC/mA)':>10} {'airtime':>8} {'3V3 min':>7} {'pkts':>4}")
    for (k, tx, radio, payload), cur in sorted(trains.items()):
        idle = sorted(c[0] for c in cur)[len(cur) // 4]
        bursts, i = [], 0
        while i < len(cur):
            if cur[i][0] > idle + 8:
                j = i
                while j + 1 < len(cur) and cur[j + 1][0] > idle + 8:
                    j += 1
                seg = cur[max(0, i - 1):j + 2]
                top = sorted(c[0] for c in cur[i:j + 1])
                bursts.append((sum((c[0] - idle) * c[1] for c in seg), top[len(top) // 2],
                               max(c[2] for c in cur[i:j + 1])))
                i = j + 1
            else:
                i += 1
        med = lambda x: sorted(x)[len(x) // 2]
        q, plateau, peak = med([b[0] for b in bursts]), med([b[1] for b in bursts]), max(b[2] for b in bursts)
        sf = int(radio.split(",")[2])
        print(f"{tx:4d} {radio.split(',')[0]:8} {sf:2d} {payload:4d} {plateau + ZERO['x4']:8.1f} "
              f"{peak + ZERO['x4']:6.1f} {plateau - idle:9.1f} {q:7.2f} {q / (plateau - idle) * 1000:10.0f} "
              f"{airtime_ms(payload, sf):8.0f} {min(c[3] for c in cur):7.3f} {len(bursts):4d}")


def main():
    print(f"{'cell':22} {'board':5} {'mA':>7} {'SEM':>6} {'U(k=2)':>7} {'min':>4} {'dropped':>7}")
    groups = {}
    for name, _, m0, m1 in cells:
        if name not in CONDITIONS:
            continue
        for i, board in enumerate(("x4", "x8")):
            mean, sem, U, n, drop = cell(board, float(m0), float(m1))
            print(f"{name:22} {board:5} {mean:7.3f} {sem:6.3f} {U:7.3f} {n:4d} {drop:7d}")
            groups.setdefault((board, CONDITIONS[name][i]), []).append(mean)

    print(f"\n{'board':5} {'condition':16} {'cells':>5} {'mean mA':>8} {'spread':>7}")
    var = {"x4": [], "x8": []}
    for (board, c), v in sorted(groups.items()):
        spread = max(v) - min(v)
        print(f"{board:5} {c:16} {len(v):5d} {statistics.fmean(v):8.3f} {spread:7.3f}")
        if len(v) > 1:
            var[board].append(statistics.variance(v))
    # pooled standard deviation of one cell from all repeated cells of a board; a difference
    # of two means of two cells has the same standard deviation, threshold = twice that
    thr = {b: 2 * math.sqrt(statistics.fmean(v)) for b, v in var.items() if v}
    for b, t in thr.items():
        print(f"{b}: a difference of two-cell means counts above {t:.3f} mA (2 s, {len(var[b])} repeated conditions)")

    print("\ncomparison (B - A)")
    pairs = [("x4", OFF, ON), ("x8", OFF, ON), ("x8", ON, "R1 ps on (LED)"), ("x4", "R0n ps on", ON),
             ("x8", ON, "C0"), ("x8", "C-old", "C0")]
    for board, a, b in pairs:
        if (board, a) in groups and (board, b) in groups:
            d = statistics.fmean(groups[board, b]) - statistics.fmean(groups[board, a])
            print(f"{board} {a:16} -> {b:16} {d:+7.3f} mA" + ("" if abs(d) > thr[board] else "  (below threshold)"))
    for c in (ON, OFF):
        if ("x4", c) in groups and ("x8", c) in groups:
            print(f"x8 - x4 at {c}: {statistics.fmean(groups['x8', c]) - statistics.fmean(groups['x4', c]):+.3f} mA")

    print("\npoweroff of x4 (raw = without the zero correction)")
    raw = {}
    for name, _, m0, m1 in cells:
        if name in POWEROFF:
            mean, sem, U, n, drop = cell("x4", float(m0), float(m1))
            raw[name] = mean - ZERO["x4"]
            print(f"{name:8} raw {raw[name]:7.3f} mA  SEM {sem:6.3f}  min {n}")
    if "a4-off" in raw:
        print(f"off - zero: {raw['a4-off'] - raw['a4-zero']:+.3f} mA; on - zero: {raw['a4-on'] - raw['a4-zero']:+.3f} mA")

    transmit()


if __name__ == "__main__":
    main()
