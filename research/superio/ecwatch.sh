#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 arn-c0de <arn-c0de@protonmail.com>
# ecwatch - look for EC registers that change in step with the LED animation.
#
# The lighting demonstrably does not run through Acer's WMI: method 5 is a
# stub, and colours set through method 7 are overwritten within fractions of
# a second. If the animation instead hangs off the ITE chip, its state has to
# show up here.
#
# Read-only. Usage: sudo ./ecwatch.sh [samples] [gap_ms]

set -u
cd "$(dirname "$0")" || exit 1

N=${1:-30}
GAP_MS=${2:-200}

# Both end up in arithmetic, and GAP_MS used to be pasted into an awk program:
# as root, "1; system(...)" there would have run a command.
case $N in "" | *[!0-9]* | 0*) echo "ecwatch: samples must be a positive whole number" >&2; exit 1 ;; esac
case $GAP_MS in "" | *[!0-9]*) echo "ecwatch: gap_ms must be a whole number" >&2; exit 1 ;; esac
[ "$N" -le 10000 ] || { echo "ecwatch: at most 10000 samples" >&2; exit 1; }

GAP=$(awk -v ms="$GAP_MS" 'BEGIN { printf "%.3f", ms / 1000 }')

[ "$(id -u)" -eq 0 ] || { echo "ecwatch: needs root" >&2; exit 1; }
[ -x ./ecdump ] || { echo "ecwatch: ecdump missing, run make first" >&2; exit 1; }

D=$(mktemp -d) || exit 1
trap 'rm -rf "$D"' EXIT

echo "Taking $N samples ${GAP_MS} ms apart ..."
for i in $(seq "$N"); do
	./ecdump -r > "$D/s$i.txt" || exit 1
	sleep "$GAP"
done

echo
echo "Registers that changed during the recording:"
echo
printf '%-6s %-8s %s\n' "Reg" "values" "trace"
echo "---------------------------------------------------------------"

# Hide the known fan and temperature registers, which move anyway.
KNOWN="0d 0e 0f 18 19 1a 29 2a 2b 2c 63 6b 73 7b 80 81 20 21 22 23 24 25 26 27 28 2d 2e"

for reg in $(printf '%02x\n' $(seq 0 255)); do
	case " $KNOWN " in *" $reg "*) continue;; esac

	series=$(for i in $(seq "$N"); do
			awk -v r="$reg" '$1 == r { print $2 }' "$D/s$i.txt"
		 done | tr '\n' ' ')

	uniq_count=$(printf '%s\n' $series | sort -u | wc -l)
	[ "$uniq_count" -lt 2 ] && continue

	printf '0x%-4s %-8s %s\n' "$reg" "$uniq_count" "$(printf '%s' "$series" | cut -c1-60)"
done

echo
echo "A register cycling through many distinct values is a candidate for the"
echo "animation state."
