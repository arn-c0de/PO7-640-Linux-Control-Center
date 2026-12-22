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
# lighting: DKMS sources and the configuration that loads it at boot.
make -C research/probe install-rw DESTDIR="$dest"

# GUI, launcher, desktop entry and systemd units.
cmake -S gui -B "$build" -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr \
	-DBUILD_TESTING=OFF
cmake --build "$build"
DESTDIR="$dest" cmake --install "$build"

install -Dm644 README.md SECURITY.md SECURE_BOOT.md CHANGELOG.md -t "$doc"
