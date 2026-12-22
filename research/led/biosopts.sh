#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 arn-c0de <arn-c0de@protonmail.com>
# biosopts - read the BIOS settings blobs through Acer's WMI.
#
# These three interfaces were declared in the firmware BMOF but never called
# during the first analysis pass. If the lighting mode is a BIOS setting -
# the obvious design for a desktop - it lives in one of these blobs.
#
#   AcerBiosConfigurationTool.GetBiosOptions   -> uint8 Data[2048]
#   UtilityFunction.GetBIOSSettings            -> uint8 Data[32768]
#   BIOSSetting.GetVersionInfo                 -> uint32
#
# Password arguments are sent as length 0 followed by twelve zero bytes,
# which is what an unprotected BIOS expects.
#
# Read-only. Requires:  sudo make -C ../probe load-rw
# Usage: sudo ./biosopts.sh [tag]
#        The tag names the output file, e.g. "before" and "after".

set -u

. "$(dirname "$0")/../lib.sh"
D=$PO7_DEBUGFS

TAG=${1:-snapshot}

check_tag "$TAG" biosopts

need_probe biosopts

for f in call_bioscfg call_utility call_biosset; do
	[ -e "$D/$f" ] || echo "biosopts: $f missing - that interface did not bind" >&2
done

call() {   # call <file> <method> <len> <hex>
	if ! echo "$2 $3 $4" > "$D/$1" 2>/dev/null; then
		echo "  (rejected)"
		return 1
	fi
	cat "$D/$1"
}

# 2 bytes password length + 12 bytes password, all zero.
NOPASS="0000000000000000000000000000"

echo "=== BIOSSetting.GetVersionInfo (method 15) ==="
call call_biosset 15 4 00000000

echo
echo "=== AcerBiosConfigurationTool.GetBiosOptions (method 2) ==="
call call_bioscfg 2 14 "$NOPASS" > "bioscfg-$TAG.txt"
head -c 300 "bioscfg-$TAG.txt"; echo " ..."
echo "  full output: bioscfg-$TAG.txt ($(wc -c < "bioscfg-$TAG.txt") bytes)"

echo
echo "=== AcerBiosConfigurationTool.GetBiosDefaultOptions (method 4) ==="
call call_bioscfg 4 14 "$NOPASS" > "biosdef-$TAG.txt"
head -c 300 "biosdef-$TAG.txt"; echo " ..."

echo
echo "=== UtilityFunction.GetBIOSSettings (method 3), index 0..3 ==="
for i in 0 1 2 3; do
	idx=$(printf '%02x00' "$i")
	printf '  index %d: ' "$i"
	call call_utility 3 16 "${NOPASS}${idx}" | head -c 200
	echo
done

echo
echo "Next step: change the lighting option in BIOS setup, run this again"
echo "with a different tag, then compare:"
echo "  diff <(fold -w2 bioscfg-before.txt) <(fold -w2 bioscfg-after.txt)"
