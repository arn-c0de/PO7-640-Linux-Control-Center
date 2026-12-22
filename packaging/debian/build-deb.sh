#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 arn-c0de <arn-c0de@protonmail.com>
#
# Build a .deb for Debian and Ubuntu (amd64).
#
#   packaging/debian/build-deb.sh [outdir]
#
# Needs: build-essential cmake qt6-base-dev dkms dpkg-dev
set -eu

root=$(cd "$(dirname "$0")/../.." && pwd)
out=${1:-"$root/packaging/out"}
name=po7-640-control-center
ver=$(sed -n 's/^PACKAGE_VERSION="\(.*\)"/\1/p' "$root/kernel/dkms.conf")
probe_ver=$(sed -n 's/^PACKAGE_VERSION="\(.*\)"/\1/p' "$root/research/probe/dkms.conf")
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
pkg="$work/pkg"

BUILD_DIR="$work/build" "$root/packaging/stage.sh" "$pkg"
install -Dm644 "$root/LICENSE" "$pkg/usr/share/doc/$name/copyright"

# Library dependencies of the binaries, worked out by dpkg-shlibdeps.
mkdir -p "$work/debian"
printf 'Source: %s\n\nPackage: %s\nArchitecture: amd64\n' "$name" "$name" > "$work/debian/control"
shlibs=$(cd "$work" && dpkg-shlibdeps -O pkg/usr/bin/po7cc pkg/usr/bin/po7ctl 2>/dev/null \
	| sed -n 's/^shlibs:Depends=//p')

mkdir -p "$pkg/DEBIAN"
cat > "$pkg/DEBIAN/control" <<CONTROL
Package: $name
Version: $ver
Architecture: amd64
Maintainer: arn-c0de <arn-c0de@protonmail.com>
Depends: dkms, pkexec | policykit-1, $shlibs
Recommends: linux-headers-generic | linux-headers-amd64, lm-sensors
Section: kernel
Priority: optional
Homepage: https://github.com/arn-c0de/PO7-640-Linux-Control-Center
Description: Fan, temperature and RGB/LED control for the Acer Predator Orion PO7-640
 hwmon kernel module (DKMS) for the ITE IT8637E Super I/O, the po7ctl
 command-line tool and the po7cc Qt 6 interface for fans and the six
 chassis lighting zones. The modules refuse to load on any other board.
 Experimental: tested on one machine.
CONTROL

cat > "$pkg/DEBIAN/conffiles" <<CONFFILES
/etc/modules-load.d/predator-orion.conf
/etc/modules-load.d/po7probe.conf
/etc/modprobe.d/po7probe.conf
CONFFILES

cat > "$pkg/DEBIAN/postinst" <<POSTINST
#!/bin/sh
set -e
if [ "\$1" = configure ]; then
	for m in predator-orion/$ver po7probe/$probe_ver; do
		dkms status -m "\${m%/*}" -v "\${m#*/}" | grep -q . || dkms add -m "\${m%/*}" -v "\${m#*/}"
		for b in /lib/modules/*/build; do
			[ -d "\$b" ] || continue
			kv=\${b%/build}; kv=\${kv##*/}
			dkms install -m "\${m%/*}" -v "\${m#*/}" -k "\$kv" || echo "  \$m: build for \$kv failed, skipped"
		done
	done
	command -v systemctl >/dev/null && systemctl daemon-reload || true
	echo "Load now: sudo modprobe predator_orion && sudo modprobe po7probe"
	echo "With Secure Boot on, read /usr/share/doc/$name/SECURE_BOOT.md"
fi
exit 0
POSTINST

cat > "$pkg/DEBIAN/prerm" <<PRERM
#!/bin/sh
set -e
# Enabled units would otherwise stay behind as dangling symlinks.
if [ "\$1" = remove ] && command -v systemctl >/dev/null; then
	systemctl disable po7cc-restore.service po7cc-led-off.service 2>/dev/null || true
fi
if [ "\$1" = remove ] || [ "\$1" = upgrade ]; then
	modprobe -r po7probe 2>/dev/null || true
	modprobe -r predator_orion 2>/dev/null || true
	dkms remove -m po7probe -v $probe_ver --all 2>/dev/null || true
	dkms remove -m predator-orion -v $ver --all 2>/dev/null || true
fi
exit 0
PRERM
chmod 755 "$pkg/DEBIAN/postinst" "$pkg/DEBIAN/prerm"

mkdir -p "$out"
dpkg-deb --root-owner-group --build "$pkg" "$out/${name}_${ver}_amd64.deb"
