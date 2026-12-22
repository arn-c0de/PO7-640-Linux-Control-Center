#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 arn-c0de <arn-c0de@protonmail.com>
# wmbe - exercise the only method WMBE implements according to the DSDT.
#
# Method (WMBE, 3, Serialized) knows case 0x13 (= 19) and nothing else:
#     WCMD = Arg1 + 0x50   ->  0x63
#     BUF4 = WBUF          ->  four bytes returned
# Everything else falls into the default branch and returns an integer.
#
# The method is absent from the BMOF, so its signature is unknown.
# This walks a range of input lengths and indices to find out.
#
# Requires:  sudo make load-rw
set -u

. "$(dirname "$0")/../lib.sh"

D=$PO7_DEBUGFS/call_wmbe
need_probe wmbe call_wmbe

try() {   # try <laenge> <hex>
	printf '  len=%-2s in=%-18s ' "$1" "$2"
	if echo "19 $1 $2" > "$D" 2>/dev/null; then
		sed 's/^wmbe //' "$D"
	else
		echo "(no buffer returned)"
	fi
}

echo "=== method 19, input length 4, index 0..15 ==="
for i in $(seq 0 15); do
	try 4 "$(printf '%02x000000' "$i")"
done

echo
echo "=== method 19, input length 8, index 0..7 ==="
for i in $(seq 0 7); do
	try 8 "$(printf '%02x00000000000000' "$i")"
done

echo
echo "=== method 19, further lengths at index 0 ==="
try 1 00
try 2 0000
try 16 00000000000000000000000000000000
