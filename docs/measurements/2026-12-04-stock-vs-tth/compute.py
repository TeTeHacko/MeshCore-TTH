#!/usr/bin/env python3
"""Recompute the stock-vs-tth current measurement of 4. 12. 2026 from ina_fast.tsv.gz.

    python3 compute.py            # prints the tables of protocol.md

Every number in protocol.md comes out of this script; nothing is typed in by hand.
Model per meter:  I = sum(isum_raw) * 2.5 uV / (sum(n) * R_shunt) - I0
  I0      = zero (DUT disconnected, same bus voltage ~3.27 V), mean of the two zero windows
Uncertainty (GUM): type A = SEM of 1-minute block means; repeatability = |A1 - A2| / sqrt(2)
(applied to every cell); type B = shunt tolerance 1 % and INA226 gain error 0.1 %
(rectangular, /sqrt(3), proportional to the current), residual offset = half the difference
of the two zeros (rectangular). Expanded U = 2 u_c (k = 2, ~95 %).
"""

import gzip
import math
import statistics
from pathlib import Path

LSB_UV = 2.5
SHUNT_TOL = 0.01  # assumed: LaskaKit module, tolerance not stated -- 1 % is the usual part
GAIN_ERR = 0.001  # INA226 datasheet, gain error max 0.1 %
SETTLE = 120  # s dropped after power-on
CELL = 600  # s measured after that

ZEROS = {"Z1": (1796389154 - 480, 1796389154 - 10), "Z2": (1796393425, 1796393633)}
CELLS = {  # power-on (first window with current) of each cell
	"A1": 1796389154,  # tth public image, powersaving on
	"S2": 1796390528,  # stock v1.19.0, powersaving on
	"S1": 1796391376,  # stock v1.19.0, powersaving off (upstream default)
	"A2": 1796392588,  # tth again
	"C": 1796397122,  # MeshCore Czech v1.19.0.01, powersaving on, rxps off (same settings as A)
	# MeshCore Czech with its fresh-install default rxps balanced, powersaving on: running since
	# 16:29:41, the capture was restarted at 16:42:55 -> measured window starts there
	"C2": 1796398975 - 120,
}
METERS = ("cb-fbfe18", "cb-4faa24")

rows = []
with gzip.open(Path(__file__).with_name("ina_fast.tsv.gz"), "rt") as f:
	for ln in f:
		if ln.startswith("#"):
			continue
		ts, meter, n, isum, sh, v = ln.split("\t")
		rows.append((float(ts), meter, int(n), int(isum), int(sh), float(v)))


def window(meter, t0, t1):
	return [r for r in rows if r[1] == meter and t0 <= r[0] <= t1]


def current(sel):
	return sum(r[3] for r in sel) * LSB_UV / (sum(r[2] for r in sel) * sel[0][4])  # mA


def block_sem(sel):
	blocks = {}
	for r in sel:
		blocks.setdefault(int(r[0] // 60), []).append(r)
	means = [current(b) for b in blocks.values() if len(b) > 20]
	return statistics.stdev(means) / math.sqrt(len(means)), len(means)


res = {}
for m in METERS:
	z = {k: current(window(m, *t)) for k, t in ZEROS.items()}
	i0 = (z["Z1"] + z["Z2"]) / 2
	u_off = abs(z["Z1"] - z["Z2"]) / 2 / math.sqrt(3)
	cells = {}
	for c, t in CELLS.items():
		sel = window(m, t + SETTLE, t + SETTLE + CELL)
		sem, nb = block_sem(sel)
		cells[c] = {"I": current(sel) - i0, "semA": sem, "blocks": nb, "V": statistics.mean(r[5] for r in sel),
		            "samples": sum(r[2] for r in sel)}
	u_rep = abs(cells["A1"]["I"] - cells["A2"]["I"]) / math.sqrt(2)
	for c in cells.values():
		u_b = c["I"] * math.hypot(SHUNT_TOL, GAIN_ERR) / math.sqrt(3)
		c["u"] = math.sqrt(c["semA"] ** 2 + u_rep**2 + u_b**2 + u_off**2)
		c["U"] = 2 * c["u"]
		c["u_rel_dev"] = math.sqrt(c["semA"] ** 2 + u_rep**2)  # what does not scale with the meter's gain
	res[m] = {"z": z, "i0": i0, "u_off": u_off, "u_rep": u_rep, "cells": cells}

print("## Zero (DUT disconnected)\n\n| meter | Z1 | Z2 | I0 used | residual offset u |\n|---|---|---|---|---|")
for m, r in res.items():
	print(f"| {m} | {r['z']['Z1']:+.4f} mA | {r['z']['Z2']:+.4f} mA | {r['i0']:+.4f} mA | {r['u_off']:.4f} mA |")

print("\n## Cells\n\n| cell | meter | bus V | samples | 1-min blocks | I | u_A (SEM) | u_c | U (k=2) |\n|---|---|---|---|---|---|---|---|---|")
for c in CELLS:
	for m in METERS:
		x = res[m]["cells"][c]
		print(f"| {c} | {m} | {x['V']:.3f} | {x['samples']} | {x['blocks']} | {x['I']:.3f} mA | {x['semA']:.4f} | {x['u']:.3f} | ±{x['U']:.3f} mA |")

print("\n## Repeatability A1 vs A2\n")
for m in METERS:
	print(f"- {m}: |A1 - A2| = {abs(res[m]['cells']['A1']['I'] - res[m]['cells']['A2']['I']) * 1000:.1f} uA, u_rep = {res[m]['u_rep'] * 1000:.1f} uA")

print("\n## Agreement of the two meters (E_n = |I1 - I2| / sqrt(U1^2 + U2^2), <= 1 agrees)\n")
print("| cell | cb-fbfe18 | cb-4faa24 | difference | E_n |\n|---|---|---|---|---|")
for c in CELLS:
	a, b = (res[m]["cells"][c] for m in METERS)
	print(f"| {c} | {a['I']:.3f} | {b['I']:.3f} | {abs(a['I'] - b['I']):.3f} mA | {abs(a['I'] - b['I']) / math.hypot(a['U'], b['U']):.2f} |")

print("\n## Result (mean of both meters; differences against A = mean of A1 and A2)\n")
print("| configuration | I | U (k=2) | vs tth | relative |\n|---|---|---|---|---|")
comb = {}
for c in CELLS:
	xs = [res[m]["cells"][c] for m in METERS]
	comb[c] = (statistics.mean(x["I"] for x in xs), max(x["U"] for x in xs), xs)
A = (comb["A1"][0] + comb["A2"][0]) / 2
for c, label in (("A1", "tth release, powersaving on"), ("A2", "tth release, again"),
                 ("S2", "stock v1.19.0 + powersaving on"), ("S1", "stock v1.19.0 as shipped (powersaving off)"),
                 ("C", "MeshCore Czech v1.19.0.01, powersaving on, rxps off"),
                 ("C2", "MeshCore Czech, its default rxps balanced, powersaving on")):
	i, U, xs = comb[c]
	d = i - A
	# a difference: offsets cancel, the gain errors act on |d| only; deviations from repeatability stay
	u_d = math.sqrt(sum(x["u_rel_dev"] ** 2 for x in xs) / len(xs) * 2 + (abs(d) * math.hypot(SHUNT_TOL, GAIN_ERR) / math.sqrt(3)) ** 2)
	rel = f"{100 * d / i:+.1f} % of this" if c[0] in "SC" else ""
	print(f"| {label} | {i:.3f} mA | ±{U:.3f} | {d:+.3f} ± {2 * u_d:.3f} mA | {rel} |")
