#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 arn-c0de <arn-c0de@protonmail.com>
# Checks shared by the exploration scripts under research/. Sourced, not run:
#
#   . "$(dirname "$0")/../lib.sh"
#
# led/po7-led.sh does not use it on purpose: it is the one script meant for
# everyday use and stays a single file that can be copied anywhere.

# Where po7probe puts its files, one per WMI interface it bound to.
PO7_DEBUGFS=/sys/kernel/debug/po7probe

need_root() {   # need_root <tool>
	[ "$(id -u)" -eq 0 ] || { echo "$1: needs root" >&2; exit 1; }
}

# Stops unless run as root with the given probe file present.
need_probe() {   # need_probe <tool> [file, default: call]
	need_root "$1"
	[ -e "$PO7_DEBUGFS/${2:-call}" ] || {
		echo "$1: $PO7_DEBUGFS/${2:-call} is missing, run  sudo make -C ../probe load-rw  first" >&2
		exit 1
	}
}

# These values end up in arithmetic, in sleep and in awk programs, as root:
# "1; system(...)" in such a place would run a command. Digits only; with
# "positive" also no zero and no leading zero.
need_number() {   # need_number <tool> <what> <value> [positive]
	case ${4:-}:$3 in
		*:"" | *:*[!0-9]* | positive:0*)
			echo "$1: $2 must be a ${4:+positive }whole number" >&2
			exit 1 ;;
	esac
}

# Tags end up in output file names, and these scripts run as root. Anything
# that could climb out of the working directory or reach the shell is refused
# rather than sanitised, so the name in the message is the name on disk.
check_tag() {   # check_tag <tag> <tool>
	case $1 in
		"" | *[!A-Za-z0-9._-]* | -* | .*)
			echo "$2: tag '$1' must be non-empty and match [A-Za-z0-9._-], not starting with '-' or '.'" >&2
			exit 1 ;;
	esac
}
