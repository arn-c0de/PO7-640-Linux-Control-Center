# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 arn-c0de <arn-c0de@protonmail.com>
obj-m += po7probe.o

KDIR   ?= /lib/modules/$(shell uname -r)/build
SRCDIR := $(CURDIR)

# Kbuild passes M= on unquoted, so it cannot build in a directory whose path
# contains a space. Stage the sources somewhere without one and copy the
# module back. Same reasoning as in kernel/Makefile.
DKMS_NAME := po7probe
DKMS_VER  := 1.0
DKMS_ID   := $(DKMS_NAME)/$(DKMS_VER)
DKMS_SRC  := /usr/src/$(DKMS_NAME)-$(DKMS_VER)

ifeq ($(words $(SRCDIR)),1)

all:
	$(MAKE) -C $(KDIR) M=$(SRCDIR) modules

clean:
	$(MAKE) -C $(KDIR) M=$(SRCDIR) clean
	rm -f *.log

else

all:
	@set -e; \
	stage=$$(mktemp -d "$${TMPDIR:-/tmp}/po7-probe.XXXXXXXX"); \
	trap 'rm -rf "$$stage"' EXIT; \
	echo "  path contains a space, staging the build in $$stage"; \
	cp "$(SRCDIR)/po7probe.c" "$(SRCDIR)/Makefile" "$$stage/"; \
	$(MAKE) -C $(KDIR) M="$$stage" modules; \
	cp "$$stage/po7probe.ko" "$(SRCDIR)/po7probe.ko"

clean:
	@rm -f "$(SRCDIR)/po7probe.ko" "$(SRCDIR)/po7probe.o" \
	       "$(SRCDIR)/po7probe.mod" "$(SRCDIR)/po7probe.mod.c" \
	       "$(SRCDIR)/po7probe.mod.o" "$(SRCDIR)/modules.order" \
	       "$(SRCDIR)/Module.symvers" "$(SRCDIR)"/.po7probe.* \
	       "$(SRCDIR)"/.modules.order.cmd "$(SRCDIR)"/.Module.symvers.cmd \
	       "$(SRCDIR)"/..module-common.o.cmd "$(SRCDIR)"/.module-common.o \
	       "$(SRCDIR)"/*.log

endif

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
# loader applies the same parameters as load-rw at every boot.
install-rw:
	@command -v dkms >/dev/null || { echo "dkms is missing: sudo apt install dkms"; exit 1; }
	@set -e; \
	if dkms status -m $(DKMS_NAME) -v $(DKMS_VER) | grep -q .; then \
		dkms remove $(DKMS_ID) --all; \
	fi; \
	install -d "$(DKMS_SRC)"; \
	install -m644 po7probe.c Makefile dkms.conf "$(DKMS_SRC)/"; \
	dkms add $(DKMS_ID); \
	dkms install $(DKMS_ID) -k "$(shell uname -r)"; \
	install -d /etc/modprobe.d /etc/modules-load.d; \
	printf '%s\n' 'options po7probe sweep=0 allow_write=1 led_only=1' > /etc/modprobe.d/po7probe.conf; \
	printf '%s\n' po7probe > /etc/modules-load.d/po7probe.conf
	@echo "--> po7probe will load with write access at every boot"

uninstall-rw:
	rm -f /etc/modules-load.d/po7probe.conf /etc/modprobe.d/po7probe.conf
	@if command -v dkms >/dev/null && dkms status -m $(DKMS_NAME) -v $(DKMS_VER) | grep -q .; then \
		dkms remove $(DKMS_ID) --all; \
	fi
	rm -rf "$(DKMS_SRC)"

unload:
	-rmmod po7probe 2>/dev/null

.PHONY: all clean run load load-rw install-rw uninstall-rw unload
