// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 arn-c0de <arn-c0de@protonmail.com>
/*
 * ecdump - dump the Environment Controller register space of the IT8637E.
 *
 * The chip sits at Super I/O port 0x2E on the PO7-640 and is supported by no
 * Linux driver, so its register layout had to be determined on the machine.
 *
 * Read-only: not a single register is written.
 *
 * Build: gcc -O2 -Wall -o ecdump ecdump.c
 * Usage: sudo ./ecdump [-r]     -r = raw values only, one per line, for diff
 */

#include <stdio.h>
#include <string.h>

#include "superio.h"

int main(int argc, char **argv)
{
	int raw = (argc > 1 && !strcmp(argv[1], "-r"));
	unsigned char reg[256];
	int i, j;

	/* Not strict: reading an unknown chip is harmless and informative. */
	if (po7_ec_init("ecdump", 0))
		return 1;

	if (!raw)
		printf("EC base 0x%04x, index/data 0x%04x/0x%04x\n\n",
		       po7_ec_base, po7_ec_base + EC_ADDR_OFFSET,
		       po7_ec_base + EC_DATA_OFFSET);

	for (i = 0; i < 256; i++)
		reg[i] = ec_read(i);

	if (raw) {
		/* One register per line, so diff points at exact changes. */
		for (i = 0; i < 256; i++)
			printf("%02x %02x\n", i, reg[i]);
		return 0;
	}

	printf("     ");
	for (j = 0; j < 16; j++)
		printf(" %02x", j);
	printf("\n");

	for (i = 0; i < 256; i += 16) {
		printf("%02x: ", i);
		for (j = 0; j < 16; j++)
			printf(" %02x", reg[i + j]);
		printf("\n");
	}

	printf("\nTo compare two states:\n"
	       "  sudo ./ecdump -r > idle.txt\n"
	       "  # generate load, then:\n"
	       "  sudo ./ecdump -r > load.txt\n"
	       "  diff idle.txt load.txt\n");

	return 0;
}
