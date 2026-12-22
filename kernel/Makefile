# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 arn-c0de <arn-c0de@protonmail.com>
obj-m += predator_orion.o

KDIR   ?= /lib/modules/$(shell uname -r)/build
SRCDIR := $(CURDIR)

# Kbuild passes M= on unquoted, so an external module cannot be built in a
# directory whose path contains a space -- the kernel Makefile then stops with
# "specified external module directory does not exist". Staging the sources in
# a space-free directory and copying the module back keeps the build working
# wherever the tree happens to live.

ifeq ($(words $(SRCDIR)),1)

all:
	$(MAKE) -C $(KDIR) M=$(SRCDIR) modules

clean:
	$(MAKE) -C $(KDIR) M=$(SRCDIR) clean

else

all:
	@set -e; \
	stage=$$(mktemp -d "$${TMPDIR:-/tmp}/po7-kernel.XXXXXXXX"); \
	trap 'rm -rf "$$stage"' EXIT; \
	echo "  path contains a space, staging the build in $$stage"; \
	cp "$(SRCDIR)/predator_orion.c" "$(SRCDIR)/Makefile" "$$stage/"; \
	$(MAKE) -C $(KDIR) M="$$stage" modules; \
	cp "$$stage/predator_orion.ko" "$(SRCDIR)/predator_orion.ko"

clean:
	@rm -f "$(SRCDIR)/predator_orion.ko" "$(SRCDIR)/predator_orion.o" \
	       "$(SRCDIR)/predator_orion.mod" "$(SRCDIR)/predator_orion.mod.c" \
	       "$(SRCDIR)/predator_orion.mod.o" "$(SRCDIR)/modules.order" \
	       "$(SRCDIR)/Module.symvers" "$(SRCDIR)"/.predator_orion.* \
	       "$(SRCDIR)"/.modules.order.cmd "$(SRCDIR)"/.Module.symvers.cmd \
	       "$(SRCDIR)"/..module-common.o.cmd "$(SRCDIR)"/.module-common.o

endif

load: all
	-rmmod predator_orion 2>/dev/null
	insmod ./predator_orion.ko

unload:
	-rmmod predator_orion 2>/dev/null

.PHONY: all clean load unload
