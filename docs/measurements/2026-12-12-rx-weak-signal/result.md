# Result: reception at weak signal, and current under traffic

Run 12. 12. 2026 16:00 – 13. 12. 00:52 CET, 81 trains of 150 packets, protocol
`protocol.md` (deviations below). Every number here comes from `compute.py`
over `trains.tsv.gz` and `ina_fast.tsv.gz`. Marks: **measured** unless said
otherwise; TX powers are the **set** value of x8, not a calibrated power.

Validity: 81/81 trains sent exactly 150 packets; no receiver changed radio or
state during a train (0 void rows); the reference x5 received 12 150 of
12 150 packets, so the sender never failed. Images: tth `v1.19.0-tth8a3a9a0`
(XIAO zip sha256 `099515ed…`, SenseCAP zip `131692f0…`), MeshCore Czech
`v1.19.0.02-meshcz-1412` on x6.

## Answers

| question | answer |
|---|---|
| Q1 `rxgain off` sensitivity | **costs about 2 dB.** x7: loss at −1 dBm 30 % (on) vs 99 % (off), at +1 dBm 3 % vs 50 %; the SenseCAP at −9 dBm 4 % vs 19 %. Saves 0.45 mA (x4) / 0.64 mA (SenseCAP). |
| Q2 `powersaving` at weak signal | **no loss attributable to it** (differences inside the channel's swings, both directions). Saves 3.6 mA (x4) / 4.0 mA (SenseCAP). |
| Q3 rxps at weak signal | **no loss attributable to any level at this resolution** (see the table). An effect below ~15 percentage points cannot be separated from the channel. The 13–28 % of 4. 12. (#46) is **not reproduced** here. |
| Q4 stock vs tth | not run (part 5 dropped, see deviations). |
| Q5 MeshCore Czech | **void**: x6's link drifted ~3 dB below its edge (below). MeshCore Czech is no longer measured, see the last section. |
| Q6 current under traffic | the table below. |

## Current under traffic (Q6)

Median of the 1 s INA226 windows inside each train (60 s trimmed at both ends,
which removes the BLE reads), mean over the trains of a cell. SenseCAP on its
Li-ion cell (3.75 V), x4 on budka 3V3 without VBUS: both absolute.

| setting (others at default: `powersaving on`, `rxgain on`, rxps off) | SenseCAP | x4 |
|---|---|---|
| default | 9.77–9.84 mA | 6.44–6.52 mA |
| `powersaving off` | 13.80 mA (+3.96) | 10.10 mA (+3.58) |
| `set radio.rxgain off` | 9.16 mA (−0.64) | 6.07 mA (−0.45) |
| `set radio.rxps on` | 8.37 mA (−1.41, −14 %) | 6.07 mA (−0.37, −6 %) |
| `set radio.rxps balanced` | **6.91 mA (−2.86, −29 %)** | 5.28 mA (−1.16, −18 %) |
| `set radio.rxps max` | **6.06 mA (−3.71, −38 %)** | 4.90 mA (−1.54, −24 %) |

Repeat trains of one cell agree to 0.01–0.10 mA, except x4 at rxps `on`
(spread 0.49 mA, two of six trains at the rxps-off level) and `balanced`
(0.26 mA). The SenseCAP saves more than the XIAO at every rxps level; its
radio front end (and the LNA kept powered in RX) costs more while listening.

## rxps loss at the edges (Q3)

Each train is the unit (packet losses within one train are correlated by
fading, so pooled packet counts would overstate the precision). Mean / median
of the per-train loss; part 4 had 3 trains per level, x7's off and `balanced`
add the 4 trains of part 6.

| receiver, power | off | on | balanced | max |
|---|---|---|---|---|
| x7, +1 dBm | 11.8 / 6.0 % (n 7) | 12.7 / 3.3 % (n 3) | 14.2 / 14.0 % (n 7) | 11.6 / 4.7 % (n 3) |
| SenseCAP, −9 dBm | 16.7 / 2.7 % | 0.7 / 0 % | 0.9 / 0 % | 9.3 / 3.3 % |
| x4, −9 dBm | 1.1 / 1.3 % | 1.8 / 0 % | 0.7 / 0 % | 3.1 / 0 % |

The standard deviation of a single train is 12–27 percentage points at the
edge, with the same setting: the SenseCAP lost 47 % in one rxps-off train and
0 % in the next; x7 lost 2.7 % and 47 % in two rxps-off trains of part 6. x7's
off vs `balanced` (7 trains each) differs by 2.4 points against a standard
error of ~7.6 points. This bench cannot see an rxps penalty smaller than about
15 points, and it did not see a larger one.

What differs from 4. 12.: SF7 / preamble 16 / 40 B packets here, the live CZ
mesh runs SF8 with longer packets; the 4. 12. loss was measured on everyday
mesh traffic, this one on a single sender. The live-mesh observation (mast-three
14. 11., −16 % received) stays a field observation; whether it was rxps or
the channel is open.

## Sensitivity curve (Q1)

Pooled loss per power (ABBA, 2 trains each), only where the receiver is near
its edge; the others received everything.

| receiver | power | rxgain on | rxgain off |
|---|---|---|---|
| SenseCAP | −9 dBm | 4.3 % | 19.0 % |
| x4 | −9 dBm | 2.0 % | 2.3 % |
| x7 | −3 dBm | 99.7 % | – (not reached) |
| x7 | −1 dBm | 30.3 % | 98.7 % |
| x7 | +1 dBm | 3.0 % | 50.3 % |
| x7 | +3 dBm | 0 % | 0 % |

x7 with `rxgain off` at +1 dBm loses what it loses with `rxgain on` between −1
and +1 dBm: a shift of **~2 dB** (computed by reading the curve; the 2 dB steps
limit it to ±1 dB). x4 sat above its edge at every power and shows nothing.

## Deviations from the protocol

- **Pairing**: all DUTs (x4, x7, SenseCAP) ran the same setting in each train;
  the modes alternated in time (ABBA per power, part 4 order reversed every
  round) instead of swapping between x4 and x7. The reference x5 marks the
  channel.
- **rxps levels**: `on`, `balanced`, `max` (the firmware's named levels),
  not levels 1–3.
- **Part 5 (stock vs tth) dropped**, and part 6 ran without the second half
  (x6 on our image), on the user's decision.
- **Calibration**: the edges ended up at −9 dBm (SenseCAP, x4) and +1 dBm
  (x7); x6 (MeshCore Czech) had its edge at +3 dBm at the start.
- **x6 drift**: x6's last SNR at +3 dBm went from −7.75 / −8.5 (part 2) to
  −10.75 / −11.25 (part 6), and it lost 37–63 % at +5 dBm already in part 2,
  more than at +3. Its link is dominated by fading, not by the set power;
  in part 6 it received 0–17 of 150 with rxps off and `balanced` alike, i.e.
  below its edge. Part 6 says nothing about MeshCore Czech.

## MeshCore Czech: no longer measured

MeshCore Czech is distributed as binaries only, its source is closed. Every
comparison with it has to be inferred from black-box behaviour (it rewrites
prefs, switches `repeat` and its RX duty cycle on by itself, transmits with
its health reporting off, see the protocol, section 4), and every finding is
unverifiable in code. That effort is not worth it to us: **we no longer
measure it.** Its 4. 12. current figures stay in that protocol as they are;
the claim that its RX duty cycle loses 13–28 % was ours, inferred from our
own rxps, and is withdrawn there.
