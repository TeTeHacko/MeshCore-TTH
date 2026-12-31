# Measurement protocol: supply current of a repeater on XIAO ESP32-S3 + Wio-SX1262

| | |
|---|---|
| date | 31. 12. 2026, 19:11–20:06 CET |
| object | XIAO ESP32-S3 + Wio-SX1262 (header modules, **no camera**), repeater firmware, **OTA bench build** (not a public release) |
| question | what does this board draw as a repeater: idle with `powersaving` off and on, `rxgain`, transmitting, starting up |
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
- Antenna state not recorded by this session; radiated power was not measured.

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

## 8. Not measured, and what it would take

Not measured: companion (BLE, USB), upstream MeshCore, feeding the 5 V pin,
`radio.rxps`, a lower CPU clock, `poweroff`.

In the order that asks for the fewest replugs:

| step | what goes on the board | how | replugs |
|---|---|---|---|
| 1 | this build + `-D WITH_RX_POWERSAVING` → `rxps` off / balanced / max; optionally `-D ESP32_CPU_FREQ=80` → `powersaving off` | signed delta over LoRa from the bench companion (same env, same bench signer; an epoch-only delta took 35 s of airtime, a real one is larger) | **0** |
| 2 | upstream `repeater-v1.19.0`, env `Xiao_S3_repeater` with the bench radio flags, then this fork's image back | `start ota` (the repeater's own Wi-Fi access point, unsigned image), needs a host with Wi-Fi near the desk. **Not tried on this board** | **0** |
| 3 | companion BLE (`Xiao_S3_companion_radio_ble`) | `start ota` from the repeater; measured on 3V3 as now. **Not tried** | **0** |
| 4 | companion USB, then this repeater image again | over USB, measured with a USB meter on the 5 V side (the 3V3 rail cannot be measured with USB attached) | **2** (to USB, back to the budka) |
| 5 | idle on the 5 V pin | a 5 V feed through a meter; the present wiring has none. Same session as step 4 if the meter allows | 0–1 |

- Step 3 is one way: the companion has no CLI for `start ota`, and a signed
  update refuses a package of another env. So it goes right before step 4.
- Do not erase the flash: identity, password and settings live there. After any
  foreign image, check `get radio`, `get tx`, `get repeat` before anything else
  (a fresh or misread config starts on a live preset).
- If Wi-Fi OTA is not available, every image change in steps 2 and 3 goes over
  USB and costs two replugs (to USB and back to the budka).
