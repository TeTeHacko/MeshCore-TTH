# Measurement protocol: two XIAO boards on 3V3, settings, image variants, TX and power cuts

| | |
|---|---|
| date | 29.–30. 12. 2026 |
| object | 2× XIAO nRF52840 + Wio-SX1262 (bench boards x4 and x8), this fork's repeater firmware |
| question | idle current with powersaving on/off, the price of the BLE LED, of FW_OTA and of the companion role, current powered off and while transmitting; does a node survive power cuts; `radio.rxps` over a night |
| data | `ina_fast.tsv.gz` (x4, 1 s windows), `sensors.tsv.gz` (both boards, ~1 sample/s), `cells.tsv` (windows), `compute.py` (all idle numbers), `result.md` (its output) |

## 1. Setup

```
          ┌─ INA226 0x40 (10 mΩ) ── 3V3 pin of x4 ── GND via MOSFET (power cuts)
3V3 ──────┤
          └─ INA226 0x41 (10 mΩ) ── 3V3 pin of x8 ── GND
```

- Both boards are fed **only** on the 3V3 pin at ~3.28 V, antenna on, no USB, no
  UART, no SWD, no cell. Configured and flashed over BLE only.
- Radio on a bench frequency: 869.85 MHz / 62.5 kHz / SF7 / CR5, TX −9 dBm,
  `repeat off`, both advert intervals 0, `radio.rxps off`, `radio.rxgain on`,
  BLE on (advertising), no traffic unless stated.

## 2. Instruments

| | |
|---|---|
| x4 | INA226 read integrated (`ina_fast "…,1000,int"`, ~98 % gapless): integer sum of 2.5 µV shunt LSBs and sample count per window |
| x8 | INA226 read slowly, one value per second, 0.25 mA step |
| zero | x4 −0.17 mA, x8 +0.18 mA (from the operator of the measuring board; x4 checked with the MOSFET off, see result) |
| shunt | 10 mΩ, tolerance not stated, assumed ±1 %; gain error 0.1 % |

A cell: settings written over the BLE console, link closed, 120–150 s settle,
600 s measured. Windows reading exactly 63.8 mA or 81.9 / 40.96 / 7.04 V are bad
reads and are dropped (the count is printed per cell).

## 3. Images

All from commit `a15ca7e2` (v1.19.0), built 29. 12. with the public release flags
(`.github/fw-flags.sh`) plus the bench radio settings
(`LORA_FREQ=869.85`, BW 62.5, SF7, CR5, −9 dBm, advert intervals 0, forwarding
off, `BENCH_RF_CMD`, a bench OTA signing key). `RPT_BLE_DEFAULT_OFF` is left out
so that BLE stays on.

| | env and variant | size B | sha256 (prefix) |
|---|---|---|---|
| R0 | `Xiao_nrf52_repeater`, observer-ota (`$PUB_FLAGS $OBS_FLAGS -D FW_OTA=1`), what a mast node runs | 482116 | `e513eeebe04517c6` |
| R0n | the same without `FW_OTA` | 461380 | `cc2d5ade713fa90e` |
| R1 | R0 + `-D RPT_BLE_CONN_LED=1` (the BLE library's blinking LED) | 482116 | `ce73ce293be1eef2` |
| C0 | `Xiao_nrf52_companion_radio_ble`, `$PUB_FLAGS` | 434572 | `1e14c785f1d2992a` |

`C-old` is the companion image x8 carried before the test (v1.19.0-tth1af6ef7).
The room server and sensor roles were not measured: they have no BLE, so there is
no way back from them on a board without USB.

Images were switched by OTA delta (R0 ↔ R1) or buttonless BLE DFU, and the node's
version, radio settings and image were read back after every switch.

## 4. Uncertainty

Type A: SEM of 1-minute block means. Type B (rectangular): shunt 1 %, gain
0.1 %, for x8 also ±0.125 mA for the 0.25 mA step, because the noise may not
dither it fully; U = 2 u_c. Differences between cells of one board cancel the
type B terms; whether such a difference is real is judged by repeatability: the
pooled standard deviation s of one cell over all repeated conditions, and a
difference of two-cell means counts above 2 s (printed by `compute.py`).

Board against board is not the same as setting against setting: the powersaving
cells were run with the two settings swapped between the boards (d1–d4).

**TX.** `tx.tsv.gz` holds `ina_fast` integrated runs of x4 around `bench tx`
bursts: 4 packets of 20 B and 4 of 180 B per power. −9 to 14 dBm ran on
866.5 MHz / 62.5 kHz / SF8, 17 to 22 dBm on 869.525 MHz / 62.5 kHz / SF7 after
120 s of listening there (noise floor −105 dBm, no packet). A pulse duration is
the number of INA226 results × 33.5 ms; the 22 dBm / 20 B value is less reliable
than the others (mean 85.7, peak 94.1 mA). Radiated power was not measured.

**One trap of this setup.** Reading the measuring board's `/sensors` page once a
second makes it lose about 40 % of the `ina_fast` integrated samples. Idle means
are not affected (the loss does not depend on the load), pulses are: the TX runs
were made with that polling paused.

## 5. Power cuts

x4 only, its ground switched by the measuring board (`cycle`, 1 s off). After
every cut the node was checked over BLE: `get radio`, `get tx`, `get repeat`,
both advert intervals, `get name`, identity (a zero-hop advert that a second
board must hear; the clock is set first, else the witness takes the advert of a
cold-booted node for a replay) and one anchor entry of the ACL (after every cut
in the ACL series, after the last one in the others).

| series | cuts | new value kept | old value | anything else |
|---|---|---|---|---|
| `set name` | 30 | 11 | 19 | 0 |
| new identity (`set prv.key`) | 25 | 10 | 15 | 0 |
| `setperm` (ACL) | 25 | 9 | 16 | 0 |
| short outages of 50 ms – 5 s at random times | 50 | – | – | 0 |

The cuts around writes fell 1.2–2.7 s after the command was sent: with
`powersaving on` a BLE console command is carried out and answered about 2 s
after it arrives. Both outcomes occur inside that window, so the cuts straddle
the write, but no cut is shown to have hit a flash erase itself. No reply was
received before any of the cuts, so "answered OK, then lost" was not tested.

## 6. Power cuts during an OTA update

**Transfer and waiting before the write (x4).** An 11.5 kB delta takes 63 s to
push over BLE. 10 cuts at random moments 3–40 s into the push, and 10 cuts
0.4–1.4 s after `fw apply` with `powersaving off` (the write starts 2.7 s after
the command, so these fall between the `OK` and the write): after all 20 the old
image booted, with settings and identity unchanged. After the series two deltas
applied normally, one after the other.

**Interrupted write (x5, a third XIAO on an SWD probe).** The write was never
cut on a board without SWD. Six resets over SWD 1.9 to 15.9 s after the start of
`fw apply`: each time the bootloader settings already carried the new CRC while
the application was old or mixed, so the bootloader did not start it and stayed
in DFU mode. An uninterrupted apply booted the new application. **A reset over
SWD is not a real power loss** (no half-erased page, GPREGRET survives).

What the bootloader then offers depends on the board: a XIAO waits for USB DFU
with no timeout (without USB it stays there); a `sensecap_solar_p1` build
(`DEFAULT_TO_OTA_DFU`, `OTA_DFU_ONLY_WITHOUT_APP`) offers BLE DFU with no
timeout — for an interrupted write this is **read from the source, not tried on a
board**.

**Found: a window that bricks the node until SWD.** `fw apply` writes the
bootloader settings page from its start: `bank_0` (valid flag + CRC), `bank_1`,
then `bank_0_size`. Power lost after the first word leaves the size at
`0xFFFFFFFF`; the bootloader computes a CRC over 4 GB and takes a HardFault
before it chooses a DFU mode. Reset, BLE, USB and double-tap do not help.

Repro (x5, bootloader `0.11.0-tth3`; `tth4` has the same code here): write the
word `0x70f50001` to `0xFF000`, leave the rest of the page `0xFF`, reset.
CFSR `0x00008200`, HFSR `0x40000000`, the same after another reset. Controls: an
erased page boots the old application; a complete page with a wrong CRC goes to
ordinary DFU. The window is about two word writes in a write of about 20 s.

**Fixed in the firmware, bootloader unchanged.** Both RAM routines
(`copy_and_reset`, `patch_and_reset`) now write words 1–1023 of the erased page
first and word 0 (`bank_0` + CRC) last (`src/helpers/FwSettings.h`, host test
`test/test_fwsettings`, which fails with the old order). Until word 0 is written,
`bank_0` reads `0xFFFF` and the bootloader checks the vector table of the
application, which is still the old one.

Page states built by hand over SWD (x5, `0.11.0-tth3`, old application in flash):

| page state | bootloader |
|---|---|
| erased | old application |
| word 1 only | old application |
| words 1 and 2 | old application |
| all but word 0 | old application |
| word 0 half written, CRC only (`0xc360ffff`) | old application |
| word 0 half written, `bank_0` only (`0xffff0001`) | stays in DFU |
| complete page (CRC of the new image), old application | stays in DFU |
| old order, word 0 only (`0x70f50001`), control | HardFault (`CFSR 0x8200`) |

A half-programmed halfword keeps every 1 bit of its final value, so it reads 0
(which would skip the CRC check) only if the final CRC is 0, and `fw apply`
refuses such an image. A half-programmed `bank_0` could read as a value not
tried here; the old order programmed the same word.

**Real `fw apply`** with write watchpoints on `0xFF004`, `0xFF008` and
`0xFF000`, once as a delta (observer-ota) and once as a full image (the plain
`-ota` variant: the observer-ota full package, 332 273 B, does not fit the
319 488 B free): word 1, then the size, then word 0, with the application still
untouched when word 0 appeared. Both booted the new image and the flash equalled
it. The same watchpoints on the old code saw word 0 written first, with the size
still `0xFFFFFFFF`.

**Resets during the settings write:** 27 immediate SWD resets (`SYSRESETREQ`),
19 at a watchpoint after a chosen word (words 1–7, 145, 590, 829, 875, 1023 and
word 0) and 8 timed 0–130 ms after the page erase started. 24 left word 0 erased
and booted the old application, 3 had the complete page and went to DFU. No
HardFault, application untouched in all. An earlier series of 19 with `reset
run`, where a halted core runs on for a moment so the position is not exact, gave
the same two outcomes.

**Not verified:**

- A real power loss at any point of the settings write. A SWD reset does not
  leave a half-erased page or a half-programmed word.
- A loss during the page erase (about 85 ms). Resets 0–55 ms after its start
  left a fully erased page, so they do not show what an unfinished erase leaves.
  It could leave a valid `bank_0` with a damaged size, which would end in the same
  HardFault; the bootloader's own settings save erases the same page. Only a
  bound on `bank_0_size` in the bootloader would cover it.
- Bootloaders 0.9.2 and 0.10.0 have no fallback for `bank_0 = 0xFFFF`: after a
  cut they should wait in DFU, as before (read from the source).
- `tth4` and a SenseCAP board: not tried.

## 7. Radio runs: `radio.rxps` over a night

**Question.** Does `radio.rxps` lose packets on a strong signal over hours, and
what does it save on these two boards. Data: `c-cells.tsv` (cells and their
packet counts), `c-stats.tsv` (counters of all three boards), `c-ina_fast.tsv.gz`
and `c-sensors.tsv.gz` (current, same readouts as above), `compute_c.py` (all
numbers here), `result-c.md` (its output).

**Setup.** x4 and x8 as above (image R0, 869.85 MHz / 62.5 kHz / SF7 / CR5,
−9 dBm, `powersaving on`), set over BLE. A third XIAO (x6, on USB, same image,
`rxps` off) sends `bench tx` trains of zero-hop raw packets. `balanced` is level 6
(25.3 ms listening, 11.9 ms sleep), `max` level 8 (23.3 / 16.0 ms); both assume
a 16-symbol preamble.

- **C1:** six cells of 10 min, 35 packets of 30 B from x6 every 16 s, with `rxps`
  off on one board and on on the other, then swapped; the sender's preamble 32
  symbols (the SF7 default) in four cells and 16 in two.
- **C2:** 9 h with `rxps balanced` on both. Every 10 min x6 sends 14 × 30 B, then
  x4 and x8 2 × 20 B each; counters are read every 30 min.

Counters are cleared at the start. A receive counter does not say who sent, so in
C2 each board's `recv` is compared with the `sent` of the two others. In C1 the
sender's counter was not read; 35 queued and 35 received on both boards.

**Interruption.** The first run started on 29 Dec at 21:31 and was killed at
21:51, after cell g1, when the process group that had started it was torn down.
The unfinished cell g2 was discarded. The settings of all three boards were read
back, and the run was restarted at 22:36 from g2 as a systemd user unit, writing
to new output files. It finished on 30 Dec at 9:07.

**Reception: nothing lost.**

| | sent | lost | 95 % upper bound |
|---|---|---|---|
| C1, one cell of one board (any `rxps` setting) | 35 | 0 | 8.2 % |
| C1, `balanced` / `max`, both boards, preamble 32 | 70 each | 0 | 4.2 % |
| C1, `balanced`, both boards, preamble 16 | 70 | 0 | 4.2 % |
| C2, x6 → x4 and x6 → x8, `balanced` | 756 each | 0 | 0.40 % |
| C2, x4 ↔ x8 and both → x6 | 108 each | 0 | 2.7 % |

`max` was not run with a 16-symbol sender. In C2 the counts agreed at all 19
snapshots; no restart (uptime only grew), `recv_errors`, `tx_start_fail` and
`tx_timeout` 0 on all three, `rxps` armed with `err=0, fail=0` at every snapshot.

**Current.**

| whole node, mA | x4 | x8 |
|---|---|---|
| `rxps off` (3 cells) | 6.33 | 6.54 |
| `balanced`, saving (2 cells) | −1.67 / −1.60 (−26 %) | −1.78 / −1.82 (−28 %) |
| `max`, saving (1 cell) | −1.94 (−31 %) | −2.28 (−35 %) |
| C2, mean of 9 h, `balanced` | 4.67 | 4.77 |

The `off` cells of a board agree within 0.03 mA. Over C2 the hourly means stayed
within 4.63–4.73 (x4) and 4.73–4.80 mA (x8) while the measuring board cooled from
33 to 28 °C. Noise floor, median: −108 (x4), −106 (x8), −109 dBm (x6).

**Seen on x4 only, cause not identified:** 57 blocks of 10–62 s at 6.2–6.3 mA,
the level of continuous receive, 6.4 % of C2; x8 did not rise at those times. The
counters show nothing (no error, `rxps` armed when read). The blocks are part of
the x4 means: its median minute in C2 is 4.50 mA against the mean of 4.67, and by
the median minute of the C1 cells x4 saves 1.80 mA with `balanced` and 2.27 mA
with `max`.

**Limits.** A strong signal (RSSI −43 to −50 dBm, SNR +11 to +12.5), −9 dBm,
SF7 at 62.5 kHz, one sender at a time and no other traffic received. So the run
says nothing about sensitivity, weak signals, collisions or a busy channel. Two
boards of one type, one night.
