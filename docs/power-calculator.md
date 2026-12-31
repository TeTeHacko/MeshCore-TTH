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
  hour; exact numbers, packet length, modulation and the TX current (measured
  on a XIAO) and RX current (measured upper bound) are under *Advanced*.
- **ESP32-S3 with powersaving on:** there a packet costs more than its time on
  air. The MCU wakes from light sleep and stays awake until a packet to be sent
  has gone out of the queue, so each transmitted packet adds its mean random
  delay (1.25 airtimes) at the awake current, and each received one a fixed
  charge ([measured](power.md#fed-on-its-5-v-pin-what-each-thing-costs)). The
  entry fed on the 5 V pin also converts to the battery voltage with an ideal
  converter; a real one takes more.
- **I2C sensors:** what the chip draws between reads (telemetry is read only
  when asked), from its datasheet. This fork puts every sensor to sleep between
  reads; upstream leaves the INA219/226/260/3221 converting (0.3-0.7 mA each)
  and a BMP280 in normal mode. Estimates; only the idle bus itself was measured.
- **Battery:** usable mAh / (mA × 24 h). A board's choice fills in what it
  ships with (SenseCAP Solar P1-Pro: 4× 18650, 13 400 mAh, 5 W panel). The
  chemistry sets the usable share (Li-ion/NMC 80 %, LiFePO4 90 %), and the
  month's mean temperature (Czech uplands) takes off what the cold costs
  (~20 % at 0 °C, ~40 % at −20 °C after EastMesh; estimates).
- **Days without sun:** whether the battery, full at the start, carries that
  many dark days (default 4; Voltaic recommends at least 4, EastMesh 3-5), and
  how many days of the month's surplus it takes to refill it afterwards.
- **Solar:** W × equivalent full-sun hours of the chosen **month** × orientation
  × charging efficiency / battery voltage. The efficiency comes from the
  charger type (D-Central's presets: MPPT 70 %, PWM 55 %, linear 50 %; the
  SenseCAP Solar and the XIAO charge linearly). Sun hours are PVGIS monthly means
  for Prague at the optimal tilt (December 1.5 h, June 5.6 h a day); the
  calculator opens on December, the worst month, and shows the balance of all
  twelve. East/west is taken as 60 %, heavy shade 30 %, a flat panel that
snow covers 20-30 % in winter (estimates). A real installation delivers about
  45 % of that model (calibrated on two of our solar nodes, November 2026;
  under *Advanced*).

**rxps:** saves about 2 mA on a XIAO and 2.9-3.7 mA (29-38 %) on a SenseCAP
Solar. On everyday mesh traffic it lost 13-28 % of weak packets (4. 12.); a
controlled bench did not reproduce that (12. 12.,
[details](power.md#rx-duty-cycle-rxps)). With other repeaters around that
cover the same area it hardly matters; it may where the node is the only path.

## Other calculators and guides / Jiné kalkulačky a návody

- [D-Central Off-Grid Solar Node Planner](https://d-central.tech/solar-node-planner/)
  -- interactive, Meshtastic/LoRa, sized for a Canadian winter.
- [Voltaic Systems off-grid sizing](https://voltaicsystems.com/sizing/) --
  interactive, generic IoT; aims at a power ratio of at least 1.5.
- [EastMesh wiki: Power & Solar](https://wiki.eastmesh.au/power/overview/) --
  a MeshCore community guide.
- [SDRstore: European winter battery and panel sizing](https://www.sdrstore.eu/solar-meshtastic-lilygo-european-winter-battery-panel-sizing/)
  -- a worked example with a commissioning checklist.
- [Meshtastic: measure power consumption](https://meshtastic.org/docs/hardware/solar-powered/measure-power-consumption/)
  -- how to measure your own node.
- [PVGIS (EU JRC)](https://re.jrc.ec.europa.eu/pvg_tools/en/) -- the sun
  where your node actually stands.

What this one adds: the per-option deltas measured on our bench, firmware
against firmware, and what an option costs in reception.
Co přidává tahle: rozdíly jednotlivých voleb změřené na naší lavici, srovnání
firmwarů a cenu voleb v příjmu.

## Data

All numbers live in one file,
[`power-data.json`](https://git.rfa.cz/tth-pub/meshcore-tth/src/branch/main/docs/power-data.json),
each with board, date, source and whether it was measured; new measurements
are new rows there.

<div id="pcalc-values"></div>
