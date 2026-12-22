# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 arn-c0de <arn-c0de@protonmail.com>
CFLAGS ?= -O2 -Wall -Wextra
TOOLS  := sioid ecdump ecmon pwmtest ledec

all: $(TOOLS)

# sioid is self-contained; listing the header for it as well only costs a
# rebuild when the header changes.
$(TOOLS): %: %.c superio.h
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) -o $@ $<

# Only the binaries. The *.txt files here are captured register dumps -
# fanhunt.sh and ecwatch.sh write idle.txt and load.txt, and a clean should
# not throw away a measurement that needs the machine under load to redo.
clean:
	rm -f $(TOOLS)

.PHONY: all clean
