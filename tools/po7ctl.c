// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 arn-c0de <arn-c0de@protonmail.com>
/*
 * po7ctl - control utility for the Acer Predator Orion PO7-640.
 *
 * Talks to the predator_orion kernel module through its hwmon interface.
 * Fans can be addressed individually, as a list, or through user-defined
 * groups.
 *
 * Build: make -C tools
 */

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define HWMON_ROOT	"/sys/class/hwmon"
#define DRIVER_NAME	"predator_orion"
/* Overridable at build time so the group handling can be tested unprivileged. */
#ifndef CONFIG_DIR
#define CONFIG_DIR	"/etc/po7ctl"
#endif
#define CONFIG_FILE	CONFIG_DIR "/groups.conf"

#define MAX_FANS	4
#define MAX_ZONES	6
#define MAX_TEMPS	4
#define MAX_GROUPS	32
#define MAX_MEMBERS	16
#define MAX_NAME	32	/* including the terminator */
#define MAX_SELECTOR	160

/* Below this we require an explicit confirmation. */
#define LOW_SPEED_PERCENT	20

#define ARRAY_SIZE(a)	(sizeof(a) / sizeof((a)[0]))

enum domain { DOM_FAN, DOM_LED };

/* What a group can hold: its keyword in the config file and the id range. */
static const struct {
	const char *name;
	int max_id;
} domains[] = {
	[DOM_FAN] = { "fan", MAX_FANS },
	[DOM_LED] = { "led", MAX_ZONES },
};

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
	size_t i;

	for (i = 0; i < ARRAY_SIZE(domains); i++) {
		if (!strcmp(text, domains[i].name)) {
			*out = (enum domain)i;
			return 0;
		}
	}
	return -1;
}

/*
 * Percent and the 8-bit duty the driver takes, rounded to nearest in both
 * directions. Truncating instead loses a step on every round trip - 50 %
 * became PWM 127, which read back as 49 %.
 */
static long percent_to_pwm(int percent)
{
	return (percent * 255L + 50) / 100;
}

static long pwm_to_percent(long pwm)
{
	return (pwm * 100 + 127) / 255;
}

/*
 * Group names end up in a whitespace-separated config file and are matched
 * against "@name" selectors, so they are limited to characters that survive
 * both. Anything else would be written out as a line that reads back as a
 * different group, or not at all.
 */
static int valid_group_name(const char *name)
{
	size_t i, len = strlen(name);

	if (len == 0 || len >= MAX_NAME)
		return 0;
	for (i = 0; i < len; i++) {
		unsigned char c = (unsigned char)name[i];

		if (!isalnum(c) && c != '_' && c != '-' && c != '.')
			return 0;
	}
	return 1;
}

struct group {
	char name[MAX_NAME];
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

/*
 * Per-channel attributes of our hwmon device, named <kind><channel><suffix>:
 * "pwm", 2, "_enable" is pwm2_enable.
 */
static void attr_path(char *path, size_t size, const char *kind, int channel,
		      const char *suffix)
{
	snprintf(path, size, "%s/%s%d%s", hwmon_path, kind, channel, suffix);
}

static int attr_read(const char *kind, int channel, const char *suffix, long *out)
{
	char path[512];

	attr_path(path, sizeof(path), kind, channel, suffix);
	return read_sysfs(path, out);
}

static int attr_write(const char *kind, int channel, const char *suffix, long val)
{
	char path[512];

	attr_path(path, sizeof(path), kind, channel, suffix);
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

/*
 * Walks a comma-separated id list in place, strtok_r style: pass the list on
 * the first call and NULL afterwards. Returns the token, or NULL at the end.
 * *id is the number, or 0 when the token is not an id within 1..max_id - no
 * valid id is 0.
 */
static const char *next_id(char *list, char **save, int max_id, int *id)
{
	const char *tok = strtok_r(list, ",", save);

	if (tok && (parse_int(tok, id) || *id < 1 || *id > max_id))
		*id = 0;
	return tok;
}

/* "2,3,4" and a newline. */
static void print_members(FILE *f, const struct group *g)
{
	int i;

	for (i = 0; i < g->count; i++)
		fprintf(f, "%s%d", i ? "," : "", g->members[i]);
	fprintf(f, "\n");
}

static void groups_load(void)
{
	char line[256];
	FILE *f = fopen(CONFIG_FILE, "r");

	if (!f)
		return;

	while (fgets(line, sizeof(line), f)) {
		struct group *g;
		char dom[8], name[MAX_NAME], members[MAX_SELECTOR];
		const char *tok;
		char *save;
		int id;

		/*
		 * A line that does not fit is dropped as a whole. Parsing the
		 * first part and then the remainder as a line of its own would
		 * turn one malformed entry into two different ones.
		 */
		if (!strchr(line, '\n') && !feof(f)) {
			int c;

			while ((c = fgetc(f)) != EOF && c != '\n')
				;
			fprintf(stderr, "po7ctl: %s: overlong line skipped\n",
				CONFIG_FILE);
			continue;
		}

		if (line[0] == '#' || line[0] == '\n')
			continue;
		if (sscanf(line, "%7s %31s %159s", dom, name, members) != 3)
			continue;
		if (group_count >= MAX_GROUPS) {
			fprintf(stderr,
				"po7ctl: %s: more than %d groups, rest ignored\n",
				CONFIG_FILE, MAX_GROUPS);
			break;
		}
		if (!valid_group_name(name)) {
			fprintf(stderr,
				"po7ctl: %s: invalid group name '%s', line skipped\n",
				CONFIG_FILE, name);
			continue;
		}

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
		for (tok = next_id(members, &save, domains[g->domain].max_id, &id);
		     tok;
		     tok = next_id(NULL, &save, domains[g->domain].max_id, &id)) {
			if (g->count >= MAX_MEMBERS)
				break;
			if (!id) {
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

/*
 * Written to a temporary file and renamed into place, so a failed or
 * interrupted write leaves the previous file intact instead of a truncated
 * one. O_EXCL | O_NOFOLLOW: this runs as root, and the temporary name must
 * not be something that already exists or points elsewhere.
 */
static void groups_save(void)
{
	static const char tmp[] = CONFIG_FILE ".tmp";
	FILE *f;
	int fd, i, failed;

	if (mkdir(CONFIG_DIR, 0755) && errno != EEXIST)
		die("cannot create %s: %s - run as root?",
		    CONFIG_DIR, strerror(errno));

	if (unlink(tmp) && errno != ENOENT)
		die("cannot replace %s: %s - run as root?", tmp, strerror(errno));

	fd = open(tmp, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0644);
	if (fd < 0)
		die("cannot write %s: %s - run as root?", tmp, strerror(errno));

	f = fdopen(fd, "w");
	if (!f) {
		int err = errno;

		close(fd);
		unlink(tmp);
		die("cannot write %s: %s", tmp, strerror(err));
	}

	fprintf(f, "# po7ctl groups. Format: <fan|led> <name> <id,id,...>\n");
	for (i = 0; i < group_count; i++) {
		fprintf(f, "%s %s ", domains[groups[i].domain].name, groups[i].name);
		print_members(f, &groups[i]);
	}

	failed = fflush(f) || ferror(f) || fsync(fd);
	if (fclose(f))
		failed = 1;
	if (!failed && rename(tmp, CONFIG_FILE))
		failed = 1;
	if (failed) {
		int err = errno;

		unlink(tmp);
		die("cannot write %s: %s", CONFIG_FILE, strerror(err));
	}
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
 * Parse "2,3,4" into out. Every id has to be within 1..max_id; the list must
 * hold at least one id and fit both the scratch buffer and the destination.
 * A list cut short at either limit would silently address fewer channels
 * than were asked for, so all of these are errors rather than truncations.
 */
static int parse_id_list(const char *list, int *out, size_t cap, int max_id)
{
	char buf[MAX_SELECTOR], *save;
	const char *tok;
	int n = 0, id;

	if (strlen(list) >= sizeof(buf))
		die("id list is too long");

	snprintf(buf, sizeof(buf), "%s", list);
	for (tok = next_id(buf, &save, max_id, &id); tok;
	     tok = next_id(NULL, &save, max_id, &id)) {
		if (!id)
			die("invalid id '%s' - allowed range is 1 to %d",
			    tok, max_id);
		if ((size_t)n >= cap)
			die("too many ids (max %zu)", cap);
		out[n++] = id;
	}

	if (!n)
		die("'%s' names no id", list);

	return n;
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

	return parse_id_list(sel, out, cap, max_id);
}

/* --- commands --- */

static void cmd_status(int argc, char **argv)
{
	int i;

	(void)argc;
	(void)argv;

	printf("Fans\n");
	printf("  Channel  Speed        PWM   Mode\n");

	for (i = 1; i <= MAX_FANS; i++) {
		long rpm = -1, pwm = 0, mode = 0;

		if (attr_read("fan", i, "_input", &rpm))
			rpm = -1;
		if (attr_read("pwm", i, "", &pwm))
			continue;
		if (attr_read("pwm", i, "_enable", &mode))
			mode = 0;

		printf("  %-8d ", i);
		if (rpm < 0)
			printf("%-12s", "-");
		else
			printf("%5ld rpm    ", rpm);
		printf("%3ld%%   %s\n", pwm_to_percent(pwm),
		       mode == 1 ? "manual" : mode == 2 ? "firmware" : "?");
	}

	printf("\nTemperatures\n ");
	for (i = 1; i <= MAX_TEMPS; i++) {
		long t;

		if (!attr_read("temp", i, "_input", &t))
			printf(" T%d=%ld C", i, t / 1000);
	}
	printf("\n");

	if (group_count) {
		printf("\nGroups\n");
		for (i = 0; i < group_count; i++) {
			printf("  %-12s %s  ", groups[i].name,
			       domains[groups[i].domain].name);
			print_members(stdout, &groups[i]);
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
	for (i = 2; i < argc; i++) {
		if (strcmp(argv[i], "--force"))
			die("unexpected argument '%s'", argv[i]);
		force = 1;
	}

	n = resolve(sel, DOM_FAN, ids, ARRAY_SIZE(ids), MAX_FANS);

	if (!strcmp(value, "auto")) {
		for (i = 0; i < n; i++) {
			if (attr_write("pwm", ids[i], "_enable", 2))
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
		long pwm = percent_to_pwm(percent);

		if (attr_write("pwm", ids[i], "", pwm))
			die("channel %d: %s", ids[i], strerror(errno));
		printf("channel %d -> %d%% (PWM %ld)\n", ids[i], percent, pwm);
	}
}

/* argc and argv start at the subcommand: "add", "rm" or "list". */
static void group_list(void)
{
	int i;

	if (!group_count) {
		printf("No groups defined.\n"
		       "Create one with:  po7ctl group add fan front 2,3\n");
		return;
	}
	for (i = 0; i < group_count; i++) {
		printf("%-12s %-4s ", groups[i].name,
		       domains[groups[i].domain].name);
		print_members(stdout, &groups[i]);
	}
}

static void group_add(int argc, char **argv)
{
	struct group *g;
	enum domain dom;
	int ids[MAX_MEMBERS], n, max_id;

	if (argc != 4)
		die("usage: po7ctl group add <fan|led> <name> <id,id,...>");

	if (parse_domain(argv[1], &dom))
		die("group type must be 'fan' or 'led', not '%s'", argv[1]);
	max_id = domains[dom].max_id;

	if (argv[2][0] == '@')
		die("give the group name without '@' - the @ is only used when referencing it");
	if (!valid_group_name(argv[2]))
		die("group name must be 1 to %d characters from A-Z a-z 0-9 . _ -",
		    MAX_NAME - 1);

	/* Validated in full before anything is changed. */
	n = parse_id_list(argv[3], ids, ARRAY_SIZE(ids), max_id);

	g = group_find(argv[2], dom);
	if (!g) {
		if (group_count >= MAX_GROUPS)
			die("too many groups (max %d)", MAX_GROUPS);
		g = &groups[group_count++];
		snprintf(g->name, sizeof(g->name), "%s", argv[2]);
		g->domain = dom;
	}
	memcpy(g->members, ids, n * sizeof(ids[0]));
	g->count = n;

	groups_save();
	printf("group '%s' saved. Reference it as @%s\n", g->name, g->name);
}

static void group_rm(int argc, char **argv)
{
	int i, kept = 0;

	if (argc != 2)
		die("usage: po7ctl group rm <name>");

	/*
	 * A fan group and an LED group may share a name, and rm takes
	 * no type, so it removes both rather than whichever happens to
	 * come first in the file.
	 */
	for (i = 0; i < group_count; i++)
		if (strcmp(groups[i].name, argv[1]))
			groups[kept++] = groups[i];

	if (kept == group_count)
		die("no group '%s'", argv[1]);

	group_count = kept;
	groups_save();
	printf("group '%s' deleted.\n", argv[1]);
}

static void cmd_group(int argc, char **argv)
{
	if (argc < 1)
		die("usage: po7ctl group <add|rm|list> ...");

	if (!strcmp(argv[0], "list"))
		group_list();
	else if (!strcmp(argv[0], "add"))
		group_add(argc, argv);
	else if (!strcmp(argv[0], "rm"))
		group_rm(argc, argv);
	else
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

static const struct {
	const char *name;
	void (*run)(int argc, char **argv);
	int needs_driver;	/* 'group' works without the kernel module */
} commands[] = {
	{ "status", cmd_status, 1 },
	{ "fan",    cmd_fan,    1 },
	{ "group",  cmd_group,  0 },
};

int main(int argc, char **argv)
{
	size_t i;

	if (argc < 2 || !strcmp(argv[1], "-h") || !strcmp(argv[1], "--help")) {
		usage();
		return 0;
	}

	for (i = 0; i < ARRAY_SIZE(commands); i++)
		if (!strcmp(argv[1], commands[i].name))
			break;
	if (i == ARRAY_SIZE(commands))
		die("unknown command '%s'. Help: po7ctl --help", argv[1]);

	groups_load();
	if (commands[i].needs_driver)
		find_hwmon();

	commands[i].run(argc - 2, argv + 2);
	return 0;
}
