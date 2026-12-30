#!/usr/bin/env python3
"""Recompute the radio runs (rxps, night of 29./30. 12. 2026) from the files next to this script.

    python3 compute_c.py        # prints the tables of result-c.md

Current is computed as in compute.py (x4 integrated readout, x8 slow readout, same zero
corrections and bad-read filter). A saving is a cell minus the mean of the three `off`
cells of the same board, so shunt, gain and zero cancel. Losses: the upper bound for
0 lost of n is the one-sided 95 % Clopper-Pearson limit 1 - 0.05^(1/n).
"""

import gzip
import itertools
import statistics
import time
from pathlib import Path

from compute import ZERO, bad, blocks

HERE = Path(__file__).parent


def tsv(name):
    opener = gzip.open if name.endswith(".gz") else open
    with opener(HERE / name, "rt") as f:
        return [ln.rstrip("\n").split("\t") for ln in f if not ln.startswith("#")]


fast = [
    (float(r[0]), int(r[1]), int(r[2]) * 2.5e-3 / (int(r[3]) / 1000), float(r[4]))
    for r in tsv("c-ina_fast.tsv.gz")
]
slow = [
    (float(r[0]), float(r[4]) * 1000, float(r[3]), float(r[5]))
    for r in tsv("c-sensors.tsv.gz")
]
cur = {
    "x4": [(t, s, n) for t, n, s, v in fast if not bad(s / n, v)],
    "x8": [(t, i, 1) for t, i, v, _ in slow if not bad(i, v)],
}
*cells, night = tsv("c-cells.tsv")
stats = tsv("c-stats.tsv")
B = ("x4", "x8")


def mean_ma(board, t0, t1):
    return (
        statistics.fmean(blocks([s for s in cur[board] if t0 <= s[0] < t1], t0, t1))
        + ZERO[board]
    )


def median_ma(board, t0, t1):
    return (
        statistics.median(blocks([s for s in cur[board] if t0 <= s[0] < t1], t0, t1))
        + ZERO[board]
    )


def long_blocks(t0, t1, level=5.8, length=10):
    """x4 (1 s windows): (start, end) of every run of at least `length` windows above `level`"""
    runs, run = [], []
    for t, s, n in cur["x4"]:
        if not t0 <= t < t1:
            continue
        if s / n + ZERO["x4"] > level:
            if run and t - run[-1] > 2.5:
                runs.append(run)
                run = []
            run.append(t)
        elif run:
            runs.append(run)
            run = []
    return [(r[0], r[-1]) for r in runs + [run] if len(r) >= length]


def upper(n):
    return 100 * (1 - 0.05 ** (1 / n))


def hhmm(t):
    return time.strftime("%H:%M", time.localtime(t))


def c1():
    cell = {}
    for name, m0, m1, pre, m4, m8, sent, r4, r8, *_ in cells:
        for b, mode, recv in (("x4", m4, r4), ("x8", m8, r8)):
            cell[b, name] = (
                mode,
                int(pre),
                int(sent),
                int(recv),
                mean_ma(b, float(m0), float(m1)),
                median_ma(b, float(m0), float(m1)),
            )
    off = {
        b: [v[4] for (bb, _), v in cell.items() if bb == b and v[0] == "off"] for b in B
    }
    print("C1 cells")
    print(
        f"{'cell':4} {'board':5} {'rxps':8} {'pre':>3} {'sent':>4} {'recv':>4} {'mA':>6} {'median':>6} {'vs off':>7}"
    )
    for (b, name), (mode, pre, sent, recv, ma, med) in sorted(cell.items()):
        diff = "" if mode == "off" else f"{ma - statistics.fmean(off[b]):+7.2f}"
        print(
            f"{name:4} {b:5} {mode:8} {pre:3d} {sent:4d} {recv:4d} {ma:6.2f} {med:6.2f} {diff}"
        )
    print(
        "\noff cells of a board: "
        + ", ".join(
            f"{b} {statistics.fmean(v):.2f} mA (spread {max(v) - min(v):.2f})"
            for b, v in off.items()
        )
    )

    print(
        "\nsaving against off, same board (mean of the cell; in brackets by its median minute)"
    )
    off_med = {
        b: statistics.fmean(
            v[5] for (bb, _), v in cell.items() if bb == b and v[0] == "off"
        )
        for b in B
    }
    for b in B:
        for mode in ("balanced", "max"):
            v = [v for (bb, _), v in cell.items() if bb == b and v[0] == mode]
            d = statistics.fmean(c[4] for c in v) - statistics.fmean(off[b])
            med = statistics.fmean(c[5] for c in v) - off_med[b]
            print(
                f"{b} {mode:8} {d:+.2f} mA ({med:+.2f}), {100 * d / statistics.fmean(off[b]):+.0f} %, {len(v)} cells"
            )

    print("\nlosses, C1")
    print(
        f"{'board':5} {'rxps':8} {'pre':>3} {'sent':>4} {'lost':>4} {'95 % upper':>10}"
    )
    for b in (*B, "both"):
        for mode in ("off", "balanced", "max"):
            for pre in (32, 16):
                v = [
                    c
                    for (bb, _), c in cell.items()
                    if b in (bb, "both") and c[0] == mode and c[1] == pre
                ]
                if not v:
                    continue
                n, lost = sum(c[2] for c in v), sum(c[2] - c[3] for c in v)
                print(
                    f"{b:5} {mode:8} {pre:3d} {n:4d} {lost:4d} "
                    + (f"{upper(n):9.1f} %" if not lost else "         -")
                )


def c2():
    snaps = {}
    for t, node, recv, sent, err, sfail, tmo, nf, _, up, eff, xe, xf, reas in stats:
        snaps.setdefault(float(t), {})[node] = {
            "recv": int(recv),
            "sent": int(sent),
            "bad": (int(err), int(sfail), int(tmo)),
            "nf": int(nf),
            "up": None if up == "-" else int(up),
            "rxps": (eff, xe, xf),
            "reas": reas,
        }
    last = snaps[max(snaps)]
    mismatch = [
        (hhmm(t), me)
        for t, s in sorted(snaps.items())
        for me in s
        if s[me]["recv"] != sum(s[o]["sent"] for o in s if o != me)
    ]
    print(
        f"\nC2 {hhmm(float(night[1]))} - {hhmm(float(night[2]))}, {len(snaps)} counter snapshots"
    )
    print(
        "sent (transmitter counters): "
        + ", ".join(f"{n} {last[n]['sent']}" for n in ("x6", *B))
    )
    print(
        "received:                    "
        + ", ".join(f"{n} {last[n]['recv']}" for n in ("x6", *B))
    )
    print(
        f"snapshots where a receiver's count differs from what the two others sent: {len(mismatch)} {mismatch}"
    )
    for label, n in (
        ("x6 -> x4, x6 -> x8 (each)", last["x6"]["sent"]),
        ("x4 <-> x8 and to x6 (each)", last["x4"]["sent"]),
    ):
        print(f"{label:28} 0 lost of {n}: 95 % upper {upper(n):.2f} %")
    print(
        "recv_errors, tx_start_fail, tx_timeout (all snapshots, all nodes): "
        + str(sorted({s[n]["bad"] for s in snaps.values() for n in s}))
    )
    print(
        "rxps effective, err, fail (x4, x8): "
        + str(sorted({s[n]["rxps"] for s in snaps.values() for n in B}))
    )
    for b in B:
        ups = [(t, s[b]["up"]) for t, s in sorted(snaps.items())]
        boots = [t - u for t, u in ups]
        falls = sum(u2 <= u1 for (_, u1), (_, u2) in itertools.pairwise(ups))
        print(
            f"{b}: uptime {ups[0][1]} -> {ups[-1][1]} s, went back {falls} times; boot time implied "
            f"{hhmm(min(boots))}-{hhmm(max(boots))}; RESETREAS {sorted({s[b]['reas'] for s in snaps.values()})}"
        )
    for n in (*B, "x6"):
        v = [s[n]["nf"] for s in snaps.values()]
        print(
            f"noise floor {n}: median {statistics.median(v):.0f} dBm, {min(v)} to {max(v)}"
        )

    t0, t1 = float(night[1]), float(night[2])
    print("\nC2 current (both boards rxps balanced, powersaving on)")
    print(f"{'from':5} {'x4 mA':>6} {'x8 mA':>6} {'temp C':>6}")
    a = t0
    while t1 - a >= 600:
        b_ = min(a + 3600, t1)
        temp = statistics.fmean(s[3] for s in slow if a <= s[0] < b_)
        print(
            f"{hhmm(a):5} {mean_ma('x4', a, b_):6.2f} {mean_ma('x8', a, b_):6.2f} {temp:6.1f}"
        )
        a += 3600
    for b in B:
        minutes = blocks([s for s in cur[b] if t0 <= s[0] < t1], t0, t1)
        print(
            f"{b}: whole run {statistics.fmean(minutes) + ZERO[b]:.2f} mA, median minute "
            f"{statistics.median(minutes) + ZERO[b]:.2f} mA"
        )

    spans = long_blocks(t0, t1)
    x8 = [(t, i + ZERO["x8"]) for t, i, _ in cur["x8"] if t0 <= t < t1]
    inside = [v for t, v in x8 if any(a + 1 <= t <= b_ - 1 for a, b_ in spans)]
    outside = [v for t, v in x8 if not any(a - 3 <= t <= b_ + 3 for a, b_ in spans)]
    total = sum(1 for s in cur["x4"] if t0 <= s[0] < t1)
    held = sum(1 for s in cur["x4"] if any(a <= s[0] <= b_ for a, b_ in spans))
    print(
        f"\nx4 blocks above 5.8 mA lasting 10 s or more: {len(spans)}, {100 * held / total:.1f} % of the run, "
        f"{min(b_ - a for a, b_ in spans):.0f}-{max(b_ - a for a, b_ in spans):.0f} s"
    )
    print(
        f"x8 mean during them {statistics.fmean(inside):.2f} mA, otherwise {statistics.fmean(outside):.2f} mA"
    )


if __name__ == "__main__":
    c1()
    c2()
