# Measurement protocol: supply current of a repeater on XIAO ESP32-S3 + Wio-SX1262

| | |
|---|---|
| date | 31. 12. 2026, 19:11–20:06 CET; second round 20:15–22:22 (section 8) |
| object | XIAO ESP32-S3 + Wio-SX1262 (header modules, **no camera**), repeater firmware, **OTA bench build** (not a public release) |
| question | what does this board draw as a repeater: idle with `powersaving` off and on, `rxgain`, transmitting, starting up; second round: `radio.rxps`, 80 MHz, Wi-Fi access point |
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
| **balanced** (level 6) | **(7.23 ± 0.43) mA** | **(−1.70 ± 0.36) mA** |
| **max** (level 8) | **(6.53 ± 0.32) mA** | **(−2.36 ± 0.28) mA** |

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

**(44.13 ± 0.60) mA** at 80 MHz against about 70 mA at 240 MHz (cells E, P1 and P2
in `result_r2.md`). Five of five messages received. Measured only awake and
receiving: not with `powersaving on`, not transmitting, not weak signals.

## 9. Not measured, why, and how to get it with one re-plug

| not measured | why |
|---|---|
| upstream MeshCore `repeater-v1.19.0` | it goes on and off the board only over Wi-Fi (`start ota`), which is not to be used on the budka again (8.2) |
| companion BLE | the same: the only way onto the board without USB is `start ota` from the repeater |
| companion USB | needs USB; the 3V3 feed cannot be measured with USB attached |
| feeding the 5 V pin | the wiring has no 5 V feed |
| `poweroff`; 80 MHz with `powersaving on` | not in the scope of the rounds |

**Proposal, not tried:** move the board (XIAO with the radio module) **once** into
the socket of a XIAO Debug Mate, with no USB cable in the XIAO. The Mate feeds
the **5 V pin** from the host's USB and measures that feed, so every number is
the 5 V pin figure, the XIAO's regulator included.

1. this fork's repeater as it is now: idle, `powersaving` on and off (the link to
   the 3V3 numbers above);
2. `start ota` → upstream `repeater-v1.19.0` with the bench radio flags:
   `powersaving` off and on; `start ota` again → this fork's repeater back;
3. last, `start ota` → the companion BLE OTA build with the bench radio flags and
   no adverts of its own: idle without and with a connection.

To check before moving it: that the stack fits the socket and that the antennas
(LoRa and Wi-Fi) stay connected; that the Mate's 5 V output carries the access
point's peaks (470 mA on 3V3 here); and that the host's Wi-Fi is not its only
network. Fallback if an image stops answering: USB into the XIAO (a second pair
of hands). The companion step is one way: going back to the repeater afterwards
needs USB.

Do not erase the flash: identity, password and settings live there. After any
foreign image, check `get radio`, `get tx`, `get repeat` before anything else (a
fresh or misread config starts on a live preset).
