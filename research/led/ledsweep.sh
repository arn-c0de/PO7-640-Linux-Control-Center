#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 arn-c0de <arn-c0de@protonmail.com>
# ledsweep - map the LED interface of Acer's gaming WMI.
#
# Established (confirmed on hardware):
#   method 5  SetGamingLedBehavior(u64 struct, u16 reserved)
#             struct[0:2] = zone mask, then status/effect/speed/duration/type
#   method 7  SetGamingRgbSetting(u64)
#             [0]=zone mask  [1]=0  [2]=red  [3]=green  [4]=blue
#
# Requires:  sudo make -C ../probe load-rw
#
# Usage:
#   sudo ./ledsweep.sh pattern     step through patterns 1..8 on zone 1
#   sudo ./ledsweep.sh color       red/green/blue individually on zone 1
#   sudo ./ledsweep.sh zones       colour each zone in turn
#   sudo ./ledsweep.sh restore     restore the initial state
#
# PAUSE=<seconds> sets how long each step is shown (default 5).

set -u

CALL=/sys/kernel/debug/po7probe/call
PAUSE=${PAUSE:-5}

case $PAUSE in
	"" | *[!0-9]*) echo "ledsweep: PAUSE must be a whole number of seconds" >&2; exit 1 ;;
esac

TOOL="$(dirname "$0")/po7-led.sh"

[ "$(id -u)" -eq 0 ] || { echo "ledsweep: needs root" >&2; exit 1; }
[ -e "$CALL" ] || { echo "ledsweep: run  sudo make -C ../probe load-rw  first" >&2; exit 1; }

call() {
	echo "$1" > "$CALL" 2>/dev/null
	printf '    -> %s' "$(cat "$CALL")"
}

behavior() { # behavior <effect-decimal> <zone-index> [speed] [duration] [type]
	"$TOOL" effect "$1" "$2" "${3:-5}" "${4:-5}" "${5:-0}"
}
rgb()      { call "7 8 ${1}00${2}${3}${4}000000"; }

restore() {
	echo "Restoring initial state ..."
	"$TOOL" on
}

case "${1:-}" in
pattern)
	echo "Patterns 1 to 8 on zone 1, ${PAUSE}s each."
	echo "Note especially whether any pattern makes the colour STAND STILL."
	echo
	for m in 0 1 2 3 6 7 8 9 10 11 12 13 14 15 17 18 19 20; do
		printf '  pattern %s' "$m"
		behavior "$m" 0
		echo
		sleep "$PAUSE"
	done
	restore
	;;

color)
	echo "Colour channels individually on zone 1, ${PAUSE}s each."
	echo "Expected: red, green, blue."
	echo
	printf '  red   '; rgb 01 ff 00 00; echo; sleep "$PAUSE"
	printf '  green '; rgb 01 00 ff 00; echo; sleep "$PAUSE"
	printf '  blue  '; rgb 01 00 00 ff; echo; sleep "$PAUSE"
	printf '  white '; rgb 01 ff ff ff; echo; sleep "$PAUSE"
	printf '  back to red '; rgb 01 ff 00 00; echo
	;;

zones)
	echo "Each zone blue in turn, all others red, ${PAUSE}s each."
	echo "Note WHICH part of the case turns blue."
	echo
	for z in 01 02 04 08 10 20; do
		for other in 01 02 04 08 10 20; do
			[ "$other" = "$z" ] || rgb "$other" ff 00 00 >/dev/null
		done
		printf '  zone 0x%s' "$z"
		rgb "$z" 00 00 ff
		echo
		sleep "$PAUSE"
	done
	for z in 01 02 04 08 10 20; do rgb "$z" ff 00 00 >/dev/null; done
	echo "  all back to red"
	;;

restore)
	restore
	;;

*)
	sed -n '4,21p' "$0"
	exit 1
	;;
esac
