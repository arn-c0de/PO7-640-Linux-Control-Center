#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 arn-c0de <arn-c0de@protonmail.com>
# Hardware-free test of po7ctl's group handling and argument checks.
#
# Builds a copy that keeps its configuration in a temporary directory, so it
# needs neither root nor the kernel module.
set -eu

cd "$(dirname "$0")"
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

${CC:-cc} -std=c11 -D_POSIX_C_SOURCE=200809L -Wall -Wextra -Werror \
	-DCONFIG_DIR="\"$work/etc\"" -o "$work/po7ctl" po7ctl.c
P=$work/po7ctl
conf=$work/etc/groups.conf

fail() { echo "FAIL: $*" >&2; exit 1; }
accept() { "$P" "$@" >/dev/null 2>&1 || fail "'$*' was rejected"; }
reject() { ! "$P" "$@" >/dev/null 2>&1 || fail "'$*' was accepted"; }

accept group add fan front 2,3
accept group add led front 1,6
accept group add fan rear-1 4
[ "$(grep -c . "$conf")" -eq 4 ] || fail "expected three groups in $conf"
[ ! -e "$conf.tmp" ] || fail "temporary file left behind"

reject group add fan "two words" 1
reject group add fan @front 1
reject group add fan x ,
reject group add fan x 5
reject group add led x 7
reject group add fan x 1,2,3,4,1,2,3,4,1,2,3,4,1,2,3,4,1
reject group add fan x 2junk
reject group rm nosuch
reject bogus

# A rejected add must leave the file as it was.
[ "$(grep -c . "$conf")" -eq 4 ] || fail "rejected add changed $conf"

# rm takes no type and removes the name from both.
accept group rm front
[ "$("$P" group list)" = "rear-1       fan  4" ] || fail "unexpected list after rm"

# Malformed lines are skipped one by one, valid ones around them survive.
{
	echo "fan bad/name 1"
	printf 'fan %0300d 1\n' 0
	echo "led z 7"
	echo "fan good 1,2"
} >> "$conf"
[ "$("$P" group list 2>/dev/null | wc -l)" -eq 2 ] || fail "malformed lines not skipped"

echo "All po7ctl tests passed."
