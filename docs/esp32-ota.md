# Signed updates on the XIAO ESP32-S3 (bench only)

**HW-UNVERIFIED.** Build from source. No release artifacts or automatic
deployments. Existing environments keep their settings.

| PlatformIO environment | Transfer |
|---|---|
| Xiao_S3_repeater_ota | admin CLI and binary mesh chunks, USB console |
| Xiao_S3_room_server_ota | same |
| Xiao_S3_sensor_ota | same |
| Xiao_S3_companion_ota | [companion update v1](companion-fw-update.md), paired BLE and physical USB on the same image |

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

The shared [MCFW layout 2](ota-admin.md#package) and admin commands apply.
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
CDC connected). `Serial` is true only while a host has the CDC port open, a
USB charger or power bank does not count. D0 is an external divider: confirm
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
pio run -e Xiao_S3_companion_ota -t mergebin
python test/esp32_ota/run.py --bootloader-dir .pio/build/Xiao_S3_companion_ota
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

## Bench procedure (planned, no hardware results)

Use a dedicated board with a working SX1262 and an antenna in RF isolation.
Keep all nodes off the live mesh. Use a clean test checkout. Set PORT to its
exact /dev/serial/by-id/ path matched by serial number, MAC to the paired
peer. Save the original image, identity and preferences before provisioning.
Use Python 3.12+, cryptography, detools, pyserial and bleak. For the existing
CLI tools install the tth.meshcore collection as in [ota.md](ota.md#tools).

1. Run `python test/esp32_ota/run.py` with g++ and OpenSSL headers.
   Expect both formats and all simulated fault points to pass. Use
   `python test/esp32_ota/run.py A.bin B.bin` for two real application images.
2. In a fresh checkout without a local override, prepare a disposable key
   and build the initial app. Keep the key outside the checkout. The first
   upload must include the partition table, otadata and bootloader.

   ```sh
   work=$(mktemp -d)
   key="$work/test.key"
   pub=$(python tools/ota_pack.py keygen --key "$key")
   (set -C && printf '[ota]\npubkey = %s\n' "$pub" > platformio.local.ini) || exit 1
   env=Xiao_S3_companion_ota
   epoch=$(git log -1 --format=%ct)
   SOURCE_DATE_EPOCH=$epoch pio run -e "$env" -t upload --upload-port "$PORT"
   cp ".pio/build/$env/firmware.bin" "$work/A.bin"
   sha256sum "$work/A.bin" ".pio/build/$env/bootloader.bin"
   python tools/ota_companion.py --port "$PORT"
   python tools/ota_companion.py --ble "$MAC"
   ```

   Expect identical target, epoch and base over both links. Check the
   bootloader hash above. A non-paired peer must be denied or asked to pair.
3. Build B for the same target and a newer epoch. Keep the board on A.

   ```sh
   SOURCE_DATE_EPOCH=$((epoch+60)) pio run -e "$env"
   cp ".pio/build/$env/firmware.bin" "$work/B.bin"
   python tools/ota_pack.py pack "$env" --key "$key" --out "$work/B.full"
   python tools/ota_pack.py diff "$env" --key "$key" --base "$work/A.bin" --out "$work/B.delta"
   python tools/ota_companion.py --port "$PORT" "$work/B.full"
   ```

   Interrupt the client during DATA without removing power, then rerun the
   same command. Expect a nonzero offset and eventual verified B while
   INFO still identifies A. Use `python tools/ota_companion.py --port "$PORT" --cancel`.
   Expect idle and A after a reset.
4. Run `python tools/ota_companion.py --ble "$MAC" "$work/B.delta" --apply`.
   Reconnect after 10 s and again after a power cycle. INFO should match
   `sha256sum "$work/B.bin"`. Repeating the same delta must fail the base
   check. Repeat on USB using the next build and B as the base.
5. On B build a deliberately crashing trial and apply it.

   ```sh
   SOURCE_DATE_EPOCH=$((epoch+120)) PLATFORMIO_BUILD_FLAGS=-DFW_OTA_TEST_CRASH=1 pio run -e "$env"
   python tools/ota_pack.py pack "$env" --key "$key" --out "$work/crash.full"
   python tools/ota_companion.py --port "$PORT" "$work/crash.full" --apply
   ```

   Expect a panic before confirmation, another reset and B again on both
   links. Never install this test image as the initial USB image.
6. Build a normal C with epoch+180 and pack C.full as in step 3. Run
   `python tools/ota_companion.py --port "$PORT" "$work/C.full"`. Cut all
   power during VERIFY (state 5), restore it and query INFO. Expect B,
   idle and unchanged contacts. Repeat at several points, then complete
   C normally. Cut power after APPLY and before confirmation as a separate
   test. Expect a complete B or a fresh trial of C depending on timing.
7. For each console role redo steps 2 and 3 with its environment. Compare
   `fw ver`, `fw status`, `fw base` and `fw bl` to A. Run
   `python tools/ota_push.py "$PORT" "$work/B.full"`, check ready and A,
   then `fw abort`. In isolation with an authorized admin and known direct
   route run `python tools/ota_mesh_push.py "$COMPANION" "$NODE" "$work/B.delta" --apply`.
   Expect B and normal RX after reboot. Verify remote refusal of
   `fw begin 57345`, older packages and `fw apply force`. Check that
   `start ota` still starts the Wi-Fi service when idle. Reboot to exit.
8. With a calibrated low battery input, USB disconnected and a paired
   BLE client, expect APPLY error 14 and unchanged boot choice. During
   VERIFY measure loop latency and compare reception of known bench
   packets and watchdog resets with idle. Record heap/PSRAM headroom,
   transfer duration and BLE reconnect behavior before removing the marker.
