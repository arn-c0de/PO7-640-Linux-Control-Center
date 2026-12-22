# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 arn-c0de <arn-c0de@protonmail.com>
# ?= so a distribution's or the caller's flags take over; the hardening
# options are added on top either way.
CFLAGS   ?= -O2 -Wall -Wextra
HARDEN   := -fstack-protector-strong -fPIE
LDFLAGS  += -pie -Wl,-z,relro,-z,now
PREFIX ?= /usr/local

all: po7ctl

po7ctl: po7ctl.c
	$(CC) $(CPPFLAGS) $(CFLAGS) $(HARDEN) $(LDFLAGS) -o $@ $<

install: po7ctl
	install -Dm755 po7ctl $(DESTDIR)$(PREFIX)/bin/po7ctl

clean:
	rm -f po7ctl

.PHONY: all install clean
