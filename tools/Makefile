# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 arn-c0de <arn-c0de@protonmail.com>
CFLAGS := -O2 -Wall
PREFIX ?= /usr/local

all: po7ctl

po7ctl: po7ctl.c
	$(CC) $(CFLAGS) -o $@ $<

install: po7ctl
	install -Dm755 po7ctl $(DESTDIR)$(PREFIX)/bin/po7ctl

clean:
	rm -f po7ctl

.PHONY: all install clean
