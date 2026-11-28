#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 arn-c0de <arn-c0de@protonmail.com>
set -euo pipefail

TOOL=${1:-./po7-led.sh}

expect() {
	local expected=$1
	shift
	local actual
	actual=$($TOOL --dry-run "$@")
	[[ $actual == "$expected" ]] || {
		printf 'FAIL: %s\nexpected: %s\nactual:   %s\n' "$*" "$expected" "$actual" >&2
		exit 1
	}
}

expect '5 10 01000001070505000000' off 0
expect '5 10 20000000070000000000' off 5
expect $'5 10 01000101070505000000\n7 8 010000aec7000000' on 0
expect '7 8 04001234ab000000' color 1234ab 2
expect '5 10 08000103070908070000' effect 3 3 9 8 7
expect '5 10 01000107070605000000' effect 7 0 6 5 9
expect '5 10 0100010f070000080000' effect 15 0 6 7 8
expect '5 10 02000113070505010000' effect 19 1
expect '5 10 01000104070000000000' effect 4 0

if $TOOL --dry-run effect 4 1 >/dev/null 2>&1; then
	printf 'FAIL: effect 4 was accepted for unsupported area 1\n' >&2
	exit 1
fi

# A rejected area has to fail the process, not just print to stderr.
for bad in 9 abc; do
	for command in "off $bad" "on $bad" "status $bad" "color ff0000 $bad" \
		       "effect 0 $bad"; do
		if $TOOL --dry-run $command >/dev/null 2>&1; then
			printf 'FAIL: "%s" was accepted\n' "$command" >&2
			exit 1
		fi
	done
done

printf 'All po7-led packing tests passed.\n'
