# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 arn-c0de <arn-c0de@protonmail.com>
#
# Out-of-tree build of one kernel module, shared by kernel/Makefile and
# research/probe/Makefile. The including Makefile sets MODULE, and may set
# EXTRA_CLEAN to further file patterns 'clean' should remove.
#
# What kbuild itself reads is the Kbuild file next to the source. That keeps
# this wrapper out of the DKMS tree, where only the source, Kbuild and
# dkms.conf are installed and kbuild is called directly.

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
	@rm -f $(addprefix "$(SRCDIR)"/,$(EXTRA_CLEAN))

else

all:
	@set -e; \
	stage=$$(mktemp -d "$${TMPDIR:-/tmp}/po7-$(MODULE).XXXXXXXX"); \
	trap 'rm -rf "$$stage"' EXIT; \
	echo "  path contains a space, staging the build in $$stage"; \
	cp "$(SRCDIR)/$(MODULE).c" "$(SRCDIR)/Kbuild" "$$stage/"; \
	$(MAKE) -C $(KDIR) M="$$stage" modules; \
	cp "$$stage/$(MODULE).ko" "$(SRCDIR)/$(MODULE).ko"

clean:
	@rm -f "$(SRCDIR)/$(MODULE).ko" "$(SRCDIR)/$(MODULE).o" \
	       "$(SRCDIR)/$(MODULE).mod" "$(SRCDIR)/$(MODULE).mod.c" \
	       "$(SRCDIR)/$(MODULE).mod.o" "$(SRCDIR)/modules.order" \
	       "$(SRCDIR)/Module.symvers" "$(SRCDIR)"/.$(MODULE).* \
	       "$(SRCDIR)"/.modules.order.cmd "$(SRCDIR)"/.Module.symvers.cmd \
	       "$(SRCDIR)"/..module-common.o.cmd "$(SRCDIR)"/.module-common.o \
	       $(addprefix "$(SRCDIR)"/,$(EXTRA_CLEAN))

endif

unload:
	-rmmod $(MODULE) 2>/dev/null

.PHONY: all clean unload
