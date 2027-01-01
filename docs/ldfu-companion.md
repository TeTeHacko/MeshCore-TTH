# Companion as an LDFU sender (experimental)

A companion with an SX1262 sends a whole firmware image to a node that runs an
[LDFU bootloader](https://github.com/mesh-cz/ldfu-bootloader), so no separate
LDFU updater board is needed. The host (a PC, later an app) keeps the image and
streams it while the companion sends it: 456 KB do not fit into the free flash
of an nRF52840 companion.

Radio protocol: [LDFU PROTOCOL.md](https://github.com/mesh-cz/LDFU/blob/main/docs/PROTOCOL.md),
version 2 (bootloader 1.1.0+). Version 1 bootloaders send the token in clear and
are refused. A node with our [bootloader with every way](nrf52-rollback.md#one-bootloader-with-every-way)
works the same (it reports version 0.11.0 in its beacons).

## Build

On in the released BLE companions of the XIAO nRF52840, SenseCAP Solar, RAK4631 and
Heltec T114. Only the XIAO has sent an image, on the other three it is compiled only. The
T1000-E has an LR1110, which the sender does not drive.

For another environment add the two lines of `[ldfu_sender]` (`platformio.ini`), e.g. in
`platformio.local.ini`:

```ini
[env:ldfu_companion]
extends = env:<an SX1262 companion>
build_flags =
  ${env:<an SX1262 companion>.build_flags}
  ${ldfu_sender.build_flags}
build_src_filter =
  ${env:<an SX1262 companion>.build_src_filter}
  ${ldfu_sender.build_src_filter}
```

The app needs no change to carry on: a companion without the sender and one with it look the
same until it gets `CMD_LDFU`.

On an ESP32-S3 it also builds together with [signed companion updates](companion-fw-update.md)
(`0x71`; compiled only, never run): a running LDFU session refuses `0x71`, a trial
boot refuses `0x70`, both with `ERR_CODE_BAD_STATE`.

SX1262 only. Tried on XIAO nRF52840 + Wio-SX1262. Cost there: about 7 KB of
flash and 12 KB of RAM (11.5 KB of it the image buffer, `LDFU_BUF_CHUNKS`).

## What happens to the companion meanwhile

- The radio leaves the mesh: GFSK on the LDFU frequency. The companion sends
  and receives **nothing** on the mesh until the session ends (about 2-3
  minutes for a repeater image). Messages for it are not received.
- It transmits with the companion's own TX power setting.
- The host link keeps working, but only commands an app uses on connect are
  accepted (device query, app start, contacts, channels, time, battery, stored
  messages, reboot). Anything else returns `ERR_CODE_BAD_STATE`.
- When the session ends for any reason, the radio is set up as at boot and
  with the stored settings. No setting is written; after a reset the node
  starts with them anyway.

## On the air

What differs from the updater, measured with a XIAO nRF52840 + Wio-SX1262
sender and bootloader 1.1.0:

- **Every chunk asks for an ACK** (window of 1, `-D LDFU_WINDOW=n` changes it).
  With windows of 4 or 16 the node took the first chunk of a window and then
  heard nothing for seconds, not even a POLL, whatever the gap between frames
  (8-100 ms). The same node takes the updater's windows of 16; why is not known.
- The TCXO stays on during a session and a frame that is answered is waited for
  inside `send()`, so the receiver is on when the node answers (5 ms later).
  Without this the companion missed most answers.
- At least 8 ms between frames: the node needs it to receive again after its ACK.

A 456 KB image takes about 150 s (the updater: 123-162 s), about 80 s of it the
companion's own air time and 12 s the node's: at 10 % duty cycle that is a few
transfers per hour.

## Before the transfer

Put the target into radio DFU with `start ldfu ota [MHz] [token]` (console or
remote admin). The reply names the node id and the token. The companion needs
both.

## From a PC

`tools/ldfu_send.py` does all of the below, over USB or BLE:

```sh
tools/ldfu_send.py --port /dev/serial/by-id/usb-... --reply-file reply.txt firmware.zip
tools/ldfu_send.py --ble AA:BB:CC:DD:EE:FF --target 1A2B3C4D --token-file token firmware.zip
```

`reply.txt` holds the node's reply to `start ldfu ota` (id, frequency, token;
`-` reads it from stdin). Without it the token comes from `--token-file` or the
`LDFU_TOKEN` environment variable; it is never an argument and never printed.
Ctrl-C sends CANCEL. BLE needs a paired companion.

## Commands

All numbers little endian. `CMD_LDFU` = `0x70`, second byte = subcommand. Every
command is answered with a status frame (below), except on a companion without
LDFU, which answers `RESP_CODE_ERR` / `ERR_CODE_UNSUPPORTED_CMD`.

Everything but STATUS needs an authenticated transport (paired BLE; on builds
without BLE, USB), as for the other sensitive commands.

| sub | name | payload after the two bytes |
|---|---|---|
| 1 | BEGIN | flags u8 (0), freq u32 Hz (0 = 869525000), node id u32, token 8 B (zeros: none), image size u32, image CRC32 u32, image SHA-256 32 B, init length u8, init packet (`.dat`, ≤ 116 B: 14 B plain, 116 B signed for a locked bootloader) |
| 2 | DATA | offset u32, image bytes (up to 170 in one frame) |
| 3 | STATUS | – |
| 4 | CANCEL | – |

The image is the application `.bin` of the DFU package (`adafruit-nrfutil`
`.zip`), the init packet its `.dat`.

## Status frame (47 bytes)

Reply: first byte `0x70`, second the subcommand. Push: first byte `0xB0`,
second 0; sent on each change of state and after each window.

| offset | size | field |
|---|---|---|
| 2 | 1 | result: 0 ok, 1 busy, 2 bad argument, 3 no session, 4 transport not authenticated, 5 DATA ahead of `have` |
| 3 | 1 | state: 0 idle, 1 scanning, 2 START, 3 erasing, 4 data, 5 FINISH, 6 FINISH unanswered, 7 aborting, 8 done, 9 failed |
| 4 | 1 | reason: 0 none, 1 no answer, 2 node status, 3 node lost, 4 host stopped, 5 cancelled, 6 bootloader too old, 7 probably done, 8 node still beacons, 9 radio |
| 5 | 1 | last status of the node (PROTOCOL.md 2.6) |
| 6 | 4 | `have`: image offset the companion expects next |
| 10 | 4 | `limit`: offset it can buffer up to |
| 14 | 2+2 | chunks the node holds, chunks in total |
| 18 | 1+1 | RSSI of the node here, of us at the node (dBm, signed) |
| 20 | 2+4+1 | board id, bootloader version, beacon flags |
| 27 | 4+4 | frames sent, data frames sent |
| 35 | 4 | own air time, ms (computed) |
| 39 | 4 | session time, ms |
| 43 | 2+2 | answers heard from the node, waits for one that ran out |

## Flow control

The host sends DATA from `have`, never beyond `limit`, and takes `have` and
`limit` from every reply or push:

- `limit` is 0 until the node accepted START (the offset to start at is not
  known before: a suspended session resumes in the middle).
- `have` may jump forward (resumed session): the host continues there.
- Result 5 (a frame was lost on the host link): go back to `have`.
- The companion holds 48 chunks (11 520 B). A few DATA frames in flight are
  enough; replies give the pace.
- While `limit` = `have` (buffer full) nothing needs to be sent; a STATUS every
  second shows the host is still there.

## How a session ends

| what | node afterwards |
|---|---|
| done | runs the new image, settings kept |
| CANCEL | session aborted: application erased, waits in radio DFU for a new START (which erases again). Should the ABORT not reach the node, it behaves as for a host that left |
| the host sends no data for 15 s (or nothing at all for 60 s), or the companion resets | keeps what it has, offers to resume after 60 s; a new BEGIN with the same image continues |
| wrong token | unchanged, back to its application after 10 minutes |

**A node whose transfer did not finish has no application** and stays in radio
DFU until a transfer finishes (see the LDFU documentation). Keep the image and
the token.

## Sources

The session and radio code is derived from the LDFU updater 1.2.2
([mesh-cz/ldfu-updater](https://github.com/mesh-cz/ldfu-updater), MIT,
Copyright (c) 2026 MeshCore Czech (mesh-cz)).
