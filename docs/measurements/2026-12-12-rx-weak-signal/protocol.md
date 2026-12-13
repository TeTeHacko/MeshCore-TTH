# Measurement protocol: reception at weak signal, and current under traffic

**Status: run 12. 12. 2026 16:00 – 13. 12. 00:52 CET. This is the plan as
written before the run; the results and every deviation from it (pairing,
rxps levels, parts 5 and 6) are in `result.md`. MeshCore Czech (Q5) is no
longer measured (closed source), see the end of `result.md`.**

| | |
|---|---|
| date | 12. 12. 2026, from ~08:00 CET |
| object | XIAO nRF52840 + Wio-SX1262 (bench boards x4, x5, x6, x7, x8), SenseCAP Solar P1-Pro (10857195), repeater firmware |
| questions | Q1 how much sensitivity `set radio.rxgain off` costs (dB, not "no gross loss"); Q2 whether `powersaving on` loses packets at weak signal; Q3 whether any RX duty-cycle level (`radio.rxps level 1-3`, `balanced`) keeps the loss at zero at weak signal (open since #46); Q4 whether this fork receives as well as upstream v1.19.0; Q5 the loss of MeshCore Czech's RX duty cycle, measured instead of inferred (the 4. 12. protocol inferred it from ours); Q6 current under real RX traffic in each mode |
| data | `rx.jsonl` (one line per packet train), `ina_*.log` (budka ina_fast, 1 s windows), `run.log`; scripts `rx_test.py` (driver), `compute.py` (every number in `result.md`) |

## 1. Frequency and legality

869.85 MHz, BW 62.5 kHz (869.819–869.881), SF7, CR 4/5, preamble 16. This is
band g7 of the Czech general authorisation VO-R/10/05.2025-5 (ERC 70-03 h1.7):
869.7–870.0 MHz, 5 mW ERP, **no duty-cycle limit**. Neither the CZ mesh
(869.432) nor the EU narrow preset (869.618) is touched.

- **Only one board transmits on purpose: x8, with its own kit antenna.** TX is
  set between −9 and +5 dBm; with the kit antenna (assumed ≤ 2.15 dBi) +5 dBm
  stays under 5 mW ERP. Powers are reported as the **set** TX value: there is no
  calibrated power meter on the bench.
- Every receiver runs `repeat off`, both advert intervals 0, no advert on boot,
  so it does not transmit and runs **without antenna**; the missing antenna is
  the attenuator that makes the signal weak. A receiver that transmitted
  anyway would do so at its set −9 dBm (see 4., MeshCore Czech).
- Why not 866.5: the 865–868 MHz band allows 1 % duty cycle (36 s per hour); a
  150-packet train is ~27 s of air, so the plan would take about 20 h there.

## 2. Setup

| board | role | power and meter | control | antenna |
|---|---|---|---|---|
| **x8** | sender, `bench tx` trains | USB | USB console | **yes** |
| **x4** | DUT, paired with x7 | budka 3V3 → INA226 `cb-4faa24` → 3V3 pin; **no VBUS**: absolute current valid | BLE from desktop | no |
| **x7** | DUT, paired with x4 | USB (current not measured) | USB console | no |
| **x5** | reference receiver, settings never change | XIAO Debug Mate, 5 V pin (= VBUS: current only as deltas, `powersaving` delta not used) | BLE from desktop | no |
| **SenseCAP** | DUT, mast hardware, follows x4's settings | its Li-ion cell → INA226 `cb-fbfe18` → BAT contacts: absolute current valid | BLE from desktop | no (RP-SMA) |
| **x6** | MeshCore Czech DUT (Q5), later our image for its board offset | USB | USB console | no |

The positions of all boards are photographed before the first train and not
changed during the run. The reference x5 measures the channel of every train:
a change in the DUTs that the reference also shows is the channel, not the
mode.

## 3. Images

| | build |
|---|---|
| **tth** | `fix/sensecap-vbat-divider` 8a3a9a0ac (`v1.19.0-tth8a3a9a0`), envs `Xiao_nrf52_repeater` / `SenseCap_Solar_repeater`, PUB_FLAGS + OBS_FLAGS + `-D FW_OTA=1 -D BENCH_RF_CMD -D BENCH_VBAT_PROBE -D LORA_FREQ=869.85 -D LORA_SF=7 -D LORA_TX_POWER=-9 -D ADVERT_INTERVAL_DEFAULT=0 -D FLOOD_ADVERT_INTERVAL_DEFAULT=0 -D DISABLE_FWD_DEFAULT=1 -D ENABLE_ADVERT_ON_BOOT=0 -D RPT_BLE_DEFAULT_OFF=0` |
| **stock** | upstream `repeater-v1.19.0`, env `Xiao_nrf52_repeater`, only `-D LORA_FREQ=869.85 -D LORA_BW=62.5 -D LORA_SF=7 -D LORA_CR=5 -D LORA_TX_POWER=-9` plus the four silence defaults above |
| **MeshCore Czech** | release `v1.19.0.02` (binary only), `Xiao_nrf52_repeater-meshcz-v1.19.0.02-1412.zip` |

sha256 of each `firmware.bin` goes into `result.md`. Prefs override build
flags, so every board's settings are set over the console after each flash and
read back (`get radio`, `get tx`, `get repeat`, both advert intervals,
`get radio.rxps`, `get radio.rxgain`, `powersaving`, `ver`); a mismatch stops
the run.

## 4. MeshCore Czech: what it does on its own

Seen on x6 on 12. 12. before the run, kept as a finding: after the flash it
took over the previous image's prefs (radio, TX power, advert intervals) but
switched `repeat on` and its RX duty cycle `on` (level 3) by itself; it has its
own reporting (CzHealth) and a silence watchdog that reboots after 30 min
without traffic (CzWatchdog). With CzHealth reporting `sent 0`, the node had
still transmitted 2 packets in 31 min (`sent 2`: one flood, one direct). For
the run: `set repeat off`, `cz.health off`, `cz.watchdog.silence off`, RX duty
cycle set per cell; its own transmissions stay at the set −9 dBm.

## 5. One packet train

- x8: `set tx <P>`, then `bench tx 150 40 500 50`: 150 zero-hop RAW packets of
  40 B, 500 ms + 0–50 ms apart (~180 ms of air each at SF7/62.5, ~100 s a train).
- Before and after, every receiver: `stats-packets` (`recv`, `recv_errors`),
  `stats-radio` (last RSSI/SNR, noise floor), and the state listed in 3.
  The sender's `sent` delta is the number of packets actually sent.
- **`recv` counts in the radio driver** after a good `readData()`
  (`RadioLibWrappers.cpp`), before deduplication, filters or forwarding: it is
  reception only. Damaged packets go to `recv_errors`, recorded separately.
- **Loss** = (sent − recv) / sent. A train is **void** when a node's radio is
  not 869.85 before it, its state changed during it, or any BLE link to a DUT
  was still up when the train started (the driver disconnects after each
  read).
- Current: x5 from the Mate (`reset-stats` at the start, `status` at the end);
  x4 and the SenseCAP from the budka loggers, averaged over the train's own
  t0..t1.

## 6. Order

| part | what | cells | trains |
|---|---|---|---|
| 0 | flash, set and read back all boards; photo | – | – |
| 1 | **calibration**: x8 from −9 dBm upwards in 2 dB steps until the reference x5 loses 0 and the DUTs show SNR −2..−8; this sets P_weak (weak) and P_strong (+10 dB, the control). If −9 dBm is already too strong, x8 moves further away, the run is not started on a strong link | – | ~5 |
| 2 | **Q1 sensitivity curve**: x4 `rxgain on` / x7 `rxgain off`, then swapped; every 2 dB from 2 dB below P_weak to P_strong | rxgain on/off | ~32 |
| 3 | **Q2 powersaving** at P_weak: x4/x7 on/off, swapped, twice | ps on/off | 4 |
| 4 | **Q3 rxps** at P_weak: off vs level 1, 2, 3, `balanced`; each pair swapped between x4 and x7, 3 repetitions, order ABBA/BAAB | rxps | ~30 |
| 5 | **Q4 stock vs tth** at P_weak and P_strong: x7 stock, x4 tth, then x4 stock / x7 tth (BLE DFU on x4, USB on x7) | image | ~8 |
| 6 | **Q5 Czech**: x6 Czech rxps off / `balanced`, 3× each at P_weak; then x6 on our image, off / `balanced`, 3× each (the board's own offset) | image × rxps | 12 |
| 7 | **Q6 current under traffic**: recorded during 2–6 on x4, the SenseCAP (each follows x4's settings) and x5 | – | – |

The SenseCAP follows x4's settings in parts 2–4, so it gives the same answers
on mast hardware without a partner of its own.

## 7. Analysis

- Loss per train with a Wilson 95 % interval; per cell the pooled count.
- Paired difference per train: DUT A − DUT B on the same packets; the swap
  removes the boards' own difference (it is reported too).
- Q1: loss against set TX power per mode; the power at 10 % loss per mode,
  interpolated; the **shift in dB** between rxgain on and off. Absolute
  sensitivity is not claimed (no calibrated attenuation).
- Q6: current per train against the neighbouring trains of the other mode;
  x5's deltas carry the VBUS note.
- Every number in `result.md` comes from `compute.py`; each is marked as
  measured, computed (airtime, ERP) or estimated (antenna gain).

## 8. Afterwards

x5 back to its SWD backup (xiao-console, `~/.local/share/flash-backups/`);
x4, x6, x7, x8 back to the 866.5 bench images; the SenseCAP back to its bench
image and antenna; x4 back on the budka with antenna.
