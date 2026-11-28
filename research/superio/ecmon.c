// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 arn-c0de <arn-c0de@protonmail.com>
/*
 * ecmon - live monitor for the ITE IT8637E Environment Controller.
 *
 * Continuously shows the candidate registers that emerged from the
 * idle-versus-load comparison, so the mapping can be checked against the
 * audible behaviour of the fans.
 *
 * Empirically established on the running machine:
 *   PWM duty    0x63, 0x6b, 0x73, 0x7b, 0xa3, 0xab   (offset +3 per 8-byte block)
 *   tach low    0x0d, 0x0e, 0x0f, 0x80, 0x82, 0x4c
 *   tach high   0x18, 0x19, 0x1a, 0x81, 0x83, 0x4d
 *   temperature 0x29, 0x2a, 0x2b, 0x2c
 *
 * The tach mapping from channel 4 upwards is an assumption carried over from
 * the IT87 family and is not confirmed here, which is why raw values are
 * always shown as well.
 *
 * Read-only.
 *
 * Build: gcc -O2 -Wall -o ecmon ecmon.c
 * Usage: sudo ./ecmon [interval_ms]
 */

#include <signal.h>
#include <stdio.h>
#include <time.h>
#include <stdlib.h>
#include <unistd.h>

#include "superio.h"

/*
 * usleep() was dropped from POSIX in 2008, so it is not declared under a
 * strict -std=c11 build and newer compilers reject the implicit declaration.
 */
static void sleep_ms(unsigned int ms)
{
	struct timespec ts = {
		.tv_sec  = ms / 1000,
		.tv_nsec = (long)(ms % 1000) * 1000000L,
	};

	nanosleep(&ts, NULL);
}

#define NUM_FANS	6
#define ARRAY_SIZE(a)	(sizeof(a) / sizeof((a)[0]))

/* Tach formula of the chip in 16-bit mode. */
#define TACH_CONSTANT	1350000

static const unsigned char reg_pwm[NUM_FANS]     = { 0x63, 0x6b, 0x73, 0x7b, 0xa3, 0xab };
static const unsigned char reg_tach_lo[NUM_FANS] = { 0x0d, 0x0e, 0x0f, 0x80, 0x82, 0x4c };
static const unsigned char reg_tach_hi[NUM_FANS] = { 0x18, 0x19, 0x1a, 0x81, 0x83, 0x4d };
static const unsigned char reg_temp[]            = { 0x29, 0x2a, 0x2b, 0x2c };

static volatile sig_atomic_t stop;

static void on_signal(int sig)
{
	(void)sig;
	stop = 1;
}

int main(int argc, char **argv)
{
	unsigned int interval_ms = (argc > 1) ? (unsigned int)atoi(argv[1]) : 1000;
	unsigned long iteration = 0;

	/* Not strict: this tool only reads, so a different chip is tolerated. */
	if (po7_ec_init("ecmon", 0))
		return 1;

	signal(SIGINT, on_signal);
	signal(SIGTERM, on_signal);

	printf("ecmon - EC at 0x%04x, sampling every %u ms, Ctrl-C to stop\n\n",
	       po7_ec_base, interval_ms);

	while (!stop) {
		size_t i;

		if (iteration++ % 20 == 0) {
			printf("\n");
			for (i = 0; i < NUM_FANS; i++)
				printf("  Fan%zu PWM   RPM ", i + 1);
			printf("   T1  T2  T3  T4\n");
			for (i = 0; i < NUM_FANS; i++)
				printf(" --------------- ");
			printf("  --- --- --- ---\n");
		}

		for (i = 0; i < NUM_FANS; i++) {
			int pwm = ec_read(reg_pwm[i]);
			unsigned int tach = (ec_read(reg_tach_hi[i]) << 8) |
					     ec_read(reg_tach_lo[i]);

			printf("  %3d%%%4s", (pwm * 100) / 255, "");

			/* 0 and 0xffff mark an unpopulated header. */
			if (tach == 0 || tach == 0xffff)
				printf("   -   ");
			else
				printf("%6ld ", TACH_CONSTANT / (long)tach);
		}

		printf("  ");
		for (i = 0; i < ARRAY_SIZE(reg_temp); i++)
			printf("%3d ", ec_read(reg_temp[i]));

		printf("\n");
		fflush(stdout);
		sleep_ms(interval_ms);
	}

	printf("\nstopped\n");
	return 0;
}
