# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 arn-c0de <arn-c0de@protonmail.com>
CFLAGS := -O2 -Wall

all: sioid ecdump ecmon pwmtest ledec

sioid: sioid.c
	$(CC) $(CFLAGS) -o $@ $<

ecdump: ecdump.c
	$(CC) $(CFLAGS) -o $@ $<

# Only the binaries. The *.txt files here are captured register dumps -
# fanhunt.sh and ecwatch.sh write idle.txt and load.txt, and a clean should
# not throw away a measurement that needs the machine under load to redo.
clean:
	rm -f sioid ecdump ecmon pwmtest ledec

.PHONY: all clean

ecmon: ecmon.c
	$(CC) $(CFLAGS) -o $@ $<

pwmtest: pwmtest.c
	$(CC) $(CFLAGS) -o $@ $<

ledec: ledec.c
	$(CC) $(CFLAGS) -o $@ $<
