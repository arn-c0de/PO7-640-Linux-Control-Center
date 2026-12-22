#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 arn-c0de <arn-c0de@protonmail.com>
#
# Stage a complete installation into DESTDIR, for distribution packages.
# Used by packaging/debian/build-deb.sh and packaging/arch/PKGBUILD.
#
#   packaging/stage.sh <destdir>
#
# Installs the DKMS sources of both kernel modules, po7ctl, the Qt GUI with
# its systemd units, and the configuration that loads the modules at boot.
# Nothing is registered with DKMS here; the package does that on the target.
set -eu

dest=${1:?usage: stage.sh <destdir>}
mkdir -p "$dest"
dest=$(cd "$dest" && pwd)
root=$(cd "$(dirname "$0")/.." && pwd)
build=${BUILD_DIR:-"$root/packaging/build"}
doc="$dest/usr/share/doc/po7-640-control-center"

cd "$root"

# Kernel module sources for DKMS, po7ctl, modules-load.d entry.
make tools
make install DESTDIR="$dest" PREFIX=/usr

# WMI probe in its restricted LED-only mode, which the GUI needs for the
# lighting. Same configuration as 'make -C research/probe install-rw'.
probe_ver=$(sed -n 's/^PACKAGE_VERSION="\(.*\)"/\1/p' research/probe/dkms.conf)
install -d "$dest/usr/src/po7probe-$probe_ver"
install -m644 research/probe/po7probe.c research/probe/Makefile research/probe/dkms.conf \
	"$dest/usr/src/po7probe-$probe_ver/"
install -d "$dest/etc/modprobe.d" "$dest/etc/modules-load.d"
printf '%s\n' 'options po7probe sweep=0 allow_write=1 led_only=1' > "$dest/etc/modprobe.d/po7probe.conf"
printf '%s\n' po7probe > "$dest/etc/modules-load.d/po7probe.conf"

# GUI, launcher, desktop entry and systemd units.
cmake -S gui -B "$build" -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr \
	-DBUILD_TESTING=OFF
cmake --build "$build"
DESTDIR="$dest" cmake --install "$build"

install -Dm644 README.md SECURITY.md SECURE_BOOT.md CHANGELOG.md -t "$doc"
