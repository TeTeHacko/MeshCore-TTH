# Measurement protocol: supply current of a repeater on XIAO ESP32-S3 + Wio-SX1262

| | |
|---|---|
| date | 31. 12. 2026, 19:11–20:06 CET; second round 20:15–22:22 (section 8); third round on the 5 V pin from 22:46 into 1. 1. 2027 (section 9) |
| object | XIAO ESP32-S3 + Wio-SX1262 (header modules, **no camera**), repeater firmware, **OTA bench build** (not a public release) |
| question | what does this board draw as a repeater: idle with `powersaving` off and on, `rxgain`, transmitting, starting up; second round: `radio.rxps`, 80 MHz, Wi-Fi access point; third round: the charge of each thing the node does, upstream, companion BLE |
| data | `ina_fast.tsv.gz` (every window of the INA226), `marks.tsv` (cell and event times), `sensors.tsv` (spot readings of both INA226), `radio.log` (settings read back over the air), `compute.py` (all numbers), `result.md` (its output) |

## 1. Setup

```
budka 3V3 ─► INA226 0x40 (shunt 10 mOhm, cb-4faa24) ─► 3V3 pin of the XIAO ESP32-S3
                                             GND ── MOSFET (channel 8) ── GND of the budka
```

- The board is fed **only** on its 3V3 pin. No USB, no battery, no other wire.
- The same budka also feeds a second board (XIAO nRF52840, ~10 mA) through a
  second INA226 at 0x41; it was not touched.
- The ground is switched by a MOSFET. **Its drain–source drop was not
  measured**: the bus voltage is read before it, so the board sees a little
  less, and P = I × bus voltage includes the switch.
- The antenna was connected the whole time, in both rounds (confirmed by the
  owner of the bench). Radiated power was not measured.

## 2. Board and firmware

| | |
|---|---|
| env | `Xiao_S3_repeater_ota` (branch `TeTeHacko/esp32-ota`, source `764f0be02`), reports `v1.19.0-tth764f0be (Build: 261231 1516)` |
| build | bench flags and a throwaway OTA signer; **without** `WITH_RX_POWERSAVING` (no `radio.rxps`), no BLE, Wi-Fi not started |
| CPU | board default 240 MHz (`ESP32_CPU_FREQ` not set) |
| radio | 869.85 MHz / 62.5 kHz / SF7 / CR5, TX −9 dBm unless said otherwise, `radio.rxgain on` unless said otherwise |
| node | `repeat off`, both advert intervals 0 |

`powersaving on` on ESP32 is **light sleep**: the MCU sleeps until the radio's
DIO1 or a 30 s timer wakes it, first 120 s after boot.

## 3. Instruments

| | |
|---|---|
| meter | one INA226 on a LaskaKit module, shunt 10 mΩ (tolerance not stated, **assumed ±1 %**), shunt LSB 2.5 µV = 0.25 mA. **One meter only**: its gain is not cross-checked (on 4. 12. two such meters agreed within 0.2 %) |
| idle cells | `ina_fast` `int` mode: AVG 4, shunt 8.244 ms, gapless integration, 1 s windows |
| TX and start | `ina_fast` `fast` mode: 140 µs conversions, 20 ms windows |
| zero | channel 8 off (ground open) at the same bus voltage: before the idle cells (Z1), after them (Z2), after the TX runs (Z3), 2 min each |

The settings were read back over the air before and after every idle cell
(`powersaving`, `get radio`, `get tx`, `get repeat`, `get radio.rxgain`, both
advert intervals, status counters), through a bench companion on the desk
(`radio.log`). No window contains our own queries.

## 4. Procedure

- **Idle:** five cells in the order A1 (powersaving off) · B1 (on) · C (on,
  rxgain off) · B2 (on) · A2 (off), each 30 s settle + 300 s. That is A/B/A for
  `powersaving` with a nested A/B/A for `rxgain`.
- **Reception during the cells:** between the read-back before and after each
  cell the node's `nb_recv` rose by exactly 9, which is our own login and
  queries: nothing else was heard in any window. The link to the companion was −53/−54 dBm, SNR ~12; every query
  with `powersaving on` was answered at the first attempt. Weak-signal reception
  in light sleep was **not** tested.
- **TX:** per power level `set tx`, then 5 × `advert.zerohop` (≈ 325 ms airtime
  each at SF7) and the command replies (≈ 150 ms); −9, 0, 10, 14 dBm, then −9
  again and read back. About 2.5 s of airtime per level. Nothing above 14 dBm:
  the budka's 3V3 and the MOSFET are not verified for more.
- **Start:** channel 8 off and on, four times.

## 5. Evaluation

I = Σ`isum_raw` · 2.5 µV / (Σn · 10 mΩ) − I₀. I₀ = mean of the zero windows of
the same mode (`int` +0.17 mA, `fast` +0.14 mA). Uncertainty of an idle cell
(GUM): type A = SEM of 1-minute block means, repeatability = |X1 − X2| / √2 of
the repeated cells, type B = shunt 1 %, INA226 gain 0.1 %, half the spread of the
zeros; U = 2·u_c.

## 6. Results

| mode (receive only, TX −9 dBm) | current | bus voltage | power |
|---|---|---|---|
| `powersaving off` | **(70.15 ± 0.93) mA** | 3.26 V | 229 mW |
| `powersaving on` | **(8.98 ± 0.16) mA** | 3.29 V | 30 mW |
| `powersaving on`, `rxgain off` | (8.56 ± 0.15) mA | 3.29 V | 28 mW |

`powersaving` saves (61.17 ± 0.83) mA, `rxgain off` (0.42 ± 0.17) mA.

Transmitting (`powersaving off`; whole node, plateau):

| set power | −9 dBm | 0 dBm | 10 dBm | 14 dBm |
|---|---|---|---|---|
| node | 81.2 mA | 87.4 mA | 101.1 mA | 123.2 mA |
| added to the awake node | 11.0 mA | 16.9 mA | 30.6 mA | 52.6 mA |
| peak sample | 87.4 mA | 94.7 mA | 107.1 mA | 129.7 mA |
| lowest bus voltage in the run | 3.241 V | 3.241 V | 3.235 V | 3.229 V |

Start after power-on: steady awake current after **2.3–2.7 s**, ~40 mA mean over
that time, peak sample 93 mA, bus never under 3.24 V. The budka did not restart
at any of the four switch-ons.

### Against the XIAO nRF52840 + Wio-SX1262

The same radio module, fed the same way on 3V3 (`docs/power.md`). The nRF52840
figures are this fork's public images on their own dates and presets (866.5 or
869.85 MHz), not the same run.

| | ESP32-S3 | nRF52840 | nRF52840 measured |
|---|---|---|---|
| idle, `powersaving on` | 8.98 mA, 30 mW | 6.87 mA, 22 mW | 4. 12., BLE off, 3.26 V |
| idle, `powersaving off` | 70.15 mA, 229 mW | 10.02 / 10.20 mA, ~33 mW | 29. 12., two boards, BLE advertising, 3.28 V |
| `rxgain off` | −0.42 mA | −0.45 to −0.51 mA | November |
| TX adds, −9 / 0 / 14 dBm | 11.0 / 16.9 / 52.6 mA | 10.5 / 16.4 / 52.0 mA | 29. 12. |
| TX adds, 10 dBm | 30.6 mA | not measured | |
| start-up | 2.3–2.7 s | not measured | |

What the transmitter adds is the radio's and matches within 0.6 mA. The
difference between the boards is the MCU: awake, the ESP32-S3 draws seven times
as much; in light sleep the node is 2.1 mA above the nRF52840.

## 7. The second board's supply sagged (not this board)

The INA226 at 0x41 read a falling bus voltage for the other board during the
session, at an unchanged ~10 mA, also with channel 8 off; the measured board's
side stayed at 3.26–3.29 V. So the cause is in that board's own branch.

| time | 0x41 bus | note |
|---|---|---|
| ~19:04, 19:11 | 3.25 V | before the measured board was replugged |
| 19:18 | 3.22 V | after replugging, channel 8 off |
| 19:20 | 3.18 V | channel 8 on |
| 19:23–19:29 | 3.19–3.24 V | |
| 19:35–19:46 | 3.20 → 3.15 V | |
| 19:47–19:52 | 3.14–3.15 V | lowest |
| 19:53–19:55 | 3.18 V | channel 8 off |
| 19:57–20:02 | 3.16 V | all four TX runs, before and after each |
| 20:03–20:05 | 3.18–3.19 V | channel 8 off |
| 20:06 | 3.17 V | channel 8 on |
| 20:09 | 3.25 V | after the session, channel 8 on: back where it started |

The measured board moves that reading by 0.02 V. The reading could not be taken
during a pulse (it is polled, the pulses last 0.3 s).

## 8. Second round (31. 12., 20:15–22:22): rxps, 80 MHz, Wi-Fi access point

Same wiring, bench, meter and method; the board stayed on the budka and was never
on USB. Data: `r2-ina_fast.tsv.gz`, `r2-marks.tsv`, `r2-sensors.tsv`,
`r2-radio.log`, `r2-push.log` (both delta transfers), `compute_r2.py` (all
numbers), `result_r2.md` (its output).

### 8.1 How the images got on the board

Firmware sources as in the first round (the build reports `tth4776f04`; between
`764f0be02` and it only tools and docs changed).

| image | flags added | way | notes |
|---|---|---|---|
| rxps | `-D WITH_RX_POWERSAVING` | `start ota` of this fork's own image, upload over its Wi-Fi access point (1 227 376 B) | the planned signed delta did not fit: **91 366 B against a 57 344 B patch area**, and a full image is not accepted over the mesh |
| 80 MHz | + `-D ESP32_CPU_FREQ=80` | signed delta over LoRa from the bench companion, 22 882 B package | about 9 min at a 10 % duty budget, 97 s airtime; applied and confirmed |
| back to 240 MHz | rxps only, newer build time | signed delta over LoRa, 22 894 B | the board ends on this image |

The Wi-Fi upload **works on this board**: the node restarted about 8 s after the
upload began and answered over the radio with the new version and unchanged
settings. The HTTP client got no final status (only `100 Continue`, then nothing
until its 180 s limit), so judge the result by the node, not by the client.
Whether that start was a trial boot with rollback was not checked.

### 8.2 The Wi-Fi access point of `start ota` (measured once, about 24 s)

| phase | mean | peak sample | bus voltage mean | lowest |
|---|---|---|---|---|
| before | 71 mA | 86 mA | 3.261 V | 3.248 V |
| access point up, nobody uploading | **151 mA** | 458 mA | 3.228 V | 3.107 V |
| upload | **173 mA** | **470 mA** | 3.220 V | **3.105 V** |

**This broke the limits set for the bench** (3.15 V for this board's branch, no
sudden step over 0.05 V for the other board on the same rail). The budka takes
its 3V3 from the regulator of its own XIAO, about 500 mA maximum by the budka's
wiring notes, and feeds itself from it too: a 470 mA peak of the measured board
is at the edge. The budka did not restart and the other board read 3.24 V and
10 mA afterwards. **Wi-Fi was not switched on again on this wiring.**

### 8.3 `radio.rxps`

Cells of 300 s in the order P0 (`powersaving off`) · A1 (on, rxps off) · B
(balanced) · A2 (off) · C (max) · A3 (off) · P1 (`powersaving off`).

| `powersaving on`, `rxgain on` | current | against rxps off in the cells around it |
|---|---|---|
| rxps off (A1, A2, A3) | 8.98 / 8.89 / 8.89 mA | (first round: 8.98 mA) |
| **balanced** (level 6) | **(7.23 ± 0.39) mA** | **(−1.70 ± 0.33) mA** |
| **max** (level 8) | **(6.53 ± 0.27) mA** | **(−2.36 ± 0.24) mA** |

`powersaving off` in the same round: 70.11 and 69.89 mA. rxps with `powersaving
off` was not measured.

- **Reception:** after every cell the companion sent five numbered channel
  messages, 6 s apart; the node's receive counter rose by six each time (the five
  and the closing status request) with no receive error, in every mode. That is
  a **strong signal only** (−53 dBm, SNR ~12) from a sender with a 32-symbol
  preamble. It says nothing about weak signals; on a live mesh an earlier rxps
  build lost packets (`docs/power.md`, RX duty cycle).
- In both duty-cycling cells one window every 60 s (at 27, 87, 147, 207, 267 s)
  has a sample of 39–60 mA; it adds less than 0.05 mA to the mean. The cause was
  not identified.
- In cell B the node went to the rxps-off level (8.9 mA) from 277 s to the end of
  the window, with no packet counted; the cause was not identified. The 7.23 mA
  includes it (hence the wider uncertainty); the median minute is 7.10 mA.

### 8.4 80 MHz (`powersaving off`)

**(44.13 ± 0.57) mA** at 80 MHz against about 70 mA at 240 MHz (cells E, P1 and P2
in `result_r2.md`). Five of five messages received. Measured only awake and
receiving: not with `powersaving on`, not transmitting, not weak signals.

## 9. Third round: fed on the 5 V pin, what each thing costs

Data: `r3-ina_fast.tsv.gz`, `r3-marks.tsv`, `r3-sensors.tsv`, `r3-radio.log`,
`r3-ota.log`, `compute_r3.py` (all numbers), `result_r3.md` (its output).

### 9.1 Wiring and what it changes

```
PC USB port (500 mA for both) ─► XIAO nRF52840 (bench companion) ─ 5V pin ─► INA226 0x40 ─► 5V pin of the XIAO ESP32-S3
                                                       GND of the ESP32-S3 ── MOSFET (channel 8) ── GND of the budka
```

- No USB in the ESP32-S3, no battery. The XIAO that feeds it is the same one
  that sends the test messages: it must not restart, and it stayed silent while
  the access point was up. It did not re-enumerate during the round; over its
  sends the board's bus voltage moved by a few mV (`result_r3.md`).
- **The INA226 reads the current of the ESP32-S3 only**, and the bus voltage
  before the MOSFET: the drop on the MOSFET is not seen.
- Supply path (USB port, the other XIAO, leads, shunt): about **0.9 Ω** from a
  straight line of bus voltage against current over all fast windows, 1.9 Ω from
  the single lowest sample of the access point.
- **The charger and its LED are part of every number.** The red charge LED of
  the XIAO lit for about 30 s after 5 V was applied and then stayed very faintly
  glowing — what Seeed describes for a board without a battery. Idle cells start
  at least 1 min after power-on. The 5 V figures are not a pure converter
  efficiency against the 3V3 ones.
- Same radio settings and node settings as before (869.85 MHz, 62.5 kHz, SF7,
  CR5, −9 dBm, `repeat off`, adverts 0).

### 9.2 Method

- **Cells** as before (1 s gapless windows), zero from channel 8 off before and
  after (+0.17 mA).
- **Single events** (100 ms gapless windows): the charge is the integral of the
  current over a fixed window after the send (1.8–3.0 s), minus the mean of the
  rest of the series. 5 to 8 events per series; a series of 40 as the control.
  The spread of repeated events is under 15 %, except where the code itself
  draws a random delay (forwarding).
- **TX and access point:** 20 ms windows.
- A current at 5 V is turned into 3V3 by ×1.29, the mean ratio of the two idle
  currents of the same image (`powersaving off` 70.04 / 54.74 mA, on
  8.92 / 6.83 mA; in power 84 and 85 %).

### 9.3 The blocks

Our repeater, `powersaving on` unless said; charge = above the sleeping,
listening node. "3V3" is converted, not measured.

| block | current (5 V) | duration | charge 5 V | charge 3V3 |
|---|---|---|---|---|
| asleep, radio listening | 6.83 mA | — | — | (8.92 mA measured) |
| timer wake every 30 s | — | ≪ 1 s | 0.1 mAs (0.003 mA) | 0.13 mAs |
| awake, listening, 240 MHz | 54.74 mA | — | — | (70.04 mA measured) |
| awake, 80 MHz | (34 mA, converted) | — | — | (44.13 mA measured, round 2) |
| short packet received, not forwarded | — | MCU awake < 0.1 s | 0.16 mAs | 0.20 mAs |
| 128-character packet received, not forwarded | — | — | −0.05 mAs (zero within noise) | ≈ 0 |
| status request for us + reply | 53 mA awake, then TX asleep | 0.24 s awake | 15.9 mAs | 20.5 mAs |
| admin login + reply | the same | 0.23 s awake | 15.3 mAs | 19.7 mAs |
| forwarded: waiting for the random delay | 53 mA | 0.22 s mean (0–0.48 s) | 46.1 mA × wait | 59.5 mA × wait |
| forwarded: transmission (MCU asleep) + fixed work | sleep + 8.3 mA | airtime 0.214 s | 2.05 mAs | 2.6 mAs |
| forwarded packet, total | | | 12.0 mAs (mean of 26) | 15.5 mAs |
| transmitting at −9 / 0 / 10 / 14 dBm, added to the awake node | 8.7 / 13.6 / 25.0 / 43.7 mA | airtime | | 11.3 / 17.6 / 32.4 / 56.5 mA |
| short packet, `radio.rxps balanced` | node 5.39 mA between events | | 0.36 mAs | 0.46 mAs |
| short packet, `radio.rxps max` | node 4.94 mA between events | | 0.47 mAs | 0.61 mAs |
| restart (`reboot`), MCU awake anyway | 39–70 mA | steady after 5.5 s | ≈ 0 | |
| power-on | 0 → 55 mA | steady after 2.8 s | 55 mA from then on | |
| first 120 s after boot with `powersaving on` (from the code) | 54.7 mA | 120 s | 5.7 As = 1.6 mAh | |
| Wi-Fi access point of `start ota` | 110–127 mA, peaks 416 mA | while it is up | | |
| foreign packet dropped | = "received, not forwarded" (a flood with `repeat off`) | | | |
| duplicate packet dropped | **not measured** | | | |
| companion BLE: advertising / connected idle | 118.07 / 115.91 mA | — | — | (151 mA, converted) |
| companion BLE: one message sent (−9 dBm) | | airtime | 1.9 mAs | 2.5 mAs |
| companion BLE: one message received | | | ≈ 0 (−0.2 ± 0.3 mAs) | ≈ 0 |
| `poweroff` | < 0.25 mA (the meter's resolution) | — | — | |

Notes:
- A packet that is only received costs next to nothing: the MCU is awake for a
  few tens of ms and the radio listens anyway.
- With `rxps` the node between packets draws less, but a packet keeps the radio
  in continuous receive for its whole airtime, so each one costs more.
- What costs is **transmitting**, and not the transmitter: the MCU stays awake
  while the packet waits in the queue (`hasPendingWork`), at 46 mA over sleep,
  and sleeps again while the radio sends it.

### 9.4 Forwarded packets and the control series

26 forwarded packets give charge = 2.05 mAs + 46.1 mA × awake wait (residual
0.5 mAs). The code draws the delay evenly from 0 to 2.5 airtimes
(`getRetransmitDelay`, `txdelay 0.5`): mean 0.267 s, longest 0.53 s; measured
mean 0.216 s, longest 0.48 s.

The control series (40 channel messages 2.5 s apart, `repeat on`, another
spacing than the series the blocks come from): the node forwarded 18 of the 40
(it received all of them; which limiter held the rest back was not checked).

| | mean current |
|---|---|
| measured | 9.10 mA |
| computed from the blocks of the 6 s series | 9.18 mA (+1 %) |
| computed with the delay the code draws | 9.58 mA (+5 %) |

`repeat on` was set only for the forwarding and control series and read back
`off` after each.

### 9.5 Upstream `repeater-v1.19.0`

Built from the tag with the bench radio settings as build defaults (869.85 MHz,
62.5 kHz, SF7, CR5, −9 dBm, `repeat` off, both adverts 0, no advert on boot);
uploaded with this fork's `start ota`; settings and password are inherited from
the node's preferences. Verified over the radio before measuring: `v1.19.0
(Build: 3 Dec 2026)`, radio, TX power, repeat and adverts as above.

| | upstream | this fork |
|---|---|---|
| idle, `powersaving on` | 6.84 mA | 6.83 mA |
| idle, `powersaving off` | 57.15 / 56.55 mA | 54.80 / 54.67 mA |
| short packet received | 0.13 mAs | 0.16 mAs |

The 2 mA of `powersaving off` between the two were not traced to a cause.
Cells of 2 to 2.5 min. rxps, forwarding and TX were not measured on upstream.

### 9.6 Wi-Fi uploads

The access point of `start ota` pulls the 5 V pin down in short peaks, so the
limits of the bench were set for it: no sample under 4.6 V at first, then (the
board's own 3.3 V regulator has room below that) no sample under 4.2 V and a
mean not under 4.7 V while Wi-Fi is up. The bus voltage and the other board on
the budka were watched during every upload.

| session | access point up | mean | highest sample | lowest bus voltage |
|---|---|---|---|---|
| our image; **upload not started**, the 4.6 V limit was broken | 15 s | 121 mA | 416 mA | 4.329 V |
| our image → upstream | 13 s | 127 mA | 407 mA | 4.468 V |
| upstream → our image | 16 s | 110 mA | 406 mA | 4.584 V |
| our image → companion (1 686 512 B) | 17 s | 122 mA | 407 mA | 4.550 V |

All three uploads arrived. The HTTP client never got a final status (only
`100 Continue`); the node was judged by what it answered over the radio or BLE.

### 9.7 Companion BLE (`Xiao_S3_companion_ota`)

Same source and bench radio settings. Read over BLE before measuring:
`v1.19.0-tth4776f04`, 869.85 MHz / 62.5 kHz / SF7 / CR5, −9 dBm, no repeating,
no packet sent since boot. Wi-Fi is compiled in but not started (no network
set). Paired with the public default PIN from the bench PC.

- Advertising, nothing connected: **118.07 mA**; connected and idle:
  **115.91 mA**, 137 s each. An ESP32 companion never sleeps (`powersaving` and
  light sleep are not used by it), and BLE costs about 61 mA over the awake
  repeater.
- Eight messages received (handed to the connected app) and eight sent, 6 s
  apart: a sent one costs 1.9 mAs above idle (the transmitter's 8.7 mA for its
  airtime), a received one nothing measurable.

### 9.8 `poweroff`

`poweroff` from the companion's CLI (over BLE; no reply, the node goes off at
once): the current fell to the resolution of the meter (**< 0.25 mA**) for 90 s.
Power cycling channel 8 woke it, with the same settings.

### 9.9 State the board was left in

**Companion BLE image**, running, 869.85 MHz SF7, −9 dBm, not repeating, no
adverts of its own, BLE with the public default PIN, on the 5 V feed. Its
preferences file was rewritten by the companion. **Going back to the repeater
needs USB** (a companion has no `start ota`); the flash was never erased.

## 10. Not measured

| not measured | why |
|---|---|
| a dropped duplicate | no sender of exact copies on the bench |
| reception at weak signal (any mode) | the bench has a strong signal only |
| 80 MHz with `powersaving on`; 80 MHz on the 5 V pin | would need another image and upload |
| cells for `rxps` and `rxgain` on the 5 V pin | the `rxps` figures there come from the 40 s packet series; `rxgain` is taken from 3V3 |
| upstream: forwarding, TX, `rxps` | sleep, awake and a received packet were enough |
| companion over USB | needs USB |
| radiated power | no instrument |
