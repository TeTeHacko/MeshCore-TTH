#!/usr/bin/env python3
"""Every number in result.md, from trains.tsv.gz and ina_fast.tsv.gz.

Usage: compute.py [--help]

trains.tsv.gz: one row per (train, receiver): recv, recv_errors, last RSSI/SNR,
the receiver's state read back after the train.
ina_fast.tsv.gz: budka INA226 1 s windows for the SenseCAP (sc, on its cell)
and x4 (3V3, no VBUS), only for the time of the run.
"""
import collections
import gzip
import math
import re
import statistics as st
import sys
from pathlib import Path

if any(a in ("-h", "--help") for a in sys.argv[1:]):
    print(__doc__)
    sys.exit(0)

HERE = Path(__file__).resolve().parent


def wilson(k, n, z=1.96):
    if n == 0:
        return (0.0, 0.0)
    p = k / n
    d = 1 + z * z / n
    c = (p + z * z / (2 * n)) / d
    h = z * math.sqrt(p * (1 - p) / n + z * z / (4 * n * n)) / d
    return (max(0.0, c - h), min(1.0, c + h))


def cell(label):
    """p4_rxpsoff_-9_r0 -> p4_rxpsoff_-9 (repetitions pooled)."""
    return re.sub(r"_r\d+$", "", label)


trains = []
with gzip.open(HERE / "trains.tsv.gz", "rt") as f:
    head = f.readline().rstrip("\n").split("\t")
    for line in f:
        r = dict(zip(head, line.rstrip("\n").split("\t")))
        trains.append(r)

ina = collections.defaultdict(list)
with gzip.open(HERE / "ina_fast.tsv.gz", "rt") as f:
    f.readline()
    for line in f:
        t, b, i, v = line.split("\t")
        ina[b].append((float(t), float(i)))

void = [r for r in trains if r["state_same"] != "True" or not r["radio"].startswith("869.8")]
print(f"trains: {len(trains) // 5}, receiver rows: {len(trains)}, void rows: {len(void)}, "
      f"sent != 150: {sum(r['sent'] != '150' for r in trains)}")

# --- loss per cell and receiver (pooled), with per-train spread ---------------
loss = collections.defaultdict(list)  # (cell, node) -> [(recv, sent, snr)]
for r in trains:
    loss[(cell(r["label"]), r["node"])].append((int(r["recv"]), int(r["sent"]), float(r["snr"])))

print("\n## Loss per cell (pooled), per-train losses in %")
print("cell\tnode\tlost/sent\tloss%\twilson95\tper-train")
for (c, n), v in sorted(loss.items()):
    k = sum(s - rc for rc, s, _ in v)
    N = sum(s for _, s, _ in v)
    if k == 0 and n in ("x5",):
        continue
    if k == N:
        continue  # below the edge, says nothing
    lo, hi = wilson(k, N)
    per = [round(100 * (s - rc) / s, 1) for rc, s, _ in v]
    print(f"{c}\t{n}\t{k}/{N}\t{100 * k / N:.1f}\t{100 * lo:.1f}-{100 * hi:.1f}\t{per}")

# --- reference x5 ---------------------------------------------------------------
x5 = [r for r in trains if r["node"] == "x5"]
print(f"\nreference x5: {sum(int(r['recv']) for r in x5)}/{sum(int(r['sent']) for r in x5)} received")

# --- rxps at the edges: mean of per-train loss, series as the unit ---------------
print("\n## rxps, per-train loss at the edges (series = unit)")
for node, p in (("x7", "1"), ("sc", "-9"), ("x4", "-9")):
    for lv in ("off", "on", "balanced", "max"):
        v = []
        for r in trains:
            lab = r["label"]
            if r["node"] == node and r["tx_set"] == p and lab.startswith((f"p4_rxps{lv}_", f"p6_rxps{lv}_")):
                v.append(100 * (int(r["sent"]) - int(r["recv"])) / int(r["sent"]))
        if v:
            sd = st.stdev(v) if len(v) > 1 else float("nan")
            print(f"{node} {p:>3} dBm rxps {lv:9s} n={len(v)} mean {st.mean(v):5.1f} % "
                  f"median {st.median(v):5.1f} sd {sd:5.1f}")

# --- current per cell -------------------------------------------------------------
print("\n## Current (median of 1 s windows inside each train, 60 s trimmed at both ends)")
spans = {}
for r in trains:
    spans[(r["label"], r["t0"])] = (float(r["t0"]), float(r["t1"]))
cur = collections.defaultdict(list)
for (lab, _), (a, b) in sorted(spans.items(), key=lambda x: x[1][0]):
    if lab.startswith("p6_"):
        continue
    key = cell(lab).rsplit("_", 1)[0]  # power pooled: current does not depend on it
    for board, s in ina.items():
        w = [i for t, i in s if a + 60 <= t <= b - 60]
        if w:
            cur[(board, key)].append(st.median(w))
print("board\tcell\tmean mA\tspread mA\tn")
for (bd, k), v in sorted(cur.items()):
    print(f"{bd}\t{k}\t{st.mean(v):.2f}\t{max(v) - min(v):.2f}\t{len(v)}")

base = {b: st.mean(cur[(b, "p4_rxpsoff")]) for b in ina}
print("\ndeltas against rxps off (part 4):")
for b in ina:
    for k in ("p4_rxpson", "p4_rxpsbalanced", "p4_rxpsmax"):
        d = st.mean(cur[(b, k)]) - base[b]
        print(f"  {b} {k}: {d:+.2f} mA ({100 * d / base[b]:+.0f} %)")
    for on, off in (("p3_pson", "p3_psoff"), ("p2_gon", "p2_goff")):
        d = st.mean(cur[(b, off)]) - st.mean(cur[(b, on)])
        print(f"  {b} {off} vs {on}: {d:+.2f} mA")
