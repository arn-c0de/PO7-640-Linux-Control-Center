# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 arn-c0de <arn-c0de@protonmail.com>
# PO7-640 Linux Control Center - fan, temperature and LED control
#
#   make                 build kernel module and CLI
#   sudo make install    install via DKMS, rebuilt on every kernel update
#   sudo make load       try it without installing
#   make gui             build the Qt front end (needs Qt 6 and CMake)
#   make check           hardware-free checks of the CLI and the scripts
#   make check-gui       hardware-free tests of the GUI's logic
#   sudo make install-gui

PREFIX  ?= /usr/local
KVER    ?= $(shell uname -r)
MODDIR  ?= /lib/modules/$(KVER)/extra

# Name and version come from the DKMS recipe, so the two cannot drift apart.
DKMS_CONF := kernel/dkms.conf
DKMS_NAME := $(shell sed -n 's/^PACKAGE_NAME="\(.*\)"/\1/p' $(DKMS_CONF))
DKMS_VER  := $(shell sed -n 's/^PACKAGE_VERSION="\(.*\)"/\1/p' $(DKMS_CONF))
DKMS_ID   := $(DKMS_NAME)/$(DKMS_VER)
DKMS_SRC  := /usr/src/$(DKMS_NAME)-$(DKMS_VER)

# Every version DKMS holds for the module, not just the current one, so a
# version change does not leave the old build registered next to the new one.
DKMS_ALL_VERS = dkms status -m $(DKMS_NAME) | sed -n 's|^[^/]*/\([^,:]*\)[,:].*|\1|p' | sort -u

# The part every kind of installation shares: the CLI, and loading the module
# at boot.
define INSTALL_COMMON
	install -Dm755 tools/po7ctl "$(DESTDIR)$(PREFIX)/bin/po7ctl"
	install -d "$(DESTDIR)/etc/modules-load.d"
	printf '%s\n' predator_orion > "$(DESTDIR)/etc/modules-load.d/predator-orion.conf"
endef

all: kernel tools

kernel:
	$(MAKE) -C kernel

tools:
	$(MAKE) -C tools

# Default installation. DKMS keeps the sources in /usr/src and rebuilds the
# module for every kernel that gets installed, so a kernel update no longer
# leaves the machine without fan control. Only the CLI has to be built here;
# the module is built by DKMS, once per kernel.
install: tools
	@command -v dkms >/dev/null || { \
		echo "dkms is missing: sudo apt install dkms"; exit 1; }
	install -d "$(DESTDIR)$(DKMS_SRC)"
	install -m644 kernel/predator_orion.c kernel/Kbuild kernel/dkms.conf \
		"$(DESTDIR)$(DKMS_SRC)/"
	$(INSTALL_COMMON)
	@# With DESTDIR set we are staging for a package: register nothing, the
	@# dkms trigger of the package does that on the target machine.
	@[ -z "$(DESTDIR)" ] || exit 0; \
	set -e; \
	for ko in /lib/modules/*/extra/predator_orion.ko; do \
		[ -e "$$ko" ] || continue; \
		rm -f "$$ko"; echo "  removed stale $$ko"; \
	done; \
	for v in $$($(DKMS_ALL_VERS)); do \
		dkms remove $(DKMS_NAME)/$$v --all; \
		[ "$$v" = "$(DKMS_VER)" ] || rm -rf /usr/src/$(DKMS_NAME)-$$v; \
	done; \
	dkms add $(DKMS_ID); \
	for b in /lib/modules/*/build; do \
		kv="$${b%/build}"; kv="$${kv##*/}"; \
		dkms install $(DKMS_ID) -k "$$kv" \
			|| echo "  $$kv: build failed, skipped"; \
	done
	@echo
	@echo "Installed through DKMS. Load the module now:  sudo modprobe predator_orion"
	@echo "It will load automatically from the next boot, and it is rebuilt"
	@echo "automatically whenever a new kernel is installed."

# One-shot install of a module built here, for the running kernel only. Kept
# for machines without DKMS; it does not survive a kernel update.
install-static: all
	install -Dm644 kernel/predator_orion.ko "$(DESTDIR)$(MODDIR)/predator_orion.ko"
	$(INSTALL_COMMON)
	@if [ -z "$(DESTDIR)" ]; then depmod -a "$(KVER)"; fi
	@echo
	@echo "Installed. Load the module now:  sudo modprobe predator_orion"
	@echo "It will load automatically from the next boot."
	@echo
	@echo "Note: after a kernel update the module has to be rebuilt"
	@echo "('make && sudo make install-static'). 'sudo make install' uses DKMS"
	@echo "instead and does that for you."

# Show what DKMS currently holds for this module.
status-dkms:
	@dkms status -m $(DKMS_NAME) || true

# The GUI is optional and kept out of 'all' so the module and CLI build
# without Qt installed.
# The install prefix has to be known at configure time: the launcher and the
# systemd unit bake the absolute path of po7cc in, and 'cmake --install
# --prefix' alone would leave them pointing at the default.
gui:
	cmake -S gui -B gui/build -DCMAKE_BUILD_TYPE=Release \
		-DCMAKE_INSTALL_PREFIX="$(PREFIX)"
	cmake --build gui/build

install-gui: gui
	DESTDIR="$(DESTDIR)" cmake --install gui/build --prefix "$(PREFIX)"
	@echo
	@echo "Installed. Start it from the menu, or with:  po7cc-launcher"
	@echo "For LED control at every boot:  sudo make -C research/probe install-rw"
	@echo "To switch lighting off at every boot, enable:  sudo systemctl enable po7cc-led-off.service"

uninstall:
	@[ -n "$(DESTDIR)" ] || ! command -v dkms >/dev/null || \
	  for v in $$($(DKMS_ALL_VERS)); do \
		dkms remove $(DKMS_NAME)/$$v --all; \
		rm -rf /usr/src/$(DKMS_NAME)-$$v; \
	  done
	@# Enabled units would otherwise stay behind as dangling symlinks.
	@[ -n "$(DESTDIR)" ] || ! command -v systemctl >/dev/null || \
	  systemctl disable po7cc-restore.service po7cc-led-off.service 2>/dev/null || true
	rm -rf "$(DESTDIR)$(DKMS_SRC)"
	rm -f "$(DESTDIR)$(MODDIR)/predator_orion.ko"
	rm -f "$(DESTDIR)$(PREFIX)/bin/po7ctl"
	rm -f "$(DESTDIR)$(PREFIX)/bin/po7cc" "$(DESTDIR)$(PREFIX)/bin/po7cc-launcher"
	rm -f "$(DESTDIR)$(PREFIX)/share/applications/po7cc.desktop"
	rm -f "$(DESTDIR)$(PREFIX)/share/polkit-1/actions/io.github.arn_c0de.po7cc.policy"
	rm -f "$(DESTDIR)$(PREFIX)/lib/systemd/system/po7cc-restore.service"
	rm -f "$(DESTDIR)$(PREFIX)/lib/systemd/system/po7cc-led-off.service"
	rm -f "$(DESTDIR)/etc/modules-load.d/predator-orion.conf"
	@if [ -z "$(DESTDIR)" ]; then depmod -a "$(KVER)"; fi

# Try it without installing.
load: all
	-rmmod predator_orion 2>/dev/null
	insmod kernel/predator_orion.ko
	@tools/po7ctl status

unload:
	-rmmod predator_orion 2>/dev/null

clean:
	$(MAKE) -C kernel clean
	$(MAKE) -C tools clean
	rm -rf gui/build

check: tools
	$(CC) -std=c11 -D_POSIX_C_SOURCE=200809L -Wall -Wextra -Wpedantic \
		-fsyntax-only tools/po7ctl.c
	@# One file per call: sh -n checks its first argument only. The research
	@# scripts are bash.
	@for f in gui.sh gui/po7cc-launcher.in tools/test-po7ctl.sh \
		packaging/stage.sh packaging/debian/build-deb.sh; do \
		sh -n "$$f" || exit 1; done
	@for f in research/*.sh research/led/*.sh research/probe/*.sh \
		research/superio/*.sh; do \
		bash -n "$$f" || exit 1; done
	@# The AUR recipe has to spell its version out; everything else reads it
	@# from the DKMS recipe.
	@pkgver=$$(sed -n 's/^pkgver=//p' packaging/arch/PKGBUILD); \
	[ "$$pkgver" = "$(DKMS_VER)" ] || { \
		echo "packaging/arch/PKGBUILD has pkgver=$$pkgver, $(DKMS_CONF) has $(DKMS_VER)"; \
		exit 1; }
	tools/test-po7ctl.sh
	cd research/led && ./test-po7-led.sh

# Hardware-free tests of the GUI's logic; needs Qt 6 including its test module.
check-gui: gui
	ctest --test-dir gui/build --output-on-failure

.PHONY: all kernel tools gui install install-static install-gui status-dkms \
	uninstall load unload clean check check-gui
