#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Flash a XIAO nRF52840 with a text console (repeater, room server, sensor)
# over USB serial DFU -- no UF2 drive, no mount, no root. Companions too.
#
#   tools/xiao_serial_dfu.sh <firmware.zip> <usb-serial> <board>
#
#   firmware.zip  the DFU package (.pio/build/<env>/firmware.zip, or a release
#                 asset *.zip)
#   usb-serial    the board's USB serial number (matched in /dev/serial/by-id),
#                 or its name/alias in the local config
#   board         its name for serial_cli.py (local config, tools/mctools_config.py)
#
#   NRF=<dir>     directory holding tool-adafruit-nrfutil
#                 (default ~/.platformio/packages)
#   PY=<python>   interpreter (default python3)
#   CLI=<path>    serial_cli.py (default: next to this script)
#
# Sends `dfu serial` on the console; a build without one (companion) gets a
# 1200-baud touch instead when no bootloader shows up within 5 s. Then it WAITS
# for the bootloader port (any name with the serial but the app's) and only then
# runs adafruit-nrfutil on it -- nrfutil started on the app port, or right after
# the touch, fails with "Target is not in DFU mode". A board already in the
# bootloader is flashed as it is. Signed packages (<env>.blsigned.zip) for a
# locked bootloader go the same way. Reports success only when the app is back
# on USB -- check `ver` yourself. Refuses a board whose config
# entry has `refuse` set (e.g. the radio of an observer). Runs on any host that
# has the board on USB and a checkout of this repo -- no PlatformIO project
# build needed there, only the nrfutil package.
set -euo pipefail
case "${1:-}" in -h | --help | "")
	sed -n '3,/^[^#]/{/^#/s/^# \{0,1\}//p}' "$0"
	exit 0
	;;
esac
[ $# -eq 3 ] || {
	echo "usage: $0 <firmware.zip> <usb-serial> <board>" >&2
	exit 2
}
ZIP=$1 SN=$2 BOARD=$3
# a board name/alias of the local config -> its USB serial; a serial passes through
SN="$(python3 "$(dirname "$0")/mctools_config.py" serial "$SN" 2>/dev/null || echo "$SN")"
WHY="$(python3 "$(dirname "$0")/mctools_config.py" get "$SN" refuse 2>/dev/null || true)"
[ -z "$WHY" ] || {
	echo "refused: $WHY" >&2
	exit 1
}
[ -f "$ZIP" ] || {
	echo "$ZIP: no such file" >&2
	exit 1
}
NRF=${NRF:-$HOME/.platformio/packages}
PY=${PY:-python3}
CLI=${CLI:-$(dirname "$(readlink -f "$0")")/serial_cli.py}
port() { compgen -G "/dev/serial/by-id/*$1$SN*" | head -1; }
# The bootloader port is whatever carries the serial number but is not the app's
# name: upstream xiao_nrf52840_ble_sense says XIAO_nRF52840_Sense_<sn> (x1),
# xiao_nrf52840_ble Seeed_XIAO_nRF52840_<sn> (x5) -- match by exclusion.
bl_port() { compgen -G "/dev/serial/by-id/*$SN*" | grep -v "Seeed_Studio_XIAO_nRF52840_" | head -1; }

wait_bl() { # $1 = seconds
	for _ in $(seq 1 "$1"); do
		B=$(bl_port || true)
		[ -n "$B" ] && return 0
		sleep 1
	done
	return 1
}
B=""
A=$(port Seeed_Studio_XIAO_nRF52840_ || true)
if [ -n "$A" ]; then
	timeout 20 "$PY" "$CLI" "$BOARD" "dfu serial" >/dev/null 2>&1 || true
	if ! wait_bl 5 && [ -e "$A" ]; then
		# no console (companion): 1200-baud touch = serial DFU mode
		echo "$BOARD: no console answer, 1200-baud touch"
		stty -F "$A" 1200 2>/dev/null || true
	fi
fi
for _ in $(seq 1 25); do
	B=$(bl_port || true)
	[ -n "$B" ] && break
	sleep 1
done
[ -n "$B" ] || {
	echo "$BOARD: bootloader port did not appear" >&2
	exit 1
}
PYTHONPATH="$NRF/tool-adafruit-nrfutil/site-packages" timeout 120 "$PY" \
	"$NRF/tool-adafruit-nrfutil/adafruit-nrfutil.py" dfu serial -pkg "$ZIP" \
	-p "$B" -b 115200 --singlebank 2>&1 | tail -1
for _ in $(seq 1 30); do
	if [ -n "$(port Seeed_Studio_XIAO_nRF52840_)" ]; then
		echo "$BOARD: app back on USB"
		exit 0
	fi
	sleep 2
done
echo "$BOARD: app did not come back on USB" >&2
exit 1
