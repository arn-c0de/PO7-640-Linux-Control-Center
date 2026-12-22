// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 arn-c0de <arn-c0de@protonmail.com>
/*
 * ledec - check whether the LED animation can be halted through the EC
 *         registers of the IT8637E.
 *
 * Finding from ecwatch: registers 0xB0..0xB5 run through a smooth ramp in
 * perfect lockstep - six registers for six LED zones at first glance.
 * 0xDF mirrors the same progression.
 *
 * Result of this test on the PO7-640: writing has no effect. The registers
 * are status mirrors written by the animation engine, not control registers.
 * The tool is kept because it documents how that was established.
 *
 * Safeguards, same pattern as pwmtest:
 *   - The whole affected range is saved beforehand.
 *   - It is restored unconditionally afterwards, including on Ctrl-C,
 *     SIGTERM and SIGHUP.
 *   - The test is time bounded.
 *   - Refuses to run unless the expected chip is present.
 *
 * Build: gcc -O2 -Wall -o ledec ledec.c
 * Usage: sudo ./ledec [value] [seconds] [hz]
 *        sudo ./ledec dump          only show the LED range
 */

#include <signal.h>
#include <stdio.h>
#include <time.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "superio.h"

/*
 * usleep() was dropped from POSIX in 2008, so it is not declared under a
 * strict -std=c11 build and newer compilers reject the implicit declaration.
 */
static void sleep_us(unsigned int us)
{
	struct timespec ts = {
		.tv_sec  = us / 1000000u,
		.tv_nsec = (long)(us % 1000000u) * 1000L,
	};

	nanosleep(&ts, NULL);
}

/* Six zone registers plus the surrounding context. */
#define LED_FIRST	0xb0
#define LED_LAST	0xbf
#define LED_ZONES	6
#define LED_MIRROR	0xdf

static unsigned char saved[LED_LAST - LED_FIRST + 1];
static unsigned char saved_mirror;
static int restore_armed;

static void restore(void)
{
	int i;

	if (!restore_armed)
		return;
	restore_armed = 0;

	for (i = LED_FIRST; i <= LED_LAST; i++)
		ec_write(i, saved[i - LED_FIRST]);
	ec_write(LED_MIRROR, saved_mirror);
}

static void on_signal(int sig)
{
	(void)sig;
	restore();
	_exit(1);
}

static void dump_range(const char *label)
{
	int i;

	printf("%-10s", label);
	for (i = LED_FIRST; i <= LED_LAST; i++)
		printf(" %02x", ec_read(i));
	printf("   [0xdf]=%02x\n", ec_read(LED_MIRROR));
}

int main(int argc, char **argv)
{
	const int dump = (argc > 1 && !strcmp(argv[1], "dump"));
	int value = 0xff, seconds = 5, hz = 500;
	int i, tick, ticks;
	unsigned int delay_us;

	if (!dump &&
	    ((argc > 1 && po7_parse_int(argv[1], &value)) ||
	     (argc > 2 && po7_parse_int(argv[2], &seconds)) ||
	     (argc > 3 && po7_parse_int(argv[3], &hz)) || argc > 4)) {
		fprintf(stderr,
			"usage: ledec [dump | <value 0-255> [seconds [hz]]]\n");
		return 1;
	}

	/* Strict: this tool writes, so only on the verified chip. */
	if (po7_ec_init("ledec", 1))
		return 1;

	if (dump) {
		printf("EC range 0x%02x-0x%02x, three times 300 ms apart:\n\n",
		       LED_FIRST, LED_LAST);
		for (i = 0; i < 3; i++) {
			dump_range(i == 0 ? "now:" : "later:");
			sleep_us(300000);
		}
		return 0;
	}

	if (value < 0 || value > 255) {
		fprintf(stderr, "ledec: value must be between 0 and 255\n");
		return 1;
	}
	if (seconds < 1 || seconds > 600) {
		fprintf(stderr, "ledec: duration must be between 1 and 600 s\n");
		return 1;
	}
	if (hz < 1 || hz > 5000) {
		fprintf(stderr, "ledec: rate must be between 1 and 5000 Hz\n");
		return 1;
	}

	for (i = LED_FIRST; i <= LED_LAST; i++)
		saved[i - LED_FIRST] = ec_read(i);
	saved_mirror = ec_read(LED_MIRROR);
	restore_armed = 1;

	signal(SIGINT, on_signal);
	signal(SIGTERM, on_signal);
	signal(SIGHUP, on_signal);

	printf("Saved:\n");
	dump_range("before:");

	printf("\nHolding 0x%02x-0x%02x at 0x%02x, %d Hz, %ds.\n",
	       LED_FIRST, LED_FIRST + LED_ZONES - 1, value, hz, seconds);
	printf("Watch the case: does the brightness stand still?\n\n");

	delay_us = 1000000u / (unsigned int)hz;
	ticks = hz * seconds;

	for (tick = 0; tick < ticks; tick++) {
		for (i = 0; i < LED_ZONES; i++)
			ec_write(LED_FIRST + i, value);
		sleep_us(delay_us);
	}

	dump_range("during:");

	printf("\nRestoring ...\n");
	restore();
	sleep_us(300000);
	dump_range("after:");

	printf("\nInterpretation:\n"
	       "  brightness froze   -> the zones hang off these registers\n"
	       "  still animating    -> 0xB0-0xB5 are status mirrors only,\n"
	       "                        the animation lives elsewhere\n");

	return 0;
}
