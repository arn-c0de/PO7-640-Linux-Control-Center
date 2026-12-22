#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 arn-c0de <arn-c0de@protonmail.com>
# fanhunt - locate the fan and temperature registers of the IT8637E by
# comparing the EC at idle against full load.
#
# Approach:
#   1. Several idle samples, so registers that move on their own (voltages,
#      counters) can be recognised as noise.
#   2. Full load on all cores, so the fans spin up.
#   3. A sample under load.
#   4. Report only registers that change under load and were quiet at idle.
#
# Note: tachometers jitter naturally, so they tend to land in the noise set.
# The unfiltered diff at the end shows them anyway.
#
# Read-only. Usage: sudo ./fanhunt.sh

set -u
cd "$(dirname "$0")" || exit 1

if [ "$(id -u)" -ne 0 ]; then
	echo "fanhunt: needs root" >&2
	exit 1
fi

LOAD_SECONDS=${LOAD_SECONDS:-90}
case $LOAD_SECONDS in
	"" | *[!0-9]* | 0*)
		echo "fanhunt: LOAD_SECONDS must be a positive whole number" >&2
		exit 1 ;;
esac
[ -x ./ecdump ] || { echo "fanhunt: ecdump missing, run make first" >&2; exit 1; }
D=$(mktemp -d) || exit 1
trap 'rm -rf "$D"; jobs -p | xargs -r kill 2>/dev/null' EXIT

echo "== idle samples (3x, 3s apart) =="
for i in 1 2 3; do
	./ecdump -r > "$D/idle$i.txt" || exit 1
	echo "  sample $i"
	[ $i -lt 3 ] && sleep 3
done

join "$D/idle1.txt" "$D/idle2.txt" | join - "$D/idle3.txt" \
	| awk '$2 != $3 || $3 != $4 { print $1 }' | sort > "$D/noisy.txt"
echo "  moving on their own: $(wc -l < "$D/noisy.txt") registers"

echo
echo "== full load on $(nproc) cores for ${LOAD_SECONDS}s =="
for _ in $(seq "$(nproc)"); do
	timeout "$LOAD_SECONDS" sha1sum /dev/zero >/dev/null 2>&1 &
done

for t in $(seq 10 10 "$LOAD_SECONDS"); do
	sleep 10
	printf "  %ss" "$t"
done
echo

./ecdump -r > "$D/load.txt" || exit 1
wait 2>/dev/null

echo
echo "== registers reacting to load =="
printf "%-6s %-9s %-9s %s\n" "Reg" "idle" "load" "delta"
join "$D/idle3.txt" "$D/load.txt" \
	| awk 'NR==FNR { noisy[$1]; next }
	       {
		 if ($1 in noisy) next
		 if ($2 == $3) next
		 a = strtonum("0x" $2); b = strtonum("0x" $3)
		 printf "0x%-4s 0x%-7s 0x%-7s %+d\n", $1, $2, $3, b - a
	       }' "$D/noisy.txt" -

echo
echo "== all changes including noise =="
diff "$D/idle3.txt" "$D/load.txt" | grep '^[<>]' | head -40

cp "$D/idle3.txt" idle.txt
cp "$D/load.txt" load.txt
echo
echo "raw data saved: idle.txt / load.txt"
