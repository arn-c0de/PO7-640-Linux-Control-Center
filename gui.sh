#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 arn-c0de <arn-c0de@protonmail.com>
# Start the PO7-640 Linux Control Center straight from the source tree.
#
# Builds the GUI on first run, then starts it with the privileges it needs:
# the LED path writes to /sys/kernel/debug/po7probe/call, the fan path to the
# hwmon PWM attributes, and both are root-only.
#
#   ./gui.sh                 build if needed, then start
#   ./gui.sh --load-probe    also load the WMI probe with its write gate
#   ./gui.sh --rebuild       force a fresh build first
#
# Nothing here is installed system-wide; use 'sudo make install-gui' for that.

set -eu

cd "$(dirname "$0")"
ROOT=$(pwd)
BIN=$ROOT/gui/build/po7cc

LOAD_PROBE=0
REBUILD=0
for arg in "$@"; do
	case $arg in
		--load-probe) LOAD_PROBE=1 ;;
		--rebuild)    REBUILD=1 ;;
		-h|--help)    sed -n '2,12p' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
		*)            echo "gui.sh: unknown option '$arg'" >&2; exit 1 ;;
	esac
done

if [ "$REBUILD" -eq 1 ] || [ ! -x "$BIN" ]; then
	command -v cmake >/dev/null 2>&1 ||
		{ echo "gui.sh: cmake is missing (apt install cmake qt6-base-dev)" >&2; exit 1; }

	echo "Building the GUI ..."
	cmake -S gui -B gui/build -DCMAKE_BUILD_TYPE=Release >/dev/null
	cmake --build gui/build -j"$(nproc 2>/dev/null || echo 2)"
fi

# The probe carries a deliberately separate write gate, so loading it stays an
# explicit request rather than a side effect of starting the GUI.
if [ "$LOAD_PROBE" -eq 1 ]; then
	echo "Loading the WMI probe with write access ..."
	sudo make -C research/probe load-rw
elif [ ! -e /sys/kernel/debug/po7probe/call ]; then
	echo "Note: the WMI probe is not loaded, so lighting stays read-only."
	echo "      Start with './gui.sh --load-probe' to enable LED control."
fi

# This hands a binary from a user checkout to root - the same trust as
# 'sudo make', and fine for the owner. It stops being fine once someone else
# can write the binary or a directory on the way to it, because then they
# choose what runs as root. World-writable is refused outright; group-writable
# only warns, since a user-private group is the normal case on most distros.
WARNED_GROUP=0

check_writable() {
	mode=$(stat -c '%a' "$1" 2>/dev/null) || return 0
	# Leading zero makes it octal; 8#nnn is a bash extension dash rejects.
	mode=$((0$mode))

	# bit 1 = writable by others, bit 4 = writable by the group
	if [ $((mode & 2)) -ne 0 ]; then
		echo "gui.sh: $1 is world-writable - anyone on this machine" >&2
		echo "        could decide what runs as root. Refusing." >&2
		echo "        Fix with: chmod o-w '$1'" >&2
		exit 1
	fi

	if [ $((mode & 16)) -ne 0 ] && [ "$WARNED_GROUP" -eq 0 ]; then
		WARNED_GROUP=1
		echo "gui.sh: note - the checkout is group-writable ($(stat -c '%G' "$1"))." >&2
		echo "        Fine if that group is only you, otherwise chmod g-w it." >&2
	fi
}

for path in "$BIN" "$ROOT/gui/build" "$ROOT/gui" "$ROOT"; do
	check_writable "$path"
done

if [ "$(id -u)" -eq 0 ]; then
	exec "$BIN"
fi

command -v pkexec >/dev/null 2>&1 ||
	{ echo "gui.sh: pkexec is missing; run 'sudo $BIN' instead" >&2; exit 1; }

# pkexec scrubs the environment, so the graphical session has to be handed
# over explicitly. Only variables that are really set are passed on: an empty
# WAYLAND_DISPLAY still counts as set for Qt, which then opens a Wayland
# connection that cannot work instead of falling back to X11. XDG_RUNTIME_DIR
# matters just as much - without it Qt falls back to /tmp/runtime-root and the
# Wayland socket, which lives in the runtime directory, is out of reach.
if [ -z "${XAUTHORITY:-}" ] && [ -f "$HOME/.Xauthority" ]; then
	XAUTHORITY=$HOME/.Xauthority
fi

set -- "$BIN"
for var in DISPLAY WAYLAND_DISPLAY XAUTHORITY XDG_RUNTIME_DIR \
	XDG_SESSION_TYPE XDG_CURRENT_DESKTOP QT_QPA_PLATFORM \
	QT_QPA_PLATFORMTHEME
do
	eval "value=\${$var:-}"
	if [ -n "$value" ]; then
		set -- "$@" --session-env "$var=$value"
	fi
done

# pkexec runs the binary itself, not 'env': the program checks each variable
# it is handed, and polkit authorises this one program rather than a generic
# tool that would set anything for anyone.
exec pkexec "$@"
