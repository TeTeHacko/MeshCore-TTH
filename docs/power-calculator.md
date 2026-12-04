# Power calculator / Kalkulačka spotřeby

Pick a board, firmware, settings, traffic and battery; the page adds up the
expected average current, energy per day and autonomy. Every line says whether
its number was **measured** or is an **estimate**, and where it comes from.
Česky: tlačítko „Česky" na stránce (odkaz s `#cs` ji otevře rovnou česky).

<div id="pcalc"><noscript>The calculator needs JavaScript. The numbers it uses
are in power-data.json next to this page and in the summary table of
power.md.</noscript></div>

> [!NOTE]
> The page is interactive on the docs site,
> https://tth-pub.pages.rfa.cz/meshcore-tth/power-calculator/ (a repository
> browser shows only this text).

## How it computes

- **Baseline:** the measured whole-node current of the chosen board and
  firmware whose settings are closest to yours (no traffic, radio in RX).
- **Options:** for every setting that differs from that baseline, the paired
  A/B delta from [power.md](power.md#summary-every-option-against-stock-firmware).
  A delta measured on another board or firmware is used, but shown as an
  estimate ("taken from ...").
- **Traffic:** LoRa time on air with the Semtech formula (explicit header,
  CRC on) for the packet length, SF, BW, CR and preamble; transmissions cost
  the TX current at the set power, receptions an extra current while the packet
  is being received. Both currents are **estimates** you can overwrite: the
  TX one is interpolated from the SX1262 datasheet (14 dBm 45 mA, 22 dBm
  118 mA), below 14 dBm a guess. The baseline already contains the radio in RX.
- **Battery:** usable mAh / (average mA × 24 h). The node is assumed to draw
  the same current from the cell (linear regulator); the absolute currents
  belong to the measurement rig (XIAO at 3.26 V on its 3V3 pin, P1-Pro on the
  5 V USB side).
- **Solar:** panel W × full-sun hours × charging efficiency / battery voltage.

**rxps is not free.** `radio.rxps balanced` and `max` save about 2 mA but lose
13-28 % of weak packets (SNR −2..−8) against none without it (bench
4. 12. 2026, [details](power.md#rx-duty-cycle-rxps)); the page shows that cost
next to the option. Use it only where packets arrive strong, never on a mast.

## Data

All numbers live in one file,
[`power-data.json`](https://git.rfa.cz/tth-pub/meshcore-tth/src/branch/main/docs/power-data.json):
each value with board, value, unit, date, source and `measured`. A new
measurement (the planned overnight re-measurement of every option on the same
rig) is a new row there, without touching the page; the whole table is also at
the bottom of the calculator.
