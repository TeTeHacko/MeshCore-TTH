# Companion firmware update, wire version 1 (experimental)

Update the connected companion itself with a signed layout 2 .mcfw
([what the node checks in it](ota.md#on-the-node)). No LoRa traffic. Use the normal companion
framing on physical USB or MITM-paired BLE (NUS, ATT MTU >= 169 for the
largest frames, write with response, subscribe first). All operations require
this link, including INFO and STATUS. Replies go only to the requesting
interface. Unsupported builds return the usual unsupported command error.

Command and reply byte 0 = **0x71**, byte 1 = operation. Little endian
unsigned integers. One command outstanding, one reply per command, no
unsolicited update frames. Ignore unrelated notifications. All sizes and
offsets refer to the **whole package**, including its 256-byte manifest.

| Op | Request after the two bytes |
|---|---|
| 0 INFO | empty |
| 1 BEGIN | total u32, id[8] = first eight raw bytes of SHA256(package) |
| 2 DATA | offset u32, 1..160 bytes |
| 3 STATUS | empty |
| 4 CANCEL | empty |
| 5 VERIFY | empty |
| 6 APPLY | flags u8, 0 normally, bit 0 confirms an older or equal build, bit 1 confirms independent power (see below), all other bits zero |

## Reply (32 bytes, INFO 144 bytes)

| Offset | Size | Meaning |
|---|---|---|
| 2 | 1 | result of this request, see below |
| 3 | 1 | state 0 idle, 1 receiving, 2 ready, 3 failed, 4 checking manifest, 5 verifying/writing, 6 applying, **7 trial boot** |
| 4 | 1 | reason of last failure or apply refusal |
| 5 | 1 | protocol version 1 |
| 6 | 4 | have, next byte wanted |
| 10 | 4 | limit, exclusive upper bound for next DATA |
| 14 | 4 | total |
| 18 | 8 | package id, zero when idle |
| 26 | 2 | battery mV, 0 unknown |
| 28 | 4 | maximum package bytes, 0 if unavailable |
| 32 | 4 | INFO only, running build Unix epoch |
| 36 | 32 | running app SHA256 including esptool trailer, raw bytes |
| 68 | 48 | target (board and role, e.g. Xiao_S3_companion_radio_ble-ota), NUL-padded ASCII |
| 116 | 20 | running version, NUL-padded ASCII |
| 136 | 4 | running app size |
| 140 | 4 | capabilities, bit 0 full, bit 1 delta, bit 2 resume, bit 3 boot rollback, bit 4 independent power confirmation |

Result and reason codes (decimal): 0 OK, 1 busy (poll), 2 invalid argument,
3 wrong state, 4 unauthenticated, 5 offset or conflicting duplicate,
6 no space, 7 signature, 8 target, 9 base, 10 older or equal, 11 invalid
manifest, 12 payload or package hash, 13 image or patch, 14 battery,
15 storage or bootloader. A rejected transport can return just the 32-byte
header with all private fields zero. Always inspect state and reason too.
STATUS can succeed while reporting a failed operation.

## Flow

1. INFO. Check target and, for delta, base. Read STATUS after reconnect.
   BEGIN from idle. Identical BEGIN (total and id) resumes. For a different
   package explicitly CANCEL first. A reset loses staging, a disconnect
   alone does not. The id identifies the transfer, authentication comes
   from the signed manifest and image hashes.
2. Send DATA at have, at most limit minus have, in multiples of 32 except
   for the final bytes. The first window ends at or before 256. Wait for
   each reply. A wholly repeated matching chunk is harmless. Gaps and
   partial overlaps are refused. On timeout read STATUS and resume at have.
   Poll STATUS every 500 ms while busy or limit == have < total.
3. At have == total in receiving, VERIFY. Poll STATUS until ready or
   failed (allow 180 s). CANCEL discards staging. While verification is
   running or APPLY has been accepted it may return busy. Failed transfers
   need CANCEL before starting again.
4. Only on explicit request send APPLY with flags. The reply acknowledges
   scheduling, then the node checks power again and reboots. If still
   connected poll for a refusal (ready with reason). Reconnect, wait for
   boot confirmation as below, then compare INFO SHA256 with manifest
   bytes 16..47. A disconnect alone proves nothing.

## Trial boot and power confirmation (v1 extension)

During trial boot **INFO and STATUS return result 1, state 7**. Display
“Trial boot”, poll every 500 ms and allow 180 s plus reconnect time.
INFO still identifies the trial image. Capacity and capabilities are zero.
All other operations return busy with state 7. Confirmation needs 60 s of
continuous loop and receiver operation, allowing brief transmissions. A
crash or the 180 s deadline resets into rollback. On disconnect reconnect
and query INFO again. Never infer success from the trial hash or resend
APPLY automatically. There is no unsolicited push.

The trial is over once INFO returns result 0. Only then compare its SHA256:
equal to manifest bytes 16..47 means the update is confirmed, the previous
image means it was rolled back. A rollback leaves no reason code, the
node reports idle (state 0) like after any reset.

For a companion **without a battery**, a USB charger or power bank can
supply stable power without being a USB host. An unwired D0 can give
arbitrary readings. Never infer external power from a low or missing
reading. Attempt normal APPLY first. Only if the device reports BATTERY
(result 14 or ready with reason 14) and INFO advertises bit 4, offer a
separate, unchecked confirmation: “I have no battery connected and stable
external power throughout the update.” This skips the voltage checks for
one APPLY only. Do not offer this as a remedy for a low battery. A power
loss during the trial can cause rollback. Send bit 1 only after that
confirmation, for this same verified package. An unsolicited bit 1 is
refused with result 3. Downgrade still requires its own confirmation.
Legacy clients can continue using flags 0 and 1.
