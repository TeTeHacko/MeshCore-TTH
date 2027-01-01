# Return to the previous firmware on nRF52840

An update pushed with `fw apply` ([ota.md](ota.md)) that crashes, hangs or never gets its
receiver running is taken back by the node itself: the previous image is kept in the
external flash chip and the **bootloader** puts it back. The new firmware does not have to
cooperate, not even to reach `main()`.

> [!WARNING]
> New and little tried ([what was](#tried-on-the-bench)): each case once on the bench, never with
> a real power cut, never on a mast. No promise of stability.

## Where it is

| | |
|---|---|
| firmware | released `-ota` and `-observer-ota` images of the XIAO nRF52840 repeater, room server and sensor and of the SenseCAP Solar repeater |
| bootloader | our releases from `0.11.0-tth5` on (XIAO, XIAO Sense, SenseCAP Solar) |

It takes both. On any other bootloader the images behave as before: `fw apply` is the same and
`fw status` only ends with `, no rollback: bootloader`.

The other boards do not get it: the flash chip driver drives P0.20-P0.25, and on the RAK4631,
the Heltec T114 and the T1000-E those pins are wired to something else.

Your own build: `-D FW_ROLLBACK=1 -Wl,--wrap=flash_nrf5x_event_cb` on top of `FW_OTA`, in an
env of a board that says `FWR_EXT_FLASH`.

It needs three things, and `fw status` says beforehand which one is missing:

| `fw status` ends with | meaning |
|---|---|
| `, rollback` | the next `fw apply` keeps the running image |
| `, no rollback: bootloader` | the bootloader cannot restore |
| `, no rollback: no flash chip` | no external flash of 2 MB or more answers |
| `, no rollback: backup failed` | the last backup did not read back right (until a reboot) |
| `, took back <version>: <reason>` | the last update was undone, and why |
| `, unconfirmed, backup was bad: <reason>` | it should have been undone, but the backup no longer matched its hash: the new image runs on |

Without a rollback `fw apply` does what it always did, with the same reply.

## What an admin sees

1. `fw apply` answers `OK backup, then applying <version> …, back in ~2 min, trial 60-180 s`.
   The backup runs in the main loop, the node keeps receiving; `fw status` shows
   `> backing up the running image, N %`. It is read back and hashed before anything
   else happens. If it fails, nothing is applied: `apply refused: backup failed`. Only
   another `fw apply` goes on, then without a rollback.
2. The rewrite and the reboot, as before (about 30 s).
3. The **trial**: one start. 60 s of a running main loop with the receiver on confirm the
   image. Until then `fw status` answers `> trial boot, waiting for 60 s of RX`, other
   `fw` commands, `start ota` and `start ldfu ota` answer `ERR: trial boot, wait for confirmation`.
4. **Any** reset before the confirmation brings the old image back: a crash, `reboot`, the
   reset button, a power cut, and after 180 s the watchdog.
5. The same image is refused afterwards: `ERR: this image was taken back (<reason>):
   fw apply retry`. `retry` is the way to try it again on purpose (after a power cut, say).

Reasons: `crash or reboot`, `watchdog`, `lockup`, `reset pin`, `power loss`, `power off`,
`apply interrupted` (the node was cut off in the middle of the rewrite). `get boot` has the
hardfault record of the image that crashed.

An `fw apply` that is interrupted no longer ends in DFU: the bootloader restores the old
image, and starts over if it is interrupted itself.

## How it works

The contract between the two sides is one header, `src/helpers/FwRollback.h`, the same file
in both repositories; `src/helpers/FwExtFlash.h` is the flash chip driver (plain SPI by
hand, no peripheral, no DMA). `src/helpers/FwTrial.cpp` is the application's side.

- **Backup**: external flash from 1 MB up. The chip is put into deep power-down afterwards.
- **Record**: in the bootloader settings page at `0xFF400`: size, CRC-16 and SHA-256 of
  the old image, the first bytes of the new one's SHA-256, its version, and flags that are
  written once each. It is valid only together with the settings word that commits the
  update, and that word is written last.
  The page is shared with an LDFU bootloader ([cli_commands.md](cli_commands.md)), which keeps
  its token at `0xFF800` and its requests from `0xFFC00`: `fw apply` replaces the previous
  record and the previous token and leaves the requests alone. The token stays valid
  during the trial (the application may still be rewritten) and is cleared at the first
  start that is not a trial. The [bootloader with every way](#one-bootloader-with-every-way)
  does both.
- **Bootloader** (`APP_ROLLBACK`, on top of `APP_WRITES_SETTINGS`): says what it can do in a
  structure at `0xFD900`. Before the application starts it looks at the record:

| record and image | what the bootloader does |
|---|---|
| no record, or already settled | nothing, starts the application |
| new image whole, not started yet | marks it started, arms the watchdog, starts it |
| new image not whole | restores |
| started, not confirmed | restores |
| confirmed | starts it |
| restore due, but the backup does not match its hash | touches nothing: a whole new image goes on running, otherwise DFU as before |

- **Watchdog**: 180 s, two channels. The application feeds channel 0 as usual and
  channel 7 only once the image is confirmed. An image that hangs while it keeps feeding
  channel 0 is therefore reset all the same. A running nRF52 watchdog cannot be changed or
  stopped: when the previous image's 30 s watchdog still runs, the bootloader first waits
  for it to bite.

## One bootloader with every way

The bootloader built with `APP_WRITES_SETTINGS=1 APP_ROLLBACK=1 LDFU=1 LTO=1` (our nRF52
bootloader, released as `0.11.0-tth5`) has USB, BLE DFU, radio DFU
([LDFU](https://github.com/mesh-cz/LDFU) 1.1.0) and the rollback in one image. Its version
stays `0.11.0-tthN`; the firmware recognises it by the bits in the structure at `0xFD900`:

| bootloader | `start ota` | `start ldfu ota` | `fw apply` |
|---|---|---|---|
| ours up to `0.11.0-tth4` | BLE DFU | `ERR: bootloader is not LDFU` | no token, no rollback |
| LDFU 1.1.0 (`ldfu-1.1.0`) | `ERR: LDFU bootloader, use: start ldfu ota` | radio DFU | token |
| with every way (`0.11.0-tth5`) | BLE DFU | radio DFU | token and rollback |

Older firmware on it runs as on `0.11.0-tth4`: `start ldfu ota` says it is not LDFU, `fw apply`
gives no token.

**Without a valid application** the bootloader first restores the previous image if it can.
Otherwise the ways take turns, with a reset between them: USB when there is USB power (5 s
to enumerate; not on a SenseCAP Solar), BLE DFU for 60 s (`AdaDFU`, at the node's address
+ 1), LDFU for 60 s. A way somebody uses goes on. After a BLE
DFU that was cut off the node first stays in BLE for up to 12 minutes (the 6 minute inactivity
timer, twice), then the ways take turns. After 20 rounds without USB power each round is
followed by 10 minutes of sleep, so a node on a battery can be reached for 2 minutes out of 12.

> [!WARNING]
> A node without an application and without a token takes an application from **any** LDFU
> updater in range, as with LDFU 1.1.0. A token is there after an interrupted radio update
> or `fw apply`. A locked bootloader takes only a signed package, over the radio, too.

The bootloader itself is updated over USB or BLE, not over the radio (LDFU 1.1.0 can).

Bytes used of 38912 (gcc 14.2, with `LTO`): XIAO 36952, locked 36404; SenseCAP Solar 36880,
locked 36340. Tried on one XIAO nRF52840, 1 January 2027, each once, LDFU at -9 dBm with a
companion as the sender ([ldfu-companion.md](ldfu-companion.md)):

| case | result |
|---|---|
| BLE DFU of a repeater image (468 kB) | 2.5 min, settings kept |
| LDFU of the same image after `start ldfu ota` | 159 s, 80 s on the air |
| `fw apply` of a delta | confirmed after 60 s |
| image that crashes before `main()` | back 55 s after `fw apply`, `crash or reboot` |
| reset in the middle of the rewrite | back 13 s after the reset, `apply interrupted` |
| application erased, USB power | BLE after 5 s, LDFU 64 s later, taken without a token |
| application erased, as on a battery (check for USB power forced off) | BLE, LDFU, pause, BLE DFU taken in the next round |
| pause | draws no more than SYSTEMOFF does on this board (within 0.01 mA); the BLE and LDFU windows about 13.6 mA more at 5 V |
| locked build, LDFU | unsigned package refused before the erase, signed one taken |
| `0.11.0-tth4` replaced over BLE (SoftDevice + bootloader), then the application over BLE | 4 min altogether, settings kept |
| nRESET once / twice within 0.3 s | application / USB DFU |
| on a second XIAO (Sense), from LDFU 1.1.0: UF2 self-update of the bootloader | application and settings kept |
| the same board: application as UF2, over USB serial from `dfu serial`, after a 1200 Bd touch | taken each time |

The same day on one **SenseCAP Solar P1** (on USB, with its cell), each once, the bootloader
built with `DEFAULT_TO_OTA_DFU` + `OTA_DFU_ONLY_WITHOUT_APP`, repeater images of 515 kB:

| case (SenseCAP Solar) | result |
|---|---|
| `0.11.0-tth4` with rollback replaced over BLE from a bonded host, as on a mast | 93 s; the application is gone then |
| application over BLE onto it | 2.5 min, settings kept |
| BLE DFU of the whole application, LDFU of it after `start ldfu ota` | 3 min; 176 s, 88 s on the air; settings kept |
| `fw apply` of a delta | confirmed |
| image that crashes before `main()` | back 63 s after `fw apply`, `crash or reboot` |
| reset in the middle of the rewrite (from the firmware, page 60) | back 20 s after `fw apply`, `apply interrupted` |
| no application (after the bootloader swap) | BLE and LDFU take turns of 60 s, USB does not show up; application taken over BLE |
| BLE DFU cut off at 28 % | back to taking turns after about 12 min, then the application taken over LDFU without a token |
| locked build, in over BLE | unsigned application refused (START has erased the one on the node by then), signed one taken over BLE and over LDFU (178 s) |
| locked build, signed plain bootloader over BLE | taken, unlocked again; unsigned application taken after it |

Not tried here: the pause (skipped on USB power), running from the cell alone, `fw apply` and
a rollback on the locked build. The unlock over BLE was tried on a XIAO first, as this board
has no other way back without SWD; there the locked build refused an unsigned bootloader, too.

## Limits

- Firmware that confirms itself and fails later is not covered; that is what
  `radio.silence` and `radio.txstall` are for.
- Settings the new image rewrote during its trial are not taken back.
- After a confirmed update the 180 s watchdog runs until the next power-on, instead of the
  30 s one.
- An image built without `FW_ROLLBACK` never confirms itself, so installed through
  `fw apply` it is taken back. Going back to such a build is a job for USB or BLE DFU.
- A double reset during a restore (15-40 s) does not lead into DFU, it starts the restore
  over.
- The image lies readable in the external chip. On a node with secrets built in and a
  locked bootloader that matters.
- A companion that uses the external flash through QSPI may need a power cycle to find the
  chip again after it was put to sleep.
- The backup overwrites the external flash from 1 MB up. A XIAO that used to be a companion
  still has its filesystem there: switched back to a companion later, it may find it damaged.
  Export what you want to keep first, and expect to format it.
- The OTA tools count the update done once the node answers with the new version, which is
  during the trial. Ask `fw status` again some 3 minutes later: `took back` says it came back.
- An updater that retries by itself has to skip a version the node reports as taken back.

## Cost

Measured on a XIAO repeater built with `FW_ROLLBACK` and the XIAO bootloader (gcc of each build):

| | |
|---|---|
| firmware | 7.9 kB of flash, no static RAM worth mentioning, 4 kB of heap during the backup |
| bootloader | 2.4 kB (3.2 kB stay free), 1.4 kB in the locked build (4.0 kB free) |
| backup with its check | 7 s in the background |
| longer `fw apply` | up to 30 s more, when the old image's watchdog has to bite first |
| restore | about 20 s |
| current | none: the chip in deep power-down takes about 15 uA less than before |

## Tried on the bench

31 December 2026, one XIAO nRF52840 with a Wio-SX1262 (P25Q16H), console and SWD through a
Debug Mate, each case once. Host tests (`pio test -e native -f test_fwrollback -f
test_fwextflash`) cut the power at every flash operation, on the board only a reset did.

| case | result |
|---|---|
| good image, without and with the SoftDevice running | confirmed after 60 s, settings kept |
| image that crashes before `main()` | back 56 s after `fw apply`, `crash or reboot` |
| image that crashes 20 s into the trial | back, `crash or reboot` |
| image that hangs and keeps feeding channel 0 | back 236 s after `fw apply`, `watchdog` |
| `reboot` during the trial | back, `crash or reboot` |
| reset during the backup | old image, nothing lost |
| reset in the middle of the rewrite, and again in the middle of the restore | back, `apply interrupted` |
| backup spoiled during the trial, then a crash | nothing overwritten, the new image runs on, `backup was bad` |
| bootloader without the marker | `no rollback: bootloader`, `fw apply` as before |

31 December 2026, the same day, one SenseCAP Solar P1 on the bench (on USB), bootloader
with `APP_ROLLBACK` from `0.11.0-tth4`, console over its own USB, updates pushed as delta
packages, each case once:

| case (SenseCAP Solar) | result |
|---|---|
| `fw status` with the new bootloader and image | `, rollback`: the chip answers |
| good image | confirmed after 60 s of trial, name, radio, BLE and `owner.info` kept |
| image that crashes before `main()` | back 62 s after `fw apply`, `crash or reboot` |
| image that crashes 20 s into the trial | back, `crash or reboot` |
| image that hangs and keeps feeding channel 0 | back 241 s after `fw apply`, `watchdog` |
| room server: good image | confirmed, settings kept |
| room server: image that crashes before `main()` | back 56 s after `fw apply`, `crash or reboot` |

The sensor with `FW_ROLLBACK` is only compiled (`Xiao_nrf52_sensor`), never run; there is no
sensor build for the SenseCAP Solar. The SenseCAP room server was tried but is not released.

### Putting the bootloader in over USB

On a SenseCAP Solar use the **UF2 self-update** of the bootloader alone (`dfu uf2`, copy
`update-sensecap_solar_p1_bootloader-*_nosd.uf2` to the `SENSECAP` drive): the application
and its settings stay, and USB stays reachable. The SoftDevice + bootloader package over
serial DFU erases the application, and this board's bootloader without one comes up in BLE
OTA only. The self-update stages the new bootloader at `0xE0000`, inside the ExtraFS area:
harmless for a repeater or a room server, not for a companion that keeps data there. The
drive and the board ID look alike on a XIAO and a SenseCAP (same VID/PID, the bootloader
accepts both files), so check `INFO_UF2.TXT` and the file name before copying.

Still to do, the riskiest first:

1. A **real power cut**: during the backup, the rewrite, the restore and in the first
   second of the trial, ten times each. On a board with a cell that means cell **and** USB
   off, or the cell out and the USB cable pulled.
2. The sensor on a board, and a locked bootloader with the rollback (`fw apply`, a bad image).
3. An update over the mesh with an admin who sees the trial and the outcome.
4. A day of running after a confirmed update (180 s watchdog, sleep), and 20 updates in a
   row, good and bad ones mixed.
5. Only then a node on a mast.
