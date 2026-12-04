# Power calculator / Kalkulačka spotřeby

Pick your board, firmware and settings; the calculator shows the expected
average current and how long a battery lasts. Česky: přepínač „CZ" v kartě.

<div id="pcalc"><noscript>The calculator needs JavaScript. Its numbers are in
power-data.json next to this page and in the summary table of
power.md.</noscript></div>

> [!NOTE]
> The page is interactive on the docs site,
> https://tth-pub.pages.rfa.cz/meshcore-tth/power-calculator/ (a repository
> browser shows only this text).

## How it computes

- **Node:** the measured whole-node current of the board and firmware closest
  to your settings, plus the measured
  [delta](power.md#summary-every-option-against-stock-firmware) of each setting
  that differs. A number borrowed from another board or firmware counts as an
  estimate; the result says how much of the total is measured.
- **Traffic:** packets × LoRa time on air (Semtech formula) × radio current.
  The presets are 30/10, 120/60 and 600/300 received/transmitted packets per
  hour; exact numbers, packet length, modulation and the (estimated) TX and RX
  currents are under *Advanced*.
- **Battery:** usable mAh / (mA × 24 h); with a panel, W × sun hours ×
  efficiency / battery voltage per day.

**rxps is not free:** it saves about 2 mA but loses 13-28 % of weak packets
([details](power.md#rx-duty-cycle-rxps)). Never on a mast.

## Data

All numbers live in one file,
[`power-data.json`](https://git.rfa.cz/tth-pub/meshcore-tth/src/branch/main/docs/power-data.json),
each with board, date, source and whether it was measured; new measurements
are new rows there.

<div id="pcalc-values"></div>
