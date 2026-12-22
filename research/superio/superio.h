/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 arn-c0de <arn-c0de@protonmail.com> */
/*
 * Shared Super I/O and Environment Controller access.
 *
 * Every tool in this directory writes directly to I/O ports. They therefore
 * detect the base address at runtime and refuse to do anything if the
 * expected chip is not found - a hardcoded address would poke arbitrary
 * ports on foreign hardware.
 */

#ifndef PO7_SUPERIO_H
#define PO7_SUPERIO_H

#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/io.h>
#include <unistd.h>

#define SIO_PORT		0x2e
#define SIO_EXPECTED_ID		0x8637	/* ITE IT8637E found on the PO7-640 */
#define SIO_LDN_EC		0x04

#define SIO_REG_LDN		0x07
#define SIO_REG_DEVID_HI	0x20
#define SIO_REG_DEVID_LO	0x21
#define SIO_REG_ACTIVATE	0x30
#define SIO_REG_BASE_HI		0x60
#define SIO_REG_BASE_LO		0x61

/* ITE convention: index and data ports sit 5 and 6 bytes past the base. */
#define EC_ADDR_OFFSET		5
#define EC_DATA_OFFSET		6
#define EC_EXTENT		8

static unsigned short po7_ec_base;

/*
 * Strict integer parse for command line arguments; base 0, so 0x40 works.
 * atoi() returns 0 for "abc" and accepts "3junk", and these tools write to
 * registers on the strength of what they are given.
 *
 * Returns 0 and fills *out, or -1 when the text is not exactly one integer.
 */
static inline int po7_parse_int(const char *text, int *out)
{
	char *end;
	long value;

	errno = 0;
	value = strtol(text, &end, 0);
	if (end == text || *end != '\0')
		return -1;
	if (errno == ERANGE || value < INT_MIN || value > INT_MAX)
		return -1;

	*out = (int)value;
	return 0;
}

static inline int sio_read(int reg)
{
	outb(reg, SIO_PORT);
	return inb(SIO_PORT + 1);
}

static inline void sio_enter(void)
{
	outb(0x87, SIO_PORT);
	outb(0x01, SIO_PORT);
	outb(0x55, SIO_PORT);
	outb(0x55, SIO_PORT);
}

static inline void sio_exit(void)
{
	outb(0x02, SIO_PORT);
	outb(0x02, SIO_PORT + 1);
}

static inline int ec_read(int reg)
{
	outb(reg, po7_ec_base + EC_ADDR_OFFSET);
	return inb(po7_ec_base + EC_DATA_OFFSET);
}

static inline void ec_write(int reg, int val)
{
	outb(reg, po7_ec_base + EC_ADDR_OFFSET);
	outb(val, po7_ec_base + EC_DATA_OFFSET);
}

/*
 * Check privileges, identify the chip and set po7_ec_base.
 * Prints a message and fails if anything is off.
 *
 * Refuses while predator_orion is loaded, for reading tools too: every access
 * selects a register through the shared index port, and the driver's mutex
 * does not cover user space. An index written here between the driver's index
 * and data write would send its PWM value to the register selected here.
 *
 * strict = 0 tolerates a different chip (read-only exploration only),
 * strict = 1 requires exactly SIO_EXPECTED_ID, so no tool ever writes to
 * hardware whose register layout we have not verified.
 */
static inline int po7_ec_init(const char *tool, int strict)
{
	unsigned int devid, base;
	int active;

	if (geteuid() != 0) {
		fprintf(stderr, "%s: needs root for port I/O\n", tool);
		return -1;
	}

	if (!access("/sys/module/predator_orion", F_OK)) {
		fprintf(stderr,
			"%s: predator_orion is loaded and uses the same ports.\n"
			"       Unload it first:  sudo modprobe -r predator_orion\n",
			tool);
		return -1;
	}

	if (ioperm(SIO_PORT, 2, 1)) {
		perror("ioperm(Super I/O)");
		return -1;
	}

	sio_enter();
	devid = (sio_read(SIO_REG_DEVID_HI) << 8) | sio_read(SIO_REG_DEVID_LO);
	outb(SIO_REG_LDN, SIO_PORT);
	outb(SIO_LDN_EC, SIO_PORT + 1);
	active = sio_read(SIO_REG_ACTIVATE) & 1;
	base = (sio_read(SIO_REG_BASE_HI) << 8) | sio_read(SIO_REG_BASE_LO);
	sio_exit();

	if (devid == 0xffff || devid == 0x0000) {
		fprintf(stderr, "%s: no Super I/O found at 0x%02x\n",
			tool, SIO_PORT);
		return -1;
	}

	if (devid != SIO_EXPECTED_ID) {
		fprintf(stderr, "%s: chip ID 0x%04x, expected 0x%04x (IT8637E).\n",
			tool, devid, SIO_EXPECTED_ID);
		if (strict) {
			fprintf(stderr,
				"       Aborting - this tool's register layout is\n"
				"       only valid for the Acer Predator Orion PO7-640.\n");
			return -1;
		}
		fprintf(stderr, "       Continuing, this tool only reads.\n");
	}

	if (!active) {
		fprintf(stderr, "%s: Environment Controller is not enabled\n", tool);
		return -1;
	}
	if (!base || base == 0xffff) {
		fprintf(stderr, "%s: no valid EC base address (0x%04x)\n", tool, base);
		return -1;
	}

	if (ioperm(base, EC_EXTENT, 1)) {
		perror("ioperm(EC)");
		return -1;
	}

	po7_ec_base = (unsigned short)base;
	return 0;
}

#endif /* PO7_SUPERIO_H */
