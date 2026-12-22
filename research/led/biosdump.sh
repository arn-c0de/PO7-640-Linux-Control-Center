#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 arn-c0de <arn-c0de@protonmail.com>
# biosdump - dump the BIOS settings blobs in full and look for structure.
#
# GetBIOSSettings(0) reports 0x0EA1 = 3745 bytes of payload. If that blob
# carries setting descriptors, readable names may be in there - which would
# point straight at the lighting option.
#
# Read-only. Requires:  sudo make -C ../probe load-rw
# Usage: sudo ./biosdump.sh [tag]

set -u

. "$(dirname "$0")/../lib.sh"
D=$PO7_DEBUGFS

TAG=${1:-snapshot}

[ "${1:-}" = "compare" ] || check_tag "$TAG" biosdump

# compare mode: no hardware access, just diff two earlier snapshots
if [ "${1:-}" = "compare" ]; then
	A=${2:-before}
	B=${3:-after}
	check_tag "$A" biosdump
	check_tag "$B" biosdump
	for f in "bioscfg-$A.bin" "bioscfg-$B.bin"; do
		[ -e "$f" ] || { echo "biosdump: $f missing" >&2; exit 1; }
	done
	echo "=== BIOS options that changed between '$A' and '$B' ==="
	if cmp -s "bioscfg-$A.bin" "bioscfg-$B.bin"; then
		echo "  nothing changed"
		echo
		echo "  Either the setting is not stored here, or the change was"
		echo "  not applied. Did the BIOS actually save on exit?"
	else
		cmp -l "bioscfg-$A.bin" "bioscfg-$B.bin" 2>/dev/null \
			| awk -v a="$A" -v b="$B" \
				'{ printf "  offset %-6d %s=0x%02x  %s=0x%02x\n",
				   $1 - 1, a, strtonum("0" $2),
				   b, strtonum("0" $3) }'
		echo
		echo "  An offset that changed exactly when you toggled the"
		echo "  lighting option is the byte we are after."
	fi
	exit 0
fi
NOPASS="0000000000000000000000000000"

need_probe biosdump call_utility

# grab <file> <method> <len> <hex> <outfile>
grab() {
	echo "$2 $3 $4" > "$D/$1" 2>/dev/null || {
		echo "biosdump: $1 method $2 was rejected - is the probe loaded with allow_write=1 and without led_only=1?" >&2
		exit 1
	}
	# strip the header, keep the hex bytes, turn them into binary
	sed 's/.*out=//' "$D/$1" | tr -d ' \n' | xxd -r -p > "$5"
}

echo "=== UtilityFunction.GetBIOSSettings(0) ==="
grab call_utility 3 16 "${NOPASS}0000" "utility-$TAG.bin"
echo "  $(wc -c < "utility-$TAG.bin") bytes -> utility-$TAG.bin"

echo "=== AcerBiosConfigurationTool.GetBiosOptions ==="
grab call_bioscfg 2 14 "$NOPASS" "bioscfg-$TAG.bin"
echo "  $(wc -c < "bioscfg-$TAG.bin") bytes -> bioscfg-$TAG.bin"

echo "=== AcerBiosConfigurationTool.GetBiosDefaultOptions ==="
grab call_bioscfg 4 14 "$NOPASS" "biosdef-$TAG.bin"
echo "  $(wc -c < "biosdef-$TAG.bin") bytes -> biosdef-$TAG.bin"

echo
echo "=== Readable text in the settings blob ==="
strings -n 4 "utility-$TAG.bin" | head -60
echo "  (total strings: $(strings -n 4 "utility-$TAG.bin" | wc -l))"

echo
echo "=== Anything lighting-related? ==="
strings -n 3 "utility-$TAG.bin" "bioscfg-$TAG.bin" 2>/dev/null \
	| grep -i -E 'led|light|rgb|colou?r|aura|glow|ambient|predator' \
	|| echo "  nothing found by name"

echo
echo "=== Options differing from factory default ==="
if cmp -s "bioscfg-$TAG.bin" "biosdef-$TAG.bin"; then
	echo "  none - every option is at its default"
else
	cmp -l "bioscfg-$TAG.bin" "biosdef-$TAG.bin" 2>/dev/null \
		| awk '{ printf "  offset %-6d current=0x%02x default=0x%02x\n",
			 $1 - 1, strtonum("0" $2), strtonum("0" $3) }' | head -40
fi
