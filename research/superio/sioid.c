// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 arn-c0de <arn-c0de@protonmail.com>
/*
 * sioid - identify the Super I/O chip through its configuration ports.
 *
 * The DSDT of the PO7-640 reserves 0x2E and 0x4E, so a Super I/O device sits
 * there. Which one it is decides whether fans can be reached through an
 * existing hwmon driver or need code of their own.
 *
 * Deliberately without a name table: the ID-to-model mapping is maintained
 * authoritatively by the kernel's hwmon drivers. We report the raw ID; which
 * driver claims it is then shown by a modprobe attempt.
 *
 * Read-only: enter configuration mode, read the chip ID, leave immediately.
 * No configuration register is written.
 *
 * Build: make sioid
 * Usage: sudo ./sioid
 */

#include "superio.h"

static const int sio_ports[] = { 0x2e, 0x4e };

/* Nuvoton / Winbond: 0x87 twice to enter, 0xAA to leave. */
static void nuvoton_enter(int port)
{
	outb(0x87, port);
	outb(0x87, port);
}

static void nuvoton_exit(int port)
{
	outb(0xaa, port);
}

static unsigned int read_devid(int port)
{
	return (sio_read_at(port, SIO_REG_DEVID_HI) << 8) |
		sio_read_at(port, SIO_REG_DEVID_LO);
}

static void report(const char *family, unsigned int id)
{
	if (id == 0xffff || id == 0x0000)
		printf("  %-22s no response (0x%04x)\n", family, id);
	else
		printf("  %-22s ID 0x%04x   <-- chip found\n", family, id);
}

static void probe_port(int port)
{
	unsigned int id;

	printf("=== port 0x%02x ===\n", port);

	nuvoton_enter(port);
	id = read_devid(port);
	nuvoton_exit(port);
	report("Nuvoton/Winbond:", id);

	/* The ITE sequences live in superio.h, shared with the EC tools. */
	sio_enter_at(port);
	id = read_devid(port);
	sio_exit_at(port);
	report("ITE:", id);
}

int main(void)
{
	size_t i;

	if (geteuid() != 0) {
		fprintf(stderr, "sioid: needs root for port I/O\n");
		return 1;
	}

	for (i = 0; i < ARRAY_SIZE(sio_ports); i++) {
		if (ioperm(sio_ports[i], 2, 1)) {
			perror("ioperm");
			return 1;
		}
	}

	printf("Super I/O identification (read-only)\n\n");

	for (i = 0; i < ARRAY_SIZE(sio_ports); i++)
		probe_port(sio_ports[i]);

	printf("\nNote: 0xffff means no chip at that port answers the given knock\n"
	       "sequence, which is normal when the chip belongs to the other family.\n");

	return 0;
}
