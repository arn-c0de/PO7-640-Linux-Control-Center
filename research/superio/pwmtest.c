// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 arn-c0de <arn-c0de@protonmail.com>
/*
 * pwmtest - single guarded write to a PWM duty register of the IT8637E.
 *
 * Answers the decisive question: can fan speed be set from outside at all,
 * or does the EC firmware immediately overwrite our value?
 *
 * Safeguards:
 *   - Increase only. A target at or below the current value is rejected, so
 *     no fan can accidentally be slowed down while experimenting.
 *   - The original register value is saved beforehand and restored
 *     unconditionally, including on Ctrl-C, SIGTERM and SIGHUP.
 *   - Exactly one register is written, and its meaning is backed by the
 *     idle-versus-load comparison.
 *   - Refuses to run unless the expected chip is present.
 *
 * Build: gcc -O2 -Wall -o pwmtest pwmtest.c
 * Usage: sudo ./pwmtest <channel 1-6> <target duty 0-255>
 */

#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#include "superio.h"

#define NUM_FANS	6
#define OBSERVE_SECONDS	6

static const unsigned char reg_pwm[NUM_FANS]     = { 0x63, 0x6b, 0x73, 0x7b, 0xa3, 0xab };
static const unsigned char reg_tach_lo[NUM_FANS] = { 0x0d, 0x0e, 0x0f, 0x80, 0x82, 0x4c };
static const unsigned char reg_tach_hi[NUM_FANS] = { 0x18, 0x19, 0x1a, 0x81, 0x83, 0x4d };

/* For restoring from the signal handler. */
static int restore_reg = -1;
static int restore_val;

static void restore(void)
{
	if (restore_reg >= 0) {
		ec_write(restore_reg, restore_val);
		restore_reg = -1;
	}
}

static void on_signal(int sig)
{
	(void)sig;
	restore();
	_exit(1);
}

static void print_state(const char *label, int fan)
{
	unsigned int tach = (ec_read(reg_tach_hi[fan]) << 8) |
			     ec_read(reg_tach_lo[fan]);
	int duty = ec_read(reg_pwm[fan]);

	printf("  %-12s duty=0x%02x (%3d%%)  tach=%5u", label, duty,
	       (duty * 100) / 255, tach);
	if (tach && tach != 0xffff)
		printf("  -> %ld RPM\n", 1350000L / tach);
	else
		printf("  -> no signal\n");
}

int main(int argc, char **argv)
{
	int fan, target, original, readback, i;

	if (argc != 3) {
		fprintf(stderr, "usage: %s <channel 1-6> <target duty 0-255>\n",
			argv[0]);
		return 1;
	}

	if (po7_parse_int(argv[1], &fan) || po7_parse_int(argv[2], &target)) {
		fprintf(stderr, "pwmtest: channel and duty must be whole numbers\n");
		return 1;
	}
	fan--;

	if (fan < 0 || fan >= NUM_FANS) {
		fprintf(stderr, "pwmtest: channel must be between 1 and %d\n",
			NUM_FANS);
		return 1;
	}
	if (target < 0 || target > 255) {
		fprintf(stderr, "pwmtest: duty must be between 0 and 255\n");
		return 1;
	}

	/* Strict: this tool writes, so only on the verified chip. */
	if (po7_ec_init("pwmtest", 1))
		return 1;

	original = ec_read(reg_pwm[fan]);

	if (target <= original) {
		fprintf(stderr,
			"pwmtest: target 0x%02x is not above the current value 0x%02x.\n"
			"         This tool only increases, so no fan can be\n"
			"         throttled by accident.\n",
			target, original);
		return 1;
	}

	signal(SIGINT, on_signal);
	signal(SIGTERM, on_signal);
	signal(SIGHUP, on_signal);

	printf("Channel %d, register 0x%02x\n\n", fan + 1, reg_pwm[fan]);
	print_state("before:", fan);

	restore_reg = reg_pwm[fan];
	restore_val = original;

	printf("\nsetting duty to 0x%02x (%d%%) ...\n\n", target, (target * 100) / 255);
	ec_write(reg_pwm[fan], target);

	for (i = 1; i <= OBSERVE_SECONDS; i++) {
		char label[16];

		sleep(1);
		snprintf(label, sizeof(label), "after %ds:", i);
		print_state(label, fan);
	}

	readback = ec_read(reg_pwm[fan]);

	printf("\nrestoring 0x%02x ...\n", original);
	restore();
	sleep(1);
	print_state("after:", fan);

	printf("\n== Result ==\n");
	if (readback == target)
		printf("The value stayed put. Fans can be driven directly\n"
		       "through this register.\n");
	else
		printf("The value drifted from 0x%02x to 0x%02x.\n"
		       "The EC firmware regulates actively; the channel's\n"
		       "automatic mode has to be dealt with first.\n",
		       target, readback);

	return 0;
}
