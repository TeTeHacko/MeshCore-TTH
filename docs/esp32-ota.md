# Signed updates on the XIAO ESP32-S3 (experimental)

A signed package goes into the other application slot, and an image that does not come up is
rolled back by the ESP-IDF bootloader. New and little tried ([results](#bench-results-31-december-2026),
[not tried](#not-tried)), no promise of stability.

## What is released

`Xiao_S3_repeater-ota`: a repeater on a XIAO ESP32-S3 with a Wio-SX1262 on the **header pins**
(`variants/xiao_s3`). The kit with the B2B connector (`Xiao_S3_WIO`) has the radio on other
pins and this image does not drive it. The room server, the sensor and the companion are
not released; build them yourself.

### Moving a node to it

Once over USB, with the **merged** image, which brings the bootloader the updater insists on:

```sh
esptool.py --chip esp32s3 --port <port> write_flash 0x0 Xiao_S3_repeater-ota-<release>-merged.bin
```

* The partition table is the board's default_8MB.csv, the same as in upstream's XIAO S3 images.
* Name, keys and settings live in SPIFFS, which this write does not reach. NVS (BLE bonds,
  saved Wi-Fi) is erased.
* Do not use "erase flash" or a full wipe: that takes SPIFFS along.
* Check: `fw bl` answers `> dual slot, rollback`. If not, the bootloader or the partitions are
  others and the updater refuses every package.

Later releases come as packages, see [ota.md](ota.md). The plain `.bin` is for the
application slot only; after an earlier Wi-Fi `start ota` the node may be running from the
second slot, where writing the first one changes nothing.

## Your own build

Any XIAO S3 environment of `variants/xiao_s3` takes the signed updates with two settings
in the environment of the shell; the companion also needs `-D ENABLE_USB_INTERFACE`:

```sh
PLATFORMIO_BUILD_FLAGS="-D FW_OTA=1" FW_OTA_VARIANT=ota pio run -e Xiao_S3_room_server
```

`FW_OTA_VARIANT` makes the target name (`Xiao_S3_room_server-ota`), which a node compares
with the package's. Keep it: an image with another name takes no package built for this one.
Packages are checked against `[ota] pubkey`.

| Environment | Transfer |
|---|---|
| Xiao_S3_repeater | admin CLI and binary mesh chunks, USB console |
| Xiao_S3_room_server | same, compiled and one update on the bench |
| Xiao_S3_sensor | same, compiled and one update on the bench |
| Xiao_S3_companion_radio_ble | [companion update v1](companion-fw-update.md), paired BLE and physical USB on the same image |

The companion accepts update frames only on USB or its authenticated BLE
interface. The ESP32 NUS RX characteristic requires encrypted MITM writes.
The separate Wi-Fi TCP interface cannot use this command. On console nodes
the existing Wi-Fi `start ota` remains available, with its own trust model.
It and signed OTA cannot own the inactive partition at the same time.
Use `fw abort` to release a staged package. Reboot after starting Wi-Fi OTA
to return to signed updates.

## Images and flash

The Seeed 8 MiB board uses Arduino's default_8MB.csv. NVS starts at 0x9000,
otadata at 0xe000, the two 0x330000-byte app slots at 0x10000 and 0x340000,
SPIFFS at 0x670000 and the core dump at 0x7f0000. The signed updater writes
only the other application and uses IDF for boot selection. It never writes
the partition table, filesystem or bootloader.

Keep **firmware.bin and firmware.elf** together. The packer checks the
esptool trailer and embedded ELF SHA256. The base is SHA256 of the entire
application .bin, including the last 32 bytes. IDF 4.4.7
[process_appended_hash_and_sig](https://github.com/espressif/esp-idf/blob/v4.4.7/components/bootloader_support/src/esp_image_format.c#L811-L820)
counts those bytes in image_len. A merged flash dump, the ELF and the
digest stored at the end of the app all give the wrong base.

The shared MCFW layout 2 and [admin commands](ota.md#on-the-node) apply.
Only newer deltas of at most 57344 bytes go over the mesh. Repeater,
room server and sensor all dispatch admin request 0xF0. Writes have no
reply. Missing-unit queries echo the sender timestamp before the bitmap
response and use the request clock separately from CLI commands. The packer uses
slot size as the detools memory size. Full images use raw deflate. Staging
at setup needs 2138080 contiguous PSRAM bytes (2097120 for the package,
32768 for inflate and 8192 for the bitmap). A transfer survives link loss
while powered. A reset discards the session. A sender using the CLI must
keep its session ID and query missing units before resending.

On `fw verify` the node checks the signature, target, base, epoch and
payload. A FreeRTOS task on CPU0 uses the existing dry patch reader or
deflate decoder to write one sector at a time, yielding between sectors.
Each erase can still stall cached code. Repeater light sleep pauses
during verification and apply, and for 30 seconds after transfer activity.
An abandoned session can then sleep while retaining staging. The task verifies the ESP image and
the SHA256 read back from flash. Only `fw apply` selects the app, after
the normal power gate (minimum of five samples at least 3800 mV, or USB
host connected). `Serial` turns true once a USB host has enumerated the
board, nothing has to open the port: it follows the host's start-of-frame
packets. A charger or power bank sends none (from the framework source, not
tried on a board). D0 is an external divider: confirm
that it really measures half VBAT before relying on the gate. An unwired D0
floats and can read as anything, high enough to pass too.

A local console retains the explicit `fw apply force` for a board without a
battery. The companion has the same as a
[separate confirmation](companion-fw-update.md#trial-boot-and-power-confirmation-v1-extension):
only after a BATTERY refusal of the verified package, for one APPLY. A low
reading is not treated as "no battery" by itself, the firmware cannot tell a
floating pin from a flat cell. With the client:

```sh
python tools/ota_companion.py --ble "$MAC" pkg.mcfw --apply
python tools/ota_companion.py --ble "$MAC" pkg.mcfw --apply --confirm-external-power
```

## Rollback prerequisites

PlatformIO espressif32 6.11.0 / Arduino 2.0.17 uses
tools/sdk/esp32s3/bin/bootloader_qio_80m.elf. Both sdkconfig and the
qio_opi/include/sdkconfig.h used by the app enable
CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE and CONFIG_APP_ROLLBACK_ENABLE.
The built bootloader.bin is 15104 bytes, SHA256
`1776e4dd896a69d0a5c2e79957b0e2a88aa4129b1381d6478683515a1f6af343`.
The updater checks that hash on the board. With a different loader,
wrong slots or missing PSRAM it refuses BEGIN. Back up the node first
and install a complete matching build over USB. Audit rollback again
before changing the pinned digest.

### Bootloader bytes after flashing

With the pinned tools the direct and merged paths both produce header
`e9 03 02 3f` (DIO, 80 MHz, 8 MB) and the exact SHA256 above. Offline
reproduction with PlatformIO in ~/.platformio:

```sh
pio run -e Xiao_S3_companion_radio_ble -t mergebin
python test/esp32_ota/run.py --bootloader-dir .pio/build/Xiao_S3_companion_radio_ble
```

* PlatformIO espressif32 6.11.0 builder/main.py and the Seeed board JSON
  select `--chip esp32s3 --port PORT --baud 460800 --before default_reset --after hard_reset write_flash -z --flash_mode dio --flash_freq 80m --flash_size 8MB`.
  Arduino tools/platformio-build.py supplies `0x0000 bootloader.bin 0x8000 partitions.bin 0xe000 boot_app0.bin`, followed by `0x10000 firmware.bin`.
* Our [merge script](../merge-bin.py) runs
  `--chip esp32s3 merge_bin -o firmware-merged.bin --flash_mode qio --flash_freq 80m --flash_size 8MB`
  with the same four inputs. esptool 4.5.1 cmds.py
  `_update_image_flash_params` preserves the digest-protected header
  (byte 23 is 1) and warns about the conflicting QIO argument.
* The [official web flasher](https://flasher.meshcore.io/js/flash.js)
  uses address zero for our Custom Firmware ending in `-merged.bin`
  and for catalog `flash-wipe`. Both use flashMode, flashFreq and flashSize
  set to keep, compression on and baudrate and romBaudrate 115200.
  Plain app files at 0x10000 leave the installed bootloader untouched.
  The [FAQ](faq.md) merged write also supplies no flash overrides.

Keep the full digest check. Re-run the test on tool upgrades, including
versions that rewrite the header and recalculate the appended digest.
Never ignore a changed header or accept an image solely by its own trailer.

The loader's [selection code](https://github.com/espressif/esp-idf/blob/v4.4.7/components/bootloader_support/src/bootloader_utility.c#L344-L401)
changes NEW to PENDING_VERIFY and abandons an unconfirmed trial on reset.
Arduino [initArduino](https://github.com/espressif/arduino-esp32/blob/2.0.17/cores/esp32/esp32-hal-misc.c)
would mark it valid before setup. FwEsp32 overrides verifyRollbackLater and
confirms a trial boot only after **60 s of continuous loop and receiver
operation** with a working OTA backend. A gap of more than 2 s between loop
passes or more than 3 s outside RX starts the 60 s again, a short
transmission does not. Without confirmation a timer restarts the board
**180 s** after boot. Any reset before confirmation rolls back: a crash, the
timer, a watchdog, an admin `reboot`, power loss. RX mode proves successful
receiver startup. It does not prove RF range or detect a later failure. A
replacement must itself implement these checks. Signed OTA cannot enforce
how an arbitrary signed app boots.

During the trial a new update is refused. `fw status` and `fw bl` answer
`> trial boot, waiting for 60 s of RX`, `fw ver` and `fw base` work, other
`fw` commands and `start ota` answer `ERR: trial boot, wait for confirmation`.
The companion reports [state 7](companion-fw-update.md#trial-boot-and-power-confirmation-v1-extension).
The board does not light-sleep. `ota_push.py` and `ota_mesh_push.py` report
`applied` after a 60 s wait, which is from the still unconfirmed image: check
`fw status` (idle once confirmed) and `fw base` at least 3 minutes after the
apply.

The implementation reuses the repository's [detools and heatshrink](../src/helpers/fwpatch/detools/README.tth.md)
(BSD-2-Clause and ISC), existing inflate decoder, Crypto and identity code.
It calls ESP-IDF (Apache-2.0) via Arduino-ESP32 (LGPL-2.1). No new vendored
code. The host harness uses OpenSSL 3 (Apache-2.0) for SHA256 and Ed25519.

## Bench results (31 December 2026)

One XIAO ESP32-S3 with a Wio-SX1262 and a second node as the sender, at
869.85 MHz, 62.5 kHz, SF7, CR 4/5, -9 dBm. All images were built from the
same sources (`764f0be02`) and differ only in the build epoch (plus the
crash defines and, for one companion image, the voltage threshold). The
delta sizes below are therefore the floor, not the cost of a real change.

The bootloader read back from flash after a direct upload and after the
merged image had the pinned SHA256 both times. `fw bl` answered
`> dual slot, rollback` and `fw status` showed `free 2097120 B`.

**Writing the slot while the radio receives:** the sender posted 18 packets,
one every 4.1 s. The board received 18 of 18 when idle and 18 of 18 across a
full USB transfer and `fw verify`, `recv_errors` 0, no reset. The slowest
console reply in any run was 0.69 s, otherwise 0.09 s or less.

### Transfer and confirmation times

| Role and package | Bytes | Path | Transfer | Verify |
|---|---:|---|---:|---:|
| repeater, full | 814271 | USB console | 52-58 s | 12-18 s |
| room server, full | 790986 | USB console | 56 s | 12 s |
| sensor, full | 802712 | USB console | 52 s | 12 s |
| companion, full | 1085525 | companion, USB | 17 s | 23 s |
| companion, delta | 10122 | companion, BLE (MTU 176) | 29 s with verify | |
| repeater, delta | 7328 | mesh, 0 hops, companion over BLE, duty 10 % | 147 s (airtime 35 s) | 20 s |

Verify times are upper bounds, the clients poll every 3 to 6 s.

| Path of APPLY | Apply reply to confirmed image |
|---|---:|
| USB console (repeater, sensor) | 67 s |
| companion over USB | 65 s |
| companion over BLE | 65 s |
| mesh admin (repeater) | at most 67 s (first asked after a fixed 60 s wait) |

### Rollback and interruptions

All on the repeater unless noted; B is the confirmed image, C the newer one.

| Interruption | Result |
|---|---|
| chip reset over USB (RTS) 2 s into verify of B | old image A booted |
| image panics 0 s after the trial boot (inside `verifyRollbackLater`, before `setup`) | B again |
| image panics after 10 s, after 45 s | B again |
| chip reset over USB (RTS) 25 s into the trial of C | B |
| chip reset over USB (RTS) right after the APPLY reply, before the restart | B |
| companion USB transfer killed at 393216 B, client rerun | resumed at 399616, no board reset |
| same delta applied twice (companion, BLE) | second refused, wrong delta base |
| unpaired BLE client | no data |

During a trial `fw begin` was refused, `fw base` worked and the companion
reported state 7. Room server, sensor and companion each got one confirmed
update.

### Found on the bench

* `ota_companion.py` run in the 2 s between APPLY and the restart printed the
  old image and exited 0. Fixed, it now exits with "apply pending".
* The voltage gate is skipped whenever a USB host has enumerated the board,
  also with no program reading the port. This page said otherwise.
* This board reads 6308 mV on D0, more than any single cell, so the voltage
  gate alone would pass on it too. Check the D0 wiring before relying on it.
* First boot after a flash erase, companion builds with and without OTA: a
  query on USB while SPIFFS is being formatted leaves the companion silent
  until a reset, and the format does not finish. Without a query it comes up.
  Not part of the OTA change and not fixed.
* Rebuilding the companion at the same commit and epoch gave an image that
  differed in 66 bytes (embedded ELF SHA256 and the appended hash). A delta
  needs the very `firmware.bin` that was flashed, keep it.

### Not tried

Power cuts (only chip resets over USB), the BATTERY refusal with
`--confirm-external-power` or `fw apply force`, a board on a plain charger,
the 180 s deadline without a working receiver, remote refusal of oversized or
older packages and of `fw apply force`, the Wi-Fi `start ota` path, a mesh
update over one or more hops, a full image over BLE, a delta between
different sources, heap and PSRAM headroom. The repeater is released with these open.

## Bench procedure

The order is by risk: each step can sink the design, so **stop at the first
failure**. Steps 1-3 use the repeater, which has a console and packet
counters. BLE comes only after flashing, writing and rollback hold up.

Use a dedicated board with a working SX1262 and an antenna in RF isolation.
The builds carry the normal radio defaults and repeat on: keep
every node off the live mesh, and right after the first boot send
`set repeat off`, `set advert.interval 0` and
`set flood.advert.interval 0`. Set PORT to the board's exact
/dev/serial/by-id/ path matched by serial number, MAC to the paired peer.
Save the original image, identity and preferences before provisioning. Use
Python 3.12+, cryptography, detools, pyserial and bleak, and for the CLI tools
the tth.meshcore collection as in [ota.md](ota.md#tools).

**Any reset during a trial boot rolls back.** That includes esptool, the reset
button and a power cut.

### 0. On the host

Run `python test/esp32_ota/run.py` with g++ and OpenSSL headers. Expect both
formats and all simulated fault points to pass. Then, in a fresh checkout
without a local override, prepare a disposable key kept outside the checkout:

```sh
work=$(mktemp -d)
key="$work/test.key"
pub=$(python tools/ota_pack.py keygen --key "$key")
(set -C && printf '[ota]\npubkey = %s\n' "$pub" > platformio.local.ini) || exit 1
env=Xiao_S3_repeater
export PLATFORMIO_BUILD_FLAGS="-D FW_OTA=1" FW_OTA_VARIANT=ota
epoch=$(git log -1 --format=%ct)
esptool="$HOME/.platformio/penv/bin/python $HOME/.platformio/packages/tool-esptoolpy/esptool.py"
```

### 1. Bootloader and PSRAM after a clean flash

```sh
SOURCE_DATE_EPOCH=$epoch pio run -e "$env" -t upload --upload-port "$PORT"
cp ".pio/build/$env/firmware.bin" "$work/A.bin"
$esptool --chip esp32s3 --port "$PORT" read_flash 0x0 0x3b00 "$work/boot.bin"
sha256sum "$work/boot.bin" ".pio/build/$env/bootloader.bin"
```

Both hashes must equal the pinned one above. This compares what is really in
flash, not the file. Then on the console `fw bl` must answer
`> dual slot, rollback` and `fw status` must show `free 2097120 B`, which
means the PSRAM block was reserved. `free 0 B` with a matching bootloader
points at PSRAM or the partition slots.

Repeat both checks after the merged path, written the way the web flasher
does it (no flash overrides; this erases NVS including BLE bonds):

```sh
SOURCE_DATE_EPOCH=$epoch pio run -e "$env" -t mergebin
$esptool --chip esp32s3 --port "$PORT" write_flash 0x0 ".pio/build/$env/firmware-merged.bin"
$esptool --chip esp32s3 --port "$PORT" read_flash 0x0 0x3b00 "$work/boot-merged.bin"
sha256sum "$work/boot-merged.bin"
```

### 2. Writing the slot while the radio runs

```sh
SOURCE_DATE_EPOCH=$((epoch+60)) pio run -e "$env"
cp ".pio/build/$env/firmware.bin" "$work/B.bin"
python tools/ota_pack.py pack "$env" --key "$key" --out "$work/B.full"
```

Have a second bench node send a numbered series of packets, one every few
seconds, first with the board idle, then across the whole transfer and
`fw verify`: `python tools/ota_push.py "$PORT" "$work/B.full"`. Compare the
received count (`stats-packets`) with the idle run. Expect `ready`, A still
running, no reset (uptime keeps counting) and the console answering
throughout. Record the duration and the longest gap. Send `fw abort`. Then
repeat and cut all power during verify: A must boot, `fw status` idle.

### 3. Trial boot and rollback

1. `python tools/ota_push.py "$PORT" "$work/B.full" --apply`. Within the first
   minute `fw status` answers `> trial boot, ...` and `fw begin 512` is
   refused. After 60 s `fw status` is idle and `fw base` equals
   `sha256sum "$work/B.bin"`. Power cycle: still B.
2. Build a crashing image for each delay:

   ```sh
   for d in 0 10 45; do
     SOURCE_DATE_EPOCH=$((epoch+120)) PLATFORMIO_BUILD_FLAGS="-DFW_OTA_TEST_CRASH=1 -DFW_OTA_TEST_CRASH_DELAY_S=$d" pio run -e "$env"
     python tools/ota_pack.py pack "$env" --key "$key" --out "$work/crash$d.full"
   done
   python tools/ota_push.py "$PORT" "$work/crash0.full" --apply
   ```

   Expect a panic that many seconds after the trial boot, a reset and B again
   (`fw base`). Repeat with crash10 and crash45: all three must end on B. Never
   install a crash image over USB.
3. Build a normal C with epoch+180 and pack C.full. Apply it and press reset
   within 60 s: B. Apply again and cut power after APPLY, once before and once
   after the reboot: always a complete B or a fresh trial of C, never a dead
   board.

The 180 s deadline without a working receiver cannot be provoked without
breaking the radio; only the host test covers it.

### 4. Companion over USB

Set `env=Xiao_S3_companion_radio_ble` (with `-D ENABLE_USB_INTERFACE` added to
`PLATFORMIO_BUILD_FLAGS`), build A and upload it over USB as in step 1,
then build B and B.full as in step 2 and a delta:
`python tools/ota_pack.py diff "$env" --key "$key" --base "$work/A.bin" --out "$work/B.delta"`.
`python tools/ota_companion.py --port "$PORT"` must show capacity 2097120 and
caps 0x1f.

1. Interrupt `python tools/ota_companion.py --port "$PORT" "$work/B.full"`
   during DATA without removing power and rerun it. A nonzero offset proves
   that reopening the port did not reset the board. Expect verified B while
   INFO still says A. `--cancel` returns to idle.
2. Run it again with `--apply`, then a few seconds later without a package (in
   the 2 s before the restart it exits with "apply pending"): it reports the
   trial boot and waits for the confirmation. INFO then shows the SHA256 of B.
3. Battery-free: powered from a plain charger and driven over BLE (step 5),
   APPLY gives error 14 if D0 reads low, and
   `--apply --confirm-external-power` goes through.

### 5. BLE

`python tools/ota_companion.py --ble "$MAC"` shows the same target, epoch and
base as USB. A non-paired peer must be denied or asked to pair. Apply a
delta over BLE, reconnect during the trial (state 7) and after it, and again
after a power cycle. Repeating the same delta must fail the base check. With a
calibrated low battery input and no USB host APPLY must give error 14 and
leave the boot choice alone. Then do step 4.3. Record MTU, transfer duration,
reconnect behavior and heap/PSRAM headroom.

### 6. Other roles and the mesh path

For the room server and sensor redo steps 1-2 and one apply. Compare
`fw ver`, `fw status`, `fw base` and `fw bl`. On the repeater, in isolation
with an authorized admin and a known direct route, run
`python tools/ota_mesh_push.py "$COMPANION" "$NODE" "$work/B.delta" --apply`.
Expect B and normal RX after reboot. Verify remote refusal of
`fw begin 57345`, older packages and `fw apply force`. Check that `start ota`
still starts the Wi-Fi service when idle. Reboot to exit.
