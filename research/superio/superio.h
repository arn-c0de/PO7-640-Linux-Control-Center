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
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/io.h>
#include <time.h>
#include <unistd.h>

#define ARRAY_SIZE(a)		(sizeof(a) / sizeof((a)[0]))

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

/*
 * Register map, established on the running machine by comparing the EC at
 * idle and under load:
 *   PWM duty    offset +3 of an 8-byte block per channel
 *   tach        16 bit across a low/high register pair
 *   temperature one register each
 *
 * Channels 1 to 4 are confirmed and are what the kernel driver uses. The
 * mapping of 5 and 6 is carried over from the IT87 family and is not
 * confirmed here, which is why the tools show raw values as well.
 */
#define PO7_NUM_FANS		6

static const unsigned char po7_reg_pwm[PO7_NUM_FANS]     = { 0x63, 0x6b, 0x73, 0x7b, 0xa3, 0xab };
static const unsigned char po7_reg_tach_lo[PO7_NUM_FANS] = { 0x0d, 0x0e, 0x0f, 0x80, 0x82, 0x4c };
static const unsigned char po7_reg_tach_hi[PO7_NUM_FANS] = { 0x18, 0x19, 0x1a, 0x81, 0x83, 0x4d };
static const unsigned char po7_reg_temp[]                = { 0x29, 0x2a, 0x2b, 0x2c };

/* Tach formula of the chip in 16-bit mode. */
#define PO7_TACH_CONSTANT	1350000L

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

/*
 * Configuration space access at a given port. sioid looks at both ports the
 * DSDT reserves; everything else only ever uses SIO_PORT, through the
 * wrappers below.
 */
static inline int sio_read_at(int port, int reg)
{
	outb(reg, port);
	return inb(port + 1);
}

/* ITE knock sequence 0x87 0x01 0x55, then 0x55 at 0x2e and 0xaa at 0x4e. */
static inline void sio_enter_at(int port)
{
	outb(0x87, port);
	outb(0x01, port);
	outb(0x55, port);
	outb(port == 0x2e ? 0x55 : 0xaa, port);
}

static inline void sio_exit_at(int port)
{
	outb(0x02, port);
	outb(0x02, port + 1);
}

static inline int sio_read(int reg)
{
	return sio_read_at(SIO_PORT, reg);
}

static inline void sio_enter(void)
{
	sio_enter_at(SIO_PORT);
}

static inline void sio_exit(void)
{
	sio_exit_at(SIO_PORT);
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

/* Raw 16-bit tach count of a channel, 0-based. */
static inline unsigned int po7_read_tach(int fan)
{
	return ((unsigned int)ec_read(po7_reg_tach_hi[fan]) << 8) |
	       (unsigned int)ec_read(po7_reg_tach_lo[fan]);
}

/* Revolutions per minute, or -1: 0 and 0xffff mark an unpopulated header. */
static inline long po7_tach_rpm(unsigned int tach)
{
	if (tach == 0 || tach == 0xffff)
		return -1;
	return PO7_TACH_CONSTANT / (long)tach;
}

/* Rounded to nearest, like po7ctl and the GUI. */
static inline int po7_duty_percent(int duty)
{
	return (duty * 100 + 127) / 255;
}

/*
 * usleep() was dropped from POSIX in 2008, so it is not declared under a
 * strict -std=c11 build and newer compilers reject the implicit declaration.
 */
static inline void po7_sleep_us(unsigned int us)
{
	struct timespec ts = {
		.tv_sec  = us / 1000000u,
		.tv_nsec = (long)(us % 1000000u) * 1000L,
	};

	nanosleep(&ts, NULL);
}

/* Ctrl-C, a plain kill and a closed terminal all end up in handler. */
static inline void po7_on_termination(void (*handler)(int))
{
	signal(SIGINT, handler);
	signal(SIGTERM, handler);
	signal(SIGHUP, handler);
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
