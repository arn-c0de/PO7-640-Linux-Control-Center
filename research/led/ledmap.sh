#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 arn-c0de <arn-c0de@protonmail.com>
# ledmap - determine the real structure of the LED behaviour block by reading
#          back after every write.
#
# Idea: fields the firmware actually uses keep the written value or get
# clamped to a valid range. Ignored fields fall back to their old value.
# No visual inspection needed.
#
# Historical note: the original version put ZONE after the behaviour u64 and
# therefore reached the false conclusion that method 5 was a stub. The area
# mask actually occupies bytes 0..1 of the u64. Use po7-led.sh for normal work.
#
# Requires:  sudo make -C ../probe load-rw
# Usage:     sudo ./ledmap.sh [zone-hex]      (default: 01)

set -u

D=/sys/kernel/debug/po7probe
ZONE=${1:-01}

# The mask goes straight into a WMI write and into a sed expression, as root.
case $ZONE in
	01|02|04|08|10|20) ;;
	*) echo "ledmap: zone must be one of 01 02 04 08 10 20" >&2; exit 1 ;;
esac
BASE="${ZONE}00010107050500"

[ "$(id -u)" -eq 0 ] || { echo "ledmap: needs root" >&2; exit 1; }
[ -e "$D/call" ] || { echo "ledmap: run  sudo make -C ../probe load-rw  first" >&2; exit 1; }

set_behavior() {
	echo "5 10 ${1}0000" > "$D/call" 2>/dev/null
	sed 's/.*out=//; s/^\[//; s/\]$//' "$D/call"
}

get_behavior() {
	printf '6 8 %s000000000000\n' "$ZONE" > "$D/call" 2>/dev/null
	sed 's/.*out=//; s/^\[//; s/\]$//' "$D/call"
}

get_rgb() {
	printf '8 4 %s000000\n' "$ZONE" > "$D/call" 2>/dev/null
	sed 's/.*out=//; s/^\[//; s/\]$//' "$D/call"
}

hex_at() { printf '%s' "$1" | cut -c$((($2 * 2) + 1))-$((($2 * 2) + 2)); }

replace_byte() {
	printf '%s' "$1" | sed "s/^\(.\{$(($2 * 2))\}\)../\1$3/"
}

echo "Zone 0x$ZONE"
echo "initial state, method 6:  $(get_behavior)"
echo "initial state, method 8:  $(get_rgb)"
echo
echo "Byte  Value Reply(5)                  Read back(6)              Verdict"
echo "----------------------------------------------------------------------------"

for n in 2 3 5 6 7; do
	for v in 00 02 07 0f 40 ff; do
		blk=$(replace_byte "$BASE" "$n" "$v")
		[ "$blk" = "$BASE" ] && continue

		resp=$(set_behavior "$blk")
		back=$(get_behavior)
		got=$(hex_at "$(printf '%s' "$back" | tr -d ' ')" "$n")

		if [ "${resp%% *}" != "00" ]; then
			verdict="rejected"
		elif [ "$got" = "$v" ]; then
			verdict="ACCEPTED"
		else
			verdict="fell back to 0x$got"
		fi

		printf '%4d  0x%s  %-24s  %-24s  %s\n' "$n" "$v" "$resp" "$back" "$verdict"
	done
done

echo
echo "Restoring initial state ..."
set_behavior "$BASE" >/dev/null
echo "  $(get_behavior)"
