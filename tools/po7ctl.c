// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 arn-c0de <arn-c0de@protonmail.com>
/*
 * po7ctl - control utility for the Acer Predator Orion PO7-640.
 *
 * Talks to the predator_orion kernel module through its hwmon interface.
 * Fans can be addressed individually, as a list, or through user-defined
 * groups.
 *
 * Build: gcc -O2 -Wall -o po7ctl po7ctl.c
 */

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <limits.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define HWMON_ROOT	"/sys/class/hwmon"
#define DRIVER_NAME	"predator_orion"
#define CONFIG_DIR	"/etc/po7ctl"
#define CONFIG_FILE	CONFIG_DIR "/groups.conf"

#define MAX_FANS	4
#define MAX_ZONES	6
#define MAX_GROUPS	32
#define MAX_MEMBERS	16

/* Below this we require an explicit confirmation. */
#define LOW_SPEED_PERCENT	20

#define ARRAY_SIZE(a)	(sizeof(a) / sizeof((a)[0]))

enum domain { DOM_FAN, DOM_LED };

/*
 * Strict decimal parse. atoi() cannot report failure: it returns 0 for "abc",
 * accepts trailing rubbish like "20junk" and says nothing about overflow.
 * None of that is a basis for driving fans.
 *
 * Returns 0 and fills *out, or -1 when the text is not exactly one integer.
 */
static int parse_int(const char *text, int *out)
{
	char *end;
	long value;

	errno = 0;
	value = strtol(text, &end, 10);

	if (end == text || *end != '\0')
		return -1;
	if (errno == ERANGE || value < INT_MIN || value > INT_MAX)
		return -1;

	*out = (int)value;
	return 0;
}

/* Returns 0 on a known domain name, -1 otherwise. */
static int parse_domain(const char *text, enum domain *out)
{
	if (!strcmp(text, "fan")) {
		*out = DOM_FAN;
		return 0;
	}
	if (!strcmp(text, "led")) {
		*out = DOM_LED;
		return 0;
	}
	return -1;
}

struct group {
	char name[32];
	enum domain domain;
	int members[MAX_MEMBERS];
	int count;
};

static struct group groups[MAX_GROUPS];
static int group_count;
static char hwmon_path[320];

/* --- helpers --- */

static void die(const char *fmt, ...)
{
	va_list ap;

	va_start(ap, fmt);
	fprintf(stderr, "po7ctl: ");
	vfprintf(stderr, fmt, ap);
	fprintf(stderr, "\n");
	va_end(ap);
	exit(1);
}

static int read_sysfs(const char *path, long *out)
{
	FILE *f = fopen(path, "r");
	int ok;

	if (!f)
		return -1;
	ok = fscanf(f, "%ld", out) == 1;
	fclose(f);

	return ok ? 0 : -1;
}

static int write_sysfs(const char *path, long val)
{
	FILE *f = fopen(path, "w");

	if (!f)
		return -1;
	fprintf(f, "%ld\n", val);

	return fclose(f) ? -1 : 0;
}

static int attr_read(const char *attr, long *out)
{
	char path[512];

	snprintf(path, sizeof(path), "%s/%s", hwmon_path, attr);
	return read_sysfs(path, out);
}

static int attr_write(const char *attr, long val)
{
	char path[512];

	snprintf(path, sizeof(path), "%s/%s", hwmon_path, attr);
	return write_sysfs(path, val);
}

/* Locate the hwmon directory belonging to our driver. */
static void find_hwmon(void)
{
	struct dirent *e;
	DIR *d = opendir(HWMON_ROOT);

	if (!d)
		die("cannot read %s", HWMON_ROOT);

	while ((e = readdir(d))) {
		char path[512], name[64];
		FILE *f;

		if (e->d_name[0] == '.')
			continue;

		snprintf(path, sizeof(path), "%s/%s/name", HWMON_ROOT, e->d_name);
		f = fopen(path, "r");
		if (!f)
			continue;
		if (fscanf(f, "%63s", name) == 1 && !strcmp(name, DRIVER_NAME)) {
			snprintf(hwmon_path, sizeof(hwmon_path), "%s/%s",
				 HWMON_ROOT, e->d_name);
			fclose(f);
			closedir(d);
			return;
		}
		fclose(f);
	}
	closedir(d);

	die("driver '%s' not found.\n"
	    "       Load the module with:  sudo modprobe predator_orion\n"
	    "       or from the project directory:  sudo make load",
	    DRIVER_NAME);
}

/* --- group handling --- */

static void groups_load(void)
{
	char line[256];
	FILE *f = fopen(CONFIG_FILE, "r");

	if (!f)
		return;

	while (fgets(line, sizeof(line), f)) {
		struct group *g;
		char dom[8], name[32], members[160];
		char *tok, *save;
		int max_id;

		if (line[0] == '#' || line[0] == '\n')
			continue;
		if (sscanf(line, "%7s %31s %159s", dom, name, members) != 3)
			continue;
		if (group_count >= MAX_GROUPS)
			break;

		g = &groups[group_count];
		if (parse_domain(dom, &g->domain)) {
			fprintf(stderr,
				"po7ctl: %s: unknown group type '%s', line skipped\n",
				CONFIG_FILE, dom);
			continue;
		}
		snprintf(g->name, sizeof(g->name), "%s", name);
		g->count = 0;

		/*
		 * The config file is read with root privileges. Values from it
		 * get the same validation as command line input rather than
		 * being trusted.
		 */
		max_id = (g->domain == DOM_LED) ? MAX_ZONES : MAX_FANS;
		for (tok = strtok_r(members, ",", &save); tok;
		     tok = strtok_r(NULL, ",", &save)) {
			int id;

			if (g->count >= MAX_MEMBERS)
				break;
			if (parse_int(tok, &id) || id < 1 || id > max_id) {
				fprintf(stderr,
					"po7ctl: %s: group '%s' has invalid id '%s', skipped\n",
					CONFIG_FILE, g->name, tok);
				continue;
			}
			g->members[g->count++] = id;
		}

		if (g->count)
			group_count++;
	}
	fclose(f);
}

static void groups_save(void)
{
	FILE *f;
	int i, j;

	if (mkdir(CONFIG_DIR, 0755) && errno != EEXIST)
		die("cannot create %s: %s", CONFIG_DIR, strerror(errno));

	f = fopen(CONFIG_FILE, "w");
	if (!f)
		die("cannot write %s: %s - run as root?",
		    CONFIG_FILE, strerror(errno));

	fprintf(f, "# po7ctl groups. Format: <fan|led> <name> <id,id,...>\n");
	for (i = 0; i < group_count; i++) {
		fprintf(f, "%s %s ", groups[i].domain == DOM_LED ? "led" : "fan",
			groups[i].name);
		for (j = 0; j < groups[i].count; j++)
			fprintf(f, "%s%d", j ? "," : "", groups[i].members[j]);
		fprintf(f, "\n");
	}
	fclose(f);
}

static struct group *group_find(const char *name, enum domain dom)
{
	int i;

	for (i = 0; i < group_count; i++)
		if (groups[i].domain == dom && !strcmp(groups[i].name, name))
			return &groups[i];
	return NULL;
}

/*
 * Resolve a selector into a list of ids.
 * Accepted: "all", "2", "2,3", "@groupname"
 *
 * cap is the capacity of out and is checked throughout: the comma list comes
 * from the command line and can be arbitrarily long, while the destination
 * is a fixed-size array.
 */
static int resolve(const char *sel, enum domain dom, int *out, size_t cap,
		   int max_id)
{
	int n = 0;

	if (!strcmp(sel, "all")) {
		for (n = 0; n < max_id && (size_t)n < cap; n++)
			out[n] = n + 1;
		return n;
	}

	if (sel[0] == '@') {
		struct group *g = group_find(sel + 1, dom);
		int i;

		if (!g)
			die("no group '%s'. List them with: po7ctl group list",
			    sel + 1);
		for (i = 0; i < g->count && (size_t)n < cap; i++)
			out[n++] = g->members[i];
		return n;
	}

	{
		char buf[160], *tok, *save;

		snprintf(buf, sizeof(buf), "%s", sel);
		for (tok = strtok_r(buf, ",", &save); tok;
		     tok = strtok_r(NULL, ",", &save)) {
			int id;

			if (parse_int(tok, &id) || id < 1 || id > max_id)
				die("invalid id '%s' - allowed range is 1 to %d",
				    tok, max_id);
			if ((size_t)n >= cap)
				die("too many ids in selector (max %zu)", cap);
			out[n++] = id;
		}
	}

	return n;
}

/* --- commands --- */

static void cmd_status(void)
{
	int i;

	printf("Fans\n");
	printf("  Channel  Speed        PWM   Mode\n");

	for (i = 1; i <= MAX_FANS; i++) {
		char attr[32];
		long rpm = -1, pwm = 0, mode = 0;

		snprintf(attr, sizeof(attr), "fan%d_input", i);
		if (attr_read(attr, &rpm))
			rpm = -1;

		snprintf(attr, sizeof(attr), "pwm%d", i);
		if (attr_read(attr, &pwm))
			continue;

		snprintf(attr, sizeof(attr), "pwm%d_enable", i);
		attr_read(attr, &mode);

		printf("  %-8d ", i);
		if (rpm < 0)
			printf("%-12s", "-");
		else
			printf("%5ld rpm    ", rpm);
		printf("%3ld%%   %s\n", (pwm * 100) / 255,
		       mode == 1 ? "manual" : "firmware");
	}

	printf("\nTemperatures\n ");
	for (i = 1; i <= 4; i++) {
		char attr[32];
		long t;

		snprintf(attr, sizeof(attr), "temp%d_input", i);
		if (!attr_read(attr, &t))
			printf(" T%d=%ld C", i, t / 1000);
	}
	printf("\n");

	if (group_count) {
		printf("\nGroups\n");
		for (i = 0; i < group_count; i++) {
			int j;

			printf("  %-12s %s  ", groups[i].name,
			       groups[i].domain == DOM_LED ? "led" : "fan");
			for (j = 0; j < groups[i].count; j++)
				printf("%s%d", j ? "," : "", groups[i].members[j]);
			printf("\n");
		}
	}
}

static void cmd_fan(int argc, char **argv)
{
	int ids[MAX_MEMBERS * 2], n, i, percent, force = 0;
	const char *sel, *value;

	if (argc < 2)
		die("usage: po7ctl fan <selector> <percent|auto> [--force]");

	sel = argv[0];
	value = argv[1];
	for (i = 2; i < argc; i++)
		if (!strcmp(argv[i], "--force"))
			force = 1;

	n = resolve(sel, DOM_FAN, ids, ARRAY_SIZE(ids), MAX_FANS);

	if (!strcmp(value, "auto")) {
		for (i = 0; i < n; i++) {
			char attr[32];

			snprintf(attr, sizeof(attr), "pwm%d_enable", ids[i]);
			if (attr_write(attr, 2))
				die("channel %d: %s", ids[i], strerror(errno));
			printf("channel %d -> firmware control\n", ids[i]);
		}
		return;
	}

	if (!isdigit((unsigned char)value[0]))
		die("'%s' is neither a percentage nor 'auto'", value);

	if (parse_int(value, &percent) || percent < 0 || percent > 100)
		die("percentage must be a whole number between 0 and 100");

	if (percent < LOW_SPEED_PERCENT && !force)
		die("%d%% is very low and may cause overheating.\n"
		    "       Use --force to set it anyway.", percent);

	for (i = 0; i < n; i++) {
		char attr[32];
		long pwm = (percent * 255) / 100;

		snprintf(attr, sizeof(attr), "pwm%d", ids[i]);
		if (attr_write(attr, pwm))
			die("channel %d: %s", ids[i], strerror(errno));
		printf("channel %d -> %d%% (PWM %ld)\n", ids[i], percent, pwm);
	}
}

static void cmd_group(int argc, char **argv)
{
	if (argc < 1)
		die("usage: po7ctl group <add|rm|list> ...");

	if (!strcmp(argv[0], "list")) {
		int i, j;

		if (!group_count) {
			printf("No groups defined.\n"
			       "Create one with:  po7ctl group add fan front 2,3\n");
			return;
		}
		for (i = 0; i < group_count; i++) {
			printf("%-12s %-4s ", groups[i].name,
			       groups[i].domain == DOM_LED ? "led" : "fan");
			for (j = 0; j < groups[i].count; j++)
				printf("%s%d", j ? "," : "", groups[i].members[j]);
			printf("\n");
		}
		return;
	}

	if (!strcmp(argv[0], "add")) {
		struct group *g;
		enum domain dom;
		char buf[160], *tok, *save;
		int max_id;

		if (argc != 4)
			die("usage: po7ctl group add <fan|led> <name> <id,id,...>");

		if (parse_domain(argv[1], &dom))
			die("group type must be 'fan' or 'led', not '%s'", argv[1]);
		max_id = (dom == DOM_LED) ? MAX_ZONES : MAX_FANS;

		if (argv[2][0] == '@')
			die("give the group name without '@' - the @ is only used when referencing it");

		g = group_find(argv[2], dom);
		if (!g) {
			if (group_count >= MAX_GROUPS)
				die("too many groups (max %d)", MAX_GROUPS);
			g = &groups[group_count++];
			snprintf(g->name, sizeof(g->name), "%s", argv[2]);
			g->domain = dom;
		}
		g->count = 0;

		snprintf(buf, sizeof(buf), "%s", argv[3]);
		for (tok = strtok_r(buf, ",", &save); tok;
		     tok = strtok_r(NULL, ",", &save)) {
			int id;

			if (parse_int(tok, &id) || id < 1 || id > max_id)
				die("invalid id '%s' - allowed range is 1 to %d",
				    tok, max_id);
			if (g->count >= MAX_MEMBERS)
				die("too many members (max %d)", MAX_MEMBERS);
			g->members[g->count++] = id;
		}

		groups_save();
		printf("group '%s' saved. Reference it as @%s\n", g->name, g->name);
		return;
	}

	if (!strcmp(argv[0], "rm")) {
		int i;

		if (argc != 2)
			die("usage: po7ctl group rm <name>");

		for (i = 0; i < group_count; i++) {
			if (strcmp(groups[i].name, argv[1]))
				continue;
			memmove(&groups[i], &groups[i + 1],
				(group_count - i - 1) * sizeof(groups[0]));
			group_count--;
			groups_save();
			printf("group '%s' deleted.\n", argv[1]);
			return;
		}
		die("no group '%s'", argv[1]);
	}

	die("unknown subcommand '%s'", argv[0]);
}

static void usage(void)
{
	printf(
"po7ctl - control utility for the Acer Predator Orion PO7-640\n"
"\n"
"Overview\n"
"  po7ctl status                      speeds, PWM, temperatures, groups\n"
"\n"
"Fans\n"
"  po7ctl fan <selector> <percent>    set a fixed speed\n"
"  po7ctl fan <selector> auto         hand control back to the firmware\n"
"\n"
"  Selector:  all          every channel\n"
"             2            one channel\n"
"             2,3          several channels\n"
"             @name        a group\n"
"\n"
"Groups\n"
"  po7ctl group add fan <name> <id,id,...>\n"
"  po7ctl group add led <name> <id,id,...>\n"
"  po7ctl group rm <name>\n"
"  po7ctl group list\n"
"\n"
"Examples\n"
"  po7ctl group add fan front 2,3     combine channels 2 and 3 as 'front'\n"
"  po7ctl fan @front 60               both to 60%%\n"
"  po7ctl fan all auto                everything back to firmware control\n"
"\n"
"Notes\n"
"  Values below %d%% require --force so cooling is not throttled by accident.\n"
"\n"
"  In manual mode the driver rewrites the value every 250 ms, because the\n"
"  firmware would otherwise walk it back. If the module is unloaded or\n"
"  crashes, the firmware resumes control on its own.\n"
"\n"
"  LED control: see po7cc or research/led/po7-led.sh\n",
	LOW_SPEED_PERCENT);
}

int main(int argc, char **argv)
{
	if (argc < 2 || !strcmp(argv[1], "-h") || !strcmp(argv[1], "--help")) {
		usage();
		return 0;
	}

	groups_load();

	/* 'group' does not need the kernel module. */
	if (!strcmp(argv[1], "group")) {
		cmd_group(argc - 2, argv + 2);
		return 0;
	}

	find_hwmon();

	if (!strcmp(argv[1], "status"))
		cmd_status();
	else if (!strcmp(argv[1], "fan"))
		cmd_fan(argc - 2, argv + 2);
	else
		die("unknown command '%s'. Help: po7ctl --help", argv[1]);

	return 0;
}
