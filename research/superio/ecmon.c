// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 arn-c0de <arn-c0de@protonmail.com>
/*
 * ecmon - live monitor for the ITE IT8637E Environment Controller.
 *
 * Continuously shows the candidate registers that emerged from the
 * idle-versus-load comparison, so the mapping can be checked against the
 * audible behaviour of the fans.
 *
 * The register map is in superio.h. The tach mapping of channels 5 and 6 is
 * an assumption and is not confirmed there.
 *
 * Read-only.
 *
 * Build: make ecmon
 * Usage: sudo ./ecmon [interval_ms]
 */

#include <stdio.h>

#include "superio.h"

static volatile sig_atomic_t stop;

static void on_signal(int sig)
{
	(void)sig;
	stop = 1;
}

int main(int argc, char **argv)
{
	int interval_ms = 1000;
	unsigned long iteration = 0;

	/* A zero or negative interval would spin on the ports without pause. */
	if (argc > 2 || (argc > 1 && (po7_parse_int(argv[1], &interval_ms) ||
				      interval_ms < 10 || interval_ms > 600000))) {
		fprintf(stderr, "usage: ecmon [interval in ms, 10 to 600000]\n");
		return 1;
	}

	/* Not strict: this tool only reads, so a different chip is tolerated. */
	if (po7_ec_init("ecmon", 0))
		return 1;

	po7_on_termination(on_signal);

	printf("ecmon - EC at 0x%04x, sampling every %d ms, Ctrl-C to stop\n\n",
	       po7_ec_base, interval_ms);

	while (!stop) {
		size_t i;

		if (iteration++ % 20 == 0) {
			printf("\n");
			for (i = 0; i < PO7_NUM_FANS; i++)
				printf("  Fan%zu PWM   RPM ", i + 1);
			printf("   T1  T2  T3  T4\n");
			for (i = 0; i < PO7_NUM_FANS; i++)
				printf(" --------------- ");
			printf("  --- --- --- ---\n");
		}

		for (i = 0; i < PO7_NUM_FANS; i++) {
			long rpm = po7_tach_rpm(po7_read_tach((int)i));

			printf("  %3d%%%4s",
			       po7_duty_percent(ec_read(po7_reg_pwm[i])), "");

			if (rpm < 0)
				printf("   -   ");
			else
				printf("%6ld ", rpm);
		}

		printf("  ");
		for (i = 0; i < ARRAY_SIZE(po7_reg_temp); i++)
			printf("%3d ", ec_read(po7_reg_temp[i]));

		printf("\n");
		fflush(stdout);
		po7_sleep_us((unsigned int)interval_ms * 1000u);
	}

	printf("\nstopped\n");
	return 0;
}
