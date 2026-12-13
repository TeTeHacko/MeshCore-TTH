# Measurement protocol: supply current, stock MeshCore vs. this fork

| | |
|---|---|
| date | 4. 12. 2026, 13:51–15:14 CET |
| object | XIAO nRF52840 + Wio-SX1262 (bench board x4), repeater firmware |
| question | how much current does this fork's public repeater image draw against upstream's, on the same board and settings |
| data | `ina_fast.tsv.gz` (every 1 s window of both meters), `compute.py` (all numbers below), `result.md` (its output) |

## 1. Setup

```
budka 3V3 ─► INA226 #1 (cb-fbfe18) ─► INA226 #2 (cb-4faa24) ─► 3V3 pin of x4
                                                                GND ── GND
```

- x4 is fed **only** on its 3V3 pin at ~3.26 V. No USB during a cell (USB keeps
  HFCLK and USBD up and powers the board through VBUS), no battery, nothing on
  its I2C bus (the BMP388 and x4's own INA226 were removed: a sensor driver that
  configures them differently would show up as a "firmware difference").
- Antenna on. 866.5 MHz / 62.5 kHz / SF7 / CR5 (bench frequency, CZ mesh
  modulation), TX −9 dBm, `repeat off`, both advert intervals 0, `radio.rxgain on`.
  No other bench traffic during the cells (x1 and x3 silent).

## 2. Instruments

| | |
|---|---|
| meter | 2× INA226 on LaskaKit modules, shunt 10 mΩ (tolerance not stated, **assumed ±1 %**), shunt LSB 2.5 µV = 0.25 mA |
| readout | chytra-budka firmware `v0.19.20-27-gc6f031c`, `cmd/ina_fast "3500,1000"`: no averaging, 140 µs conversions, ~800 samples/s; per 1 s window the integer sum of shunt LSBs (`isum_raw`) and the sample count `n` (chytra-budka #235) |
| the two meters | independent: each is read by its own board, so they cross-check each other's gain and offset |

## 3. Images

| | build | `firmware.bin` sha256 (prefix) |
|---|---|---|
| **tth** | this fork, `rfa/main` 387184de (= release v1.19.0+tth.20261204.2 content), env `Xiao_nrf52_repeater`, `.github/fw-flags.sh` PUB_FLAGS + `-D LORA_FREQ=866.5 -D LORA_TX_POWER=-9` | `3e7b3fa80eacaa75` |
| **MeshCore Czech** | release `v1.19.0.01` of mesh-cz/MeshCore-Czech (binary only), `Xiao_nrf52_repeater-meshcz-v1.19.0.01-85ed.zip` | `3c1fb0bc08b8cb1b` |
| **stock** | upstream tag `repeater-v1.19.0` (a2921870), env `Xiao_nrf52_repeater`, only `-D LORA_FREQ=866.5 -D LORA_BW=62.5 -D LORA_SF=7 -D LORA_CR=5 -D LORA_TX_POWER=-9` | `85cf850ccfd369dc` |

The frequency flags only change the defaults of a node without prefs; x4 kept
its prefs across all flashes and both images reported the same radio settings
(`get radio`, `get tx`, `get repeat`, intervals, `rxgain`) before each cell.

## 4. Procedure

Each image change: 3V3 off, USB on, flash (`dfu serial` / 1200 Bd touch +
`adafruit-nrfutil dfu serial`) and set, USB off, 3V3 on. Plugging the 3V3 in
is a clean power-on without USB, so every cell starts from the same kind of
boot. A cell = 120 s dropped after power-on + 600 s measured. Order:

| cell | image | `powersaving` |
|---|---|---|
| Z1 | -- (DUT disconnected, bus at 3.27 V) | |
| A1 | tth | on (our default) |
| S2 | stock | on |
| S1 | stock | **off** (upstream's default) |
| A2 | tth | on |
| C | MeshCore Czech | on (rxps off, the same settings as A) |
| C2 | MeshCore Czech | on, rxps `balanced` (its fresh-install default, per its CLI manual) |
| Z2 | -- (DUT disconnected) | |

A1 and A2 bracket the stock cells, so a drift of the rig shows as A1 ≠ A2.

## 5. Evaluation

Per meter: I = Σ`isum_raw` · 2.5 µV / (Σn · 10 mΩ) − I₀, with I₀ the mean of
Z1 and Z2. The zero is taken **at the same bus voltage as the cells**: at 0 V
on the bus the same meters read within ±0.08 mA of zero instead of ∓0.116 mA, i.e. the
INA226 offset depends on the common-mode voltage.

Uncertainty after GUM:

| component | type | value |
|---|---|---|
| statistics within a cell | A | SEM of the 1-minute block means (blocks, not 1 s windows: those are correlated) |
| repeatability between cells | A | \|A1 − A2\| / √2, applied to every cell |
| shunt tolerance | B | 1 % / √3 of the reading (assumed rectangular) |
| INA226 gain error | B | 0.1 % / √3 of the reading (datasheet max) |
| residual offset | B | half of \|Z1 − Z2\| / √3 |

u_c = √(Σu²), expanded U = 2·u_c (k = 2, ~95 %). For a **difference** of two
configurations the offset cancels and the gain errors act on the difference
only, so differences are known much better than absolute values.

## 6. Results

Measured values (offset-corrected, `compute.py` → `result.md`):

| cell | cb-fbfe18 | cb-4faa24 | E_n of the two |
|---|---|---|---|
| A1 tth | 6.865 mA | 6.874 mA | 0.08 |
| S2 stock + powersaving | 7.273 mA | 7.259 mA | 0.11 |
| S1 stock as shipped | 10.121 mA | 10.131 mA | 0.06 |
| A2 tth | 6.867 mA | 6.878 mA | 0.09 |
| C MeshCore Czech | 7.353 mA | 7.349 mA | 0.04 |
| C2 MeshCore Czech, rxps balanced | 5.452 mA | 5.451 mA | 0.01 |

- zero: −0.119 / −0.116 mA (#1), +0.114 / +0.117 mA (#2) at the start / end;
  drift 3–4 µA over 80 min;
- SEM within a cell: 0.2–3 µA;
- repeatability A1 → A2 after two image swaps: **2.5 µA and 3.4 µA**;
- the two meters agree within 0.009–0.014 mA (0.1–0.2 %), E_n ≤ 0.11: far inside
  the assumed 1 % shunt tolerance, which therefore dominates U and is
  conservative.

**Result** (mean of the two meters, U for k = 2):

| configuration | current | against tth |
|---|---|---|
| **tth release** (`powersaving on`, as provisioned) | **(6.87 ± 0.08) mA** | -- |
| stock v1.19.0, `powersaving on` set by hand | (7.27 ± 0.09) mA | **+(0.40 ± 0.01) mA** |
| **stock v1.19.0 as shipped** (`powersaving off`) | **(10.13 ± 0.12) mA** | **+(3.26 ± 0.04) mA** |
| MeshCore Czech v1.19.0.01, `powersaving on`, rxps off | (7.35 ± 0.09) mA | +(0.48 ± 0.01) mA |
| MeshCore Czech with its default rxps `balanced` | (5.45 ± 0.17) mA | −(1.42 ± 0.23) mA |

## 6a. Independent check of the meters' gain

The agreement of the two INA226 says nothing about a gain error both share
(shunts from one batch). So x4 was replaced by a 680 Ohm resistor (15:34-15:56,
`calibration.tsv.gz`) and the shunt current compared with I = U / R: U from the
INA226 bus channel at the resistor (3.260 V, gain error <= 0.1 %, checked with
the multimeter: 3.26 V), R with a Mastech M-830B (3 1/2 digits; 2000 Ohm range
+-(0.8 % + 2 d), leads 0.4-0.9 Ohm).

| | cb-fbfe18 | cb-4faa24 |
|---|---|---|
| shunt current, zero taken with the resistor unplugged | 4.868 mA | 4.884 mA |
| U / R with R = 688 Ohm (first reading) | 4.738 mA (+2.7 %) | (+3.1 %) |
| U / R with R = 676.5 Ohm (second reading, minus leads) | 4.819 mA (**+1.0 %**) | (**+1.3 %**) |

The two readings of the same resistor differ by 1.6 %: the multimeter's
repeatability, not the meters', limits this check. With the second, careful
reading the INA226 agree with the reference within its uncertainty (~+-1.5 %),
so **no correction is applied** and the assumed +-1 % shunt tolerance stands,
now checked independently. A better absolute figure needs a 4 1/2-digit meter
or a 0.1 % resistor. Differences between configurations are not affected (a
gain error scales them by the same 1 %).

## 7. Conclusion

On the same board and settings the fork's repeater draws **32 % less** than
upstream's image as shipped: (6.87 ± 0.08) mA against (10.13 ± 0.12) mA. Most
of it is `powersaving` (upstream ships it off): 2.86 mA. The code changes of the
fork save the remaining (0.40 ± 0.01) mA against stock with `powersaving` on.

The CC310 sleep insomnia (+3.3 mA, `docs/power.md`) does **not** show in the
stock image: stock with `powersaving on` sits at 7.27 mA, not ~10.5. That
insomnia was measured on our own builds with BLE; it is not an upstream
regression that the fork fixes for this board.

MeshCore Czech with the same settings draws about what stock does (+0.08 mA); its
lower figure with its own defaults is the RX duty cycle. An earlier version of
this paragraph said that duty cycle loses 13-28 % on a weak link: that number
was our own rxps (#46), never measured on MeshCore Czech, and the 12. 12. bench
did not reproduce it for our rxps either
(`../2026-12-12-rx-weak-signal/result.md`). MeshCore Czech is closed source and
is no longer measured. C and C2 came an hour after
A2 and are not bracketed by an A cell; at a repeatability of 3 µA that does not
matter against the 0.5-1.4 mA differences. C2's capture was restarted mid-cell
(16:42:55), its window starts there, the image had run since 16:29:41.

Not covered: other boards (absolute numbers are this XIAO's), BLE builds
(`*-observer`), GPS, the radio's TX share (no traffic in the cells).
