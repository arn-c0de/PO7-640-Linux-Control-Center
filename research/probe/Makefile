# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 arn-c0de <arn-c0de@protonmail.com>
MODULE      := po7probe
EXTRA_CLEAN := *.log
include ../../mk/kmod.mk

# Name and version come from the DKMS recipe, so the two cannot drift apart.
DKMS_NAME := $(shell sed -n 's/^PACKAGE_NAME="\(.*\)"/\1/p' dkms.conf)
DKMS_VER  := $(shell sed -n 's/^PACKAGE_VERSION="\(.*\)"/\1/p' dkms.conf)
DKMS_ID   := $(DKMS_NAME)/$(DKMS_VER)
DKMS_SRC  := /usr/src/$(DKMS_NAME)-$(DKMS_VER)

# One-shot read sweep: load, log, unload again.
run: all
	-rmmod po7probe 2>/dev/null
	dmesg -C
	insmod ./po7probe.ko sweep=1
	dmesg | grep po7probe | tee sweep.log
	rmmod po7probe
	@echo "--> result in sweep.log"

# Load the module and keep it loaded for interactive debugfs calls.
# Then:  echo "4 4 01000000" > /sys/kernel/debug/po7probe/call
#         cat /sys/kernel/debug/po7probe/call
load: all
	-rmmod po7probe 2>/dev/null
	insmod ./po7probe.ko sweep=0
	@echo "--> /sys/kernel/debug/po7probe/call ready (read methods only)"

# Like load, but with write methods enabled. Deliberately a separate target.
load-rw: all
	-rmmod po7probe 2>/dev/null
	insmod ./po7probe.ko sweep=0 allow_write=1
	@echo "--> WRITE ACCESS ENABLED on /sys/kernel/debug/po7probe/call"

# Install once; DKMS rebuilds the probe after kernel updates. The module
# loader applies the same parameters as load-rw at every boot, restricted to
# the LED calls the GUI needs.
#
# With DESTDIR set this stages for a package (packaging/stage.sh): the files
# are put in place and nothing is registered, the package does that on the
# target machine.
install-rw:
	@[ -n "$(DESTDIR)" ] || command -v dkms >/dev/null || { \
		echo "dkms is missing: sudo apt install dkms"; exit 1; }
	@[ -n "$(DESTDIR)" ] || ! dkms status -m $(DKMS_NAME) -v $(DKMS_VER) | grep -q . || \
		dkms remove $(DKMS_ID) --all
	install -d "$(DESTDIR)$(DKMS_SRC)"
	install -m644 po7probe.c Kbuild dkms.conf "$(DESTDIR)$(DKMS_SRC)/"
	install -d "$(DESTDIR)/etc/modprobe.d" "$(DESTDIR)/etc/modules-load.d"
	printf '%s\n' 'options po7probe sweep=0 allow_write=1 led_only=1' > "$(DESTDIR)/etc/modprobe.d/po7probe.conf"
	printf '%s\n' po7probe > "$(DESTDIR)/etc/modules-load.d/po7probe.conf"
	@[ -n "$(DESTDIR)" ] || { set -e; \
		dkms add $(DKMS_ID); \
		dkms install $(DKMS_ID) -k "$(shell uname -r)"; \
		echo "--> po7probe will load with write access at every boot"; }

uninstall-rw:
	rm -f /etc/modules-load.d/po7probe.conf /etc/modprobe.d/po7probe.conf
	@if command -v dkms >/dev/null && dkms status -m $(DKMS_NAME) -v $(DKMS_VER) | grep -q .; then \
		dkms remove $(DKMS_ID) --all; \
	fi
	rm -rf "$(DKMS_SRC)"

.PHONY: run load load-rw install-rw uninstall-rw
