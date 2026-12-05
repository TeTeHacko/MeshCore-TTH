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
# for the bootloader port (idProduct 0044/0045, any name) and only then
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
# Mode by USB idProduct, not by port name: the names differ per bootloader build
# (XIAO_nRF52840_Sense_<sn> on x1, Seeed_XIAO_nRF52840_<sn> on x5) and per app
# (MeshCore Seeed_Studio_XIAO_nRF52840_<sn>, Seeed's factory Arduino sketch
# Arduino_Seeed_XIAO_nRF52840_Sense_<sn>). Seeed's bootloaders are 0x0044 (XIAO)
# and 0x0045 (Sense); anything else carrying the serial is an app.
# The factory Arduino sketch reports a DIFFERENT USB serial than the bootloader
# (x7, 5. 12. 2026: app 74F52F6E..., bootloader and MeshCore C1620B17...), so when
# no bootloader port carries the serial, the single 0044/0045 port present is it.
pid() { udevadm info -q property -n "$1" 2>/dev/null | sed -n 's/^ID_MODEL_ID=//p'; }
ports() { compgen -G "/dev/serial/by-id/*$1*" || true; }
is_bl() {
	case "$1" in *Wio-SX1262*) return 1 ;; esac
	case "$(pid "$1")" in 0044 | 0045) return 0 ;; esac
	return 1
}
# ...the openhop_modem firmware keeps 0044 and is NOT a bootloader
# (port Seeed_XIAO-Wio-SX1262_<sn>, .tth/tools/openhop_observer_config.py).
bl_port() {
	for p in $(ports "$SN"); do is_bl "$p" && {
		echo "$p"
		return 0
	}; done
	local all=() p
	for p in $(ports ""); do is_bl "$p" && all+=("$p"); done
	[ ${#all[@]} -eq 1 ] && {
		echo "${all[0]}"
		return 0
	}
	return 1
}
app_port() {
	for p in $(ports "$SN"); do case "$(pid "$p")" in 0044 | 0045 | "") ;; *)
		echo "$p"
		return 0
		;;
	esac done
	return 1
}

wait_bl() { # $1 = seconds
	for _ in $(seq 1 "$1"); do
		B=$(bl_port || true)
		[ -n "$B" ] && return 0
		sleep 1
	done
	return 1
}
B=""
A=$(app_port || true)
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
	if [ -n "$(app_port)" ]; then
		echo "$BOARD: app back on USB"
		exit 0
	fi
	sleep 2
done
echo "$BOARD: app did not come back on USB" >&2
exit 1
