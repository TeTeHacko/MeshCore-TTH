<!-- SPDX-License-Identifier: MIT -->
# tools/

Host-side tools for MeshCore nodes of this fork: consoles, flashing, bench
tests and diagnostics. Every script answers `--help` without touching a port,
a node or the network. They serve an experimental fork that is not meant for
regular users (see the [README](../README.md)); several of them transmit or
reflash a node.

## Your boards: the local config

The tools carry no board serial, MAC or host of anyone's bench. Names like
`b1` resolve through one file outside the repo:

    ~/.config/meshcore-tools/config.ini      (or $MESHCORE_TOOLS_CONFIG)

Start from [`config.example.ini`](config.example.ini); the format and the shell
interface are in `mctools_config.py --help`. Without a config everything still
works with full USB serial numbers, BLE MACs and port paths. Two fields matter
for safety: `protect` (flashing tools refuse the board unless told to) and
`refuse` (console tools do not open it at all, e.g. the radio of an observer
running other firmware). No secrets go in there.

Serial ports are always matched in `/dev/serial/by-id` by the USB serial
number: a `ttyACM` number changes with every replug and would point a tool at
a different board.

## Consoles

| tool | what |
|---|---|
| `serial_cli.py` | text console over USB: send commands, print the replies |
| `ble_cli.py` | the same console over BLE (Nordic UART); needs a bonded node |
| `ble_pair.py` | non-interactive BLE pairing by PIN (bluetoothctl over a pty) |
| `serial_tcp_proxy.py` | a board's USB console on a localhost TCP port, for a board on another host (SSH tunnel) |

## Flashing

| tool | what |
|---|---|
| `flash_node.sh` | flash any board: picks USB DFU, UF2 or BLE from what the board is doing, refuses `protect`ed boards |
| `xiao_uf2_flash.sh` | XIAO nRF52840 through its UF2 drive, to a named board, verified by reading the version back |
| `xiao_serial_dfu.sh` | XIAO over USB serial DFU (console `dfu serial`, or a 1200-baud touch for a companion), waits for the bootloader port before nrfutil; plain or `.blsigned.zip` for a locked bootloader. No drive, no mount, no root |
| `ble_flash_node.sh` | BLE OTA of a node out of reach of a cable, with the checks around it (silence, services, version) |
| `ble_dfu.py` | legacy Nordic DFU over BLE for the Adafruit nRF52 bootloader (buttonless, both phases). An `AdaDFU` bootloader says its version in the Device Information firmware revision: 0.10 and newer get mtu-3 packets (244 B at MTU 247; a 476 kB XIAO image in ~30 s, the whole buttonless DFU ~80 s with the fixed bootloader from `docs/locked-bootloader.md`), older ones (Seeed 0.6.1 on the XIAO, SenseCap Solar) get 20 B from the start: they take no bigger ones, and finding out mid-image is too late (the app is already erased, the XIAO then comes back as USB DFU only). On an old bootloader it is slow (~4-10 min): for repeated bench swaps use the `-ota` images and `ota_push.py`. The init packet goes in pieces of 20 B, so a signed one (116 B, locked bootloader) also gets through an MTU of 23 |
| `build_version.py` | PlatformIO pre-script: real version and UTC build timestamp (`SOURCE_DATE_EPOCH` / HEAD commit time on clean trees, current time when dirty) scoped to project sources so library/framework builds stay cacheable |
| `ccache_wrap.py` | PlatformIO pre-script: wraps all C/C++ compiler invocations (framework, libraries, project) with `ccache` via `AddBuildMiddleware` (no-op if `ccache` is absent) |
| `stack_check.py` | PlatformIO post-script of every nRF52 build: adds up the stack frames of the deepest call chain of the loop task in the linked ELF and fails the build above 3632 of its 4096 B (the rest is an interrupt, a task switch and a reserve for calls through pointers it cannot see). Functions that call each other in a circle (littlefs) are counted once each, by trying every way through, so the result does not depend on their order in the image. By hand: `--worst 5 firmware.elf` lists the deepest chains. Test: `.tth/tools/test_stack_check.py` |
| `pio_lock.py` | library lock for PlatformIO (`platformio.lock`): `install` the locked versions before a build, `check` that nothing else resolved, `freeze` a resolution, `moved` against git |
| `bl_sign_pkg.py` | DFU zip for a board with the signed (`SIGNED_FW`) Adafruit bootloader: `adafruit-nrfutil dfu genpkg --key-file` with its two Python 3 bugs on that path fixed; `--sd-bl` signs a SoftDevice + bootloader package (device revision 52840), the only way a locked board takes a new bootloader |
| `bl_verify_pkg.py` | checks a DFU zip the way the signed bootloader will (device type, ECDSA P-256 over the init packet, image length and hash; device revision 52840 for SD/BL packages) |
| `bl_allowed_key` | the public key the signed bootloader carries (`SIGNED_FW_QX`/`QY`) |

## Admin-pushed firmware update (experimental `-ota` images)

| tool | what |
|---|---|
| `ota_pack.py` | `fetch` a signed package of a release and check it; `info`; build and sign your own (`pack`, `diff`) |
| `ota_companion.py` | [update the connected ESP32 companion](../docs/esp32-ota.md) over USB or paired BLE, resume, cancel, verify or apply |
| `ota_push.py` | push a package over the USB console (text, or the mesh protocol via `fw bin`); on an LDFU node `fw apply` goes with a token saved to disk first (`--token-dir`) |
| `ota_mesh_push.py` | push a delta over the mesh through a companion, as admin (`--side`: on a side channel via `tempradio`); LDFU token as in `ota_push.py` |
| `ota_collection.py` | finds the OTA engine both push tools run: the tth.meshcore Ansible collection's module_utils |
| `ota_ramlib.py` | PlatformIO script: runs the delta applier from RAM (a build dependency) |
| `ota_check_ramfunc.sh` | checks that an `-ota` build's RAM code never calls into flash |
| `ota_allowed_signers` | the release signer (`ssh-keygen -Y verify`) |

How it works: [docs/ota.md](../docs/ota.md).

## LDFU: a companion sends a whole image (experimental)

| tool | what |
|---|---|
| `ldfu_send.py` | send a DFU package to a node with an LDFU bootloader through a `WITH_LDFU_SENDER` companion (the released BLE companions of the nRF52840 SX1262 boards), over USB (`--port`) or BLE (`--ble`); `--status`, `--cancel`. Test: `.tth/tools/test_ldfu_send.py` |

How it works: [docs/ldfu-companion.md](../docs/ldfu-companion.md).

## Bench and diagnostics

| tool | what |
|---|---|
| `board_probe.py` | what runs on each board on USB, and whether that changed |
| `fleet_test.py` | regression smoke test of the bench boards after a firmware change (boards `x0`..`x9` from the local config, `mctools_config.py`) |
| `bench_soak.py` | long run: who hears whom over time, when a board reboots or goes deaf |
| `radio_stall_watch.py` | watch a `RADIO_DIAG` node until its receiver stalls |
| `mesh_sniffer.py` | passive sniffer: every frame the radio hears, decoded on the host |
| `preset_trace.py` | TRACE along a fixed path on a chosen radio preset |
| `fw_room_smoke.py` | smoke test of a firmware room server over the air |
| `power_ab.py` | A/B current measurement with a UC96 meter (alternating cells); `--ina <url>` uses a solar controller's live INA226 instead, without USB, and saves the raw samples |
| `companion_backup.py` | back up a companion (contacts, channels, settings) before flashing, diff and restore after |
| `gen_node_id.py` | a node identity whose path hash collides with no known repeater |

`fleet.py` and `mctools_config.py` are the shared board lookup.
