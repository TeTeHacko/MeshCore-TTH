# SenseCAP Solar: charging below 0 °C

The SenseCAP Solar Node P1 / P1-Pro **does not charge at all below 0 °C**. On a
mast in winter that means the panel works and the cells still run flat. One
resistor moves the cold limit down to about −7.5 °C and leaves the hot limit
where it is. This page is the measured how-to.

## What the hardware does

From Seeed's block diagram (`solar_node_diagram.png` on the Seeed wiki; no
schematic is published) and measurements on the bench, 5. 12. 2026:

- Solar 5 W and USB-C each go through an ideal diode into one **CN3165** charger
  (max 6 V, 0.99 A). The node itself hangs on the cells, so it keeps running from
  the battery while charging is blocked.
- A **10 kΩ / B3950 NTC** on a two-wire cable, taped to the battery holder by
  `BAT−`, feeds the charger's TEMP input. Seeed specifies charging at
  **0–50 °C** (discharge −40–60 °C).
- The charger has **no line to the MCU**: its CHRG / DONE outputs only drive the
  red and green LEDs. Firmware can neither see nor switch charging.
- The carrier board ("Meshtastic Repeater KPT v1.2", XIAO nRF52840 Plus) has an
  SWD test point.

What it looks like on a mast (tth-remote-mast, 21. 11. – 5. 12. 2026, box
temperature from the node, max per 3 h):

| period | box temperature | battery | charging |
|---|---|---|---|
| 21. 11. – 1. 12. | −2 … −8.5 °C | 3823 → 3300 mV, steadily | **none**, sunny days included |
| 2. – 5. 12. | 0 … +6.7 °C | 3250 → 3410 mV in waves | yes, +60 … +140 mV a day |

About −40 mV a day without charging, i.e. ~25 mA on the 13.4 Ah pack.

## The modification: a resistor across the NTC

A resistor **in parallel with the NTC** lowers the resistance the charger sees,
so the cold limit moves down while the hot one barely moves. Do **not** short or
remove the NTC: a sealed box in summer sun reaches 60 °C, and the hot limit is
the one that protects the cells there.

**Where:** the two empty through-holes marked **`NTC`** on the left edge of the
carrier board, next to the `PWR` button. They are wired straight across the NTC
connector, so a leaded resistor soldered there sits in parallel with the NTC
without touching the cable.

![100 kΩ in the NTC holes](_assets/sensecap-solar-ntc-100k.jpg)

**Which value** (the charger switches where NTC‖R equals the factory NTC
resistance at 0 °C, 33.6 kΩ; the hot side at 3.59 kΩ):

| resistor | cold limit | hot limit |
|---|---|---|
| none (factory) | 0 °C | 50 °C |
| **100 kΩ** | **−7.5 °C** | ~49 °C |
| 68 k + 22 k in series (90 kΩ) | −8.5 °C | ~49 °C |
| 55 k + 22 k in series (77 kΩ) | −10.4 °C | ~49 °C |
| 68 kΩ | −12.3 °C | ~49 °C |
| 47 kΩ | −21.8 °C | ~48 °C |
| 22 kΩ | never stops (no cold limit) | — |

**100 kΩ** is the conservative choice and covers most winter days measured on
remote-mast. Do not go below about −10 °C.

Why this is acceptable for the cells: the 5 W panel puts roughly 0.02–0.07 C
into the 4 × 18650 pack (13.4 Ah), the gentlest regime there is. A Meshtastic
community report (YYCMesh, Calgary) charged Li-ion below freezing at under 0.1 C,
mostly under 0.05 C, for two winters without a failed cell; it quotes ~0.02 C as
the "safe" figure. That is anecdotal, not a controlled test, and it is why the
limit stays at −7.5 … −10 °C rather than disappearing.

## Check it with a multimeter

Cells out, USB unplugged, probes into the two `NTC` holes (or across the resistor
once it is in):

| state | expected | measured 5. 12. 2026 (26.7 °C) |
|---|---|---|
| NTC cable unplugged, no resistor | the charger's own network, ~30 kΩ | 29.9 kΩ |
| NTC cable unplugged, 100 kΩ in | 100 k ‖ 29.9 k ≈ 23 kΩ | 23.1 kΩ |
| NTC plugged in, 100 kΩ in | NTC ‖ 100 k ‖ 29.9 k ≈ 6.3–6.6 kΩ | 6.2 kΩ |

The ~30 kΩ network sits in parallel in both states, so it does not shift the
switching point; the table above holds. If the holes read 0 Ω or open, they are
not on the NTC node on your board revision: put the resistor across the NTC
connector instead.

Not done yet: the functional cold test (NTC end in ice and salt, watch the red
charging LED go out). The −7.5 °C figure is computed from the B3950 curve and
matches the in-circuit measurements above.

## Later: firmware in the loop

The board gives firmware nothing to work with today. A future revision of the
modification could switch the extra resistor through a small MOSFET from a free
GPIO (default off = factory limits, so a hung firmware falls back to the safe
state), route CHRG to a second GPIO so the node reports whether it charges, and
put a temperature sensor on the cells over Grove I²C (the firmware's temperature
is the MCU's, not the battery's).
