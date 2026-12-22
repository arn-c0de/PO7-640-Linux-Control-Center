// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 arn-c0de <arn-c0de@protonmail.com>
/*
 * po7probe - exploration of the Acer WMI interfaces on the Predator Orion
 *            PO7-640.
 *
 * Research instrument, not part of the driver. Two modes:
 *
 *  1. An automatic read sweep on load (get methods only).
 *  2. Interactive calls through debugfs, so experiments need no rebuild:
 *
 *       echo "4 4 01000000" > /sys/kernel/debug/po7probe/call
 *       cat /sys/kernel/debug/po7probe/call
 *
 *     Format: <method-id> <input-length> <hex payload, little endian>
 *
 * One file per interface: call, call_apge, call_wmbe.
 *
 * Everything is gated behind allow_write=1 except the read methods of the
 * mapped gaming interface, because the semantics of the other interfaces are
 * unknown.
 *
 * Method signatures from the firmware BMOF (class AcerGamingFunction,
 * guid 7A4DDFE7-5B5D-40B4-8595-4408E0CC7F56):
 *
 *   1  GetGamingSysInfo       (in u32 -> out u64)
 *   2  SetGamingSysConfig     (in u64 -> out u32)      WRITES
 *   3  GetGamingSysConfig     (in u32 -> out u64)
 *   4  GetLightingPatternArea (in u32 -> out u32)
 *   5  SetGamingLedBehavior   (in u64 + u16 -> out u64) WRITES
 *   6  GetGamingLedBehavior   (in u64 -> out u64)
 *   7  SetGamingRgbSetting    (in u64 -> out u32)      WRITES
 *   8  GetGamingRgbSetting    (in u32 -> out u64)
 */

#include <linux/acpi.h>
#include <linux/debugfs.h>
/* hex2bin() lived in linux/kernel.h until it was split out into its own
 * header; include that where it exists so the module builds on both. */
#if __has_include(<linux/hex.h>)
#include <linux/hex.h>
#else
#include <linux/kernel.h>
#endif
#include <linux/dmi.h>
#include <linux/slab.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/string.h>
#include <linux/wmi.h>

#define ACER_GAMING_GUID	"7A4DDFE7-5B5D-40B4-8595-4408E0CC7F56"
#define ACER_APGE_GUID		"61EF69EA-865C-4BC3-A502-A0DEBA0CB531"
#define ACER_WMBE_GUID		"C52E7779-B104-FD4B-843C-61E7F77B6CC9"
#define ACER_BIOSSET_GUID	"F75F5666-B8B3-4A5D-A91C-7488F62E5637"
#define ACER_UTILITY_GUID	"FE1DBBDA-3014-4856-870C-5B3A744BF341"
#define ACER_BIOSCFG_GUID	"4BB53443-488A-430D-A25C-874660E23BDD"

#define PO7_MAX_IN		64

/*
 * The BIOS settings blobs are the reason this is large:
 * AcerBiosConfigurationTool.GetBiosOptions returns uint8 Data[2048], and
 * UtilityFunction.GetBIOSSettings can return far more.
 */
#define PO7_MAX_OUT		4096
#define PO7_TEXT_LEN		(3 * PO7_MAX_OUT + 64)

/*
 * Three interfaces on the same board. The gaming GUID is mapped; APGe and
 * WMBE were added because the LED animation demonstrably does not run
 * through the zone methods.
 */
enum po7_iface {
	PO7_GAMING, PO7_APGE, PO7_WMBE,
	PO7_BIOSSET, PO7_UTILITY, PO7_BIOSCFG,
	PO7_NUM_IFACES
};

static const char * const po7_iface_name[PO7_NUM_IFACES] = {
	"gaming", "apge", "wmbe", "biosset", "utility", "bioscfg"
};

static bool allow_write;
module_param(allow_write, bool, 0444);
MODULE_PARM_DESC(allow_write,
		 "allow everything but the gaming read methods (1/3/4/6/8)");

/* The boot installation needs LED control, not access to every BIOS method. */
static bool led_only;
module_param(led_only, bool, 0444);
MODULE_PARM_DESC(led_only, "restrict calls to known gaming LED methods and lengths");

static bool sweep;
module_param(sweep, bool, 0444);
MODULE_PARM_DESC(sweep, "run a read sweep on load");

static bool ignore_dmi;
module_param(ignore_dmi, bool, 0444);
MODULE_PARM_DESC(ignore_dmi,
		 "load on boards other than the PO7-640 (dangerous)");

/*
 * The gaming GUID is not specific to this board: Predator laptops expose the
 * same one with a different method mapping, where these IDs mean other
 * things. Calling them there would send commands with the wrong meaning to
 * the BIOS SMM handler, so the board is checked as well as the GUID.
 */
static const struct dmi_system_id po7_dmi_table[] = {
	{
		.matches = {
			DMI_MATCH(DMI_SYS_VENDOR, "Acer"),
			DMI_MATCH(DMI_PRODUCT_NAME, "Predator PO7-640"),
		},
	},
	{ }
};
MODULE_DEVICE_TABLE(dmi, po7_dmi_table);

static struct wmi_device *po7_wdev[PO7_NUM_IFACES];
static struct dentry *po7_debugfs;
static DEFINE_MUTEX(po7_lock);

/*
 * Result of the last debugfs call, per interface. Allocated on demand
 * because a full BIOS options blob does not belong on the stack or in BSS
 * six times over.
 */
static char *po7_last[PO7_NUM_IFACES];
static struct dentry *po7_file[PO7_NUM_IFACES];

/*
 * The read methods of the gaming interface, and the only ones reachable
 * without allow_write=1.
 *
 * This is a whitelist on purpose. Listing the known writers instead would
 * let every unmapped method ID through, and whether an ID this driver has
 * never seen writes to the firmware is exactly what is not known.
 */
static bool po7_is_read_method(u32 id)
{
	return id == 1 || id == 3 || id == 4 || id == 6 || id == 8;
}

static bool po7_is_led_call(enum po7_iface iface, u32 id, unsigned int len)
{
	if (iface != PO7_GAMING)
		return false;

	switch (id) {
	case 1:
	case 3:
	case 4:
	case 8:
		return len == 4;
	case 5:
		return len == 10;
	case 6:
	case 7:
		return len == 8;
	default:
		return false;
	}
}

/*
 * Invoke a method. out/out_len take the raw response bytes, *out_len is set
 * to the actual length.
 *
 * Returns 0 on success, -EOPNOTSUPP when the firmware hands back an Integer
 * instead of a Buffer, which is the default branch and means the method is
 * not implemented.
 */
static int po7_call(enum po7_iface iface, u32 method_id,
		    const void *in_data, size_t in_len,
		    u8 *out, size_t *out_len)
{
	struct acpi_buffer in = { in_len, (void *)in_data };
	struct acpi_buffer buf = { ACPI_ALLOCATE_BUFFER, NULL };
	union acpi_object *obj;
	acpi_status status;
	int ret = 0;

	if (!po7_wdev[iface])
		return -ENODEV;

	status = wmidev_evaluate_method(po7_wdev[iface], 0, method_id, &in, &buf);
	if (ACPI_FAILURE(status))
		return -EIO;

	obj = buf.pointer;
	if (!obj) {
		*out_len = 0;
		return -ENODATA;
	}

	if (obj->type != ACPI_TYPE_BUFFER) {
		ret = (obj->type == ACPI_TYPE_INTEGER) ? -EOPNOTSUPP : -EPROTO;
		*out_len = 0;
		goto out_free;
	}
	if (obj->buffer.length && !obj->buffer.pointer) {
		ret = -EPROTO;
		*out_len = 0;
		goto out_free;
	}

	*out_len = min_t(size_t, obj->buffer.length, *out_len);
	memcpy(out, obj->buffer.pointer, *out_len);

out_free:
	kfree(buf.pointer);
	return ret;
}

/* Format raw bytes as "00 ff 87 03". */
static int po7_fmt(char *dst, size_t dst_len, const u8 *src, size_t src_len)
{
	int n = 0;
	size_t i;

	for (i = 0; i < src_len && n + 4 < (int)dst_len; i++)
		n += scnprintf(dst + n, dst_len - n, "%02x%s",
			       src[i], (i + 1 < src_len) ? " " : "");
	return n;
}

/*
 * Scratch space for the sweep. PO7_MAX_OUT raw bytes plus their hex
 * rendering come to 16 KiB, which is the entire kernel stack on x86_64, so
 * this lives on the heap and is carried through the sweep loops.
 */
struct po7_scratch {
	u8 out[PO7_MAX_OUT];
	char hex[3 * PO7_MAX_OUT];
};

/*
 * Call a get method with an index and report the result. Returns true when
 * the answer looked valid.
 *
 * The firmware signals an invalid parameter by echoing the input back
 * unchanged, which is detected here.
 */
static bool po7_probe_index(struct po7_scratch *scratch, u32 method_id,
			    u64 arg, size_t in_len)
{
	u8 *out = scratch->out;
	size_t out_len = sizeof(scratch->out);
	u64 echo = 0;
	int ret;

	memset(out, 0, sizeof(scratch->out));

	scoped_guard(mutex, &po7_lock)
		ret = po7_call(PO7_GAMING, method_id, &arg, in_len, out, &out_len);
	if (ret == -EOPNOTSUPP) {
		pr_info("po7probe:   in=0x%llx -> method not implemented\n", arg);
		return false;
	}
	if (ret) {
		pr_info("po7probe:   in=0x%llx -> error %d\n", arg, ret);
		return false;
	}

	memcpy(&echo, out, min(out_len, sizeof(echo)));
	if (echo == arg && arg != 0) {
		/* Echo means invalid index; do not log it. */
		return false;
	}

	po7_fmt(scratch->hex, sizeof(scratch->hex), out, out_len);
	pr_info("po7probe:   in=0x%llx -> len=%zu [%s]\n",
		arg, out_len, scratch->hex);
	return true;
}

static void po7_sweep_method(struct po7_scratch *scratch, u32 method_id,
			     const char *name, size_t in_len, u32 upto)
{
	unsigned int found = 0;
	u32 i;

	pr_info("po7probe: ==== method %u (%s) ====\n", method_id, name);

	for (i = 0; i <= upto; i++)
		if (po7_probe_index(scratch, method_id, i, in_len))
			found++;

	/* The index might also live in the second or third byte. */
	for (i = 1; i < 16; i++) {
		if (po7_probe_index(scratch, method_id, (u64)i << 8, in_len))
			found++;
		if (po7_probe_index(scratch, method_id, (u64)i << 16, in_len))
			found++;
	}

	pr_info("po7probe:   -> %u valid answers\n", found);
}

static void po7_run_sweep(void)
{
	struct po7_scratch *scratch;

	scratch = kvzalloc(sizeof(*scratch), GFP_KERNEL);
	if (!scratch) {
		pr_warn("po7probe: no memory for the sweep buffer, skipping\n");
		return;
	}

	pr_info("po7probe: starting read sweep\n");
	po7_sweep_method(scratch, 1, "GetGamingSysInfo",       4, 0x0f);
	po7_sweep_method(scratch, 3, "GetGamingSysConfig",     4, 0x3f);
	po7_sweep_method(scratch, 4, "GetLightingPatternArea", 4, 0x40);
	po7_sweep_method(scratch, 6, "GetGamingLedBehavior",   8, 0x40);
	po7_sweep_method(scratch, 8, "GetGamingRgbSetting",    4, 0x40);
	pr_info("po7probe: sweep finished\n");

	kvfree(scratch);
}

/*
 * debugfs interface: "<method> <input-length> <hex>"
 * Example: echo "4 4 01000000" > /sys/kernel/debug/po7probe/call
 */
static ssize_t po7_call_write(struct file *file, const char __user *ubuf,
			      size_t count, loff_t *ppos)
{
	u8 in[PO7_MAX_IN] = { };
	u8 *out;
	size_t out_len = PO7_MAX_OUT;
	char kbuf[256];
	unsigned int method_id, in_len;
	enum po7_iface iface;
	char *p, *tok = NULL;
	size_t parsed = 0;
	int ret;

	if (count >= sizeof(kbuf))
		return -EINVAL;
	if (copy_from_user(kbuf, ubuf, count))
		return -EFAULT;
	kbuf[count] = '\0';

	p = kbuf;
	tok = strsep(&p, " \t\n");
	if (!tok || kstrtouint(tok, 0, &method_id))
		return -EINVAL;

	tok = strsep(&p, " \t\n");
	if (!tok || kstrtouint(tok, 0, &in_len) || in_len > PO7_MAX_IN)
		return -EINVAL;

	/* Read the hex payload; missing bytes stay zero. */
	while (p && parsed < in_len) {
		u8 byte;

		tok = strsep(&p, " \t\n");
		if (!tok || !*tok)
			continue;
		while (*tok && parsed < in_len) {
			char pair[3] = { tok[0], tok[1], '\0' };

			if (!tok[1] || hex2bin(&byte, pair, 1))
				return -EINVAL;
			in[parsed++] = byte;
			tok += 2;
		}
	}

	/* Which interface - carried as an index in the debugfs private data. */
	iface = (enum po7_iface)(uintptr_t)file->f_inode->i_private;
	if (iface >= PO7_NUM_IFACES)
		return -EINVAL;
	if (led_only && !po7_is_led_call(iface, method_id, in_len))
		return -EPERM;
	if (led_only) {
		if (parsed != in_len || (tok && *tok))
			return -EINVAL;
		while (p && *p) {
			if (*p != ' ' && *p != '\t' && *p != '\n')
				return -EINVAL;
			p++;
		}
	}

	/*
	 * The write gate is relaxed only for the mapped gaming interface. The
	 * semantics of APGe and WMBE are unknown, so every call there stays
	 * blocked unless allow_write is set.
	 */
	if (!allow_write &&
	    !(iface == PO7_GAMING && po7_is_read_method(method_id))) {
		pr_warn("po7probe: %s method %u blocked, load with allow_write=1\n",
			po7_iface_name[iface], method_id);
		return -EPERM;
	}

	out = kzalloc(PO7_MAX_OUT, GFP_KERNEL);
	if (!out)
		return -ENOMEM;

	guard(mutex)(&po7_lock);

	ret = po7_call(iface, method_id, in, in_len, out, &out_len);
	if (ret) {
		scnprintf(po7_last[iface], PO7_TEXT_LEN,
			  "%s method=%u error=%d\n",
			  po7_iface_name[iface], method_id, ret);
		kfree(out);
		return ret;
	}

	{
		int n = scnprintf(po7_last[iface], PO7_TEXT_LEN,
				  "%s method=%u len=%zu out=",
				  po7_iface_name[iface], method_id, out_len);

		po7_fmt(po7_last[iface] + n, PO7_TEXT_LEN - n, out, out_len);
		strlcat(po7_last[iface], "\n", PO7_TEXT_LEN);
	}

	/* Only a short prefix goes to the kernel log; the full blob is in the file. */
	pr_info("po7probe: %s method=%u len=%zu\n",
		po7_iface_name[iface], method_id, out_len);

	kfree(out);
	return count;
}

static ssize_t po7_call_read(struct file *file, char __user *ubuf,
			     size_t count, loff_t *ppos)
{
	enum po7_iface iface = (enum po7_iface)(uintptr_t)file->f_inode->i_private;
	if (iface >= PO7_NUM_IFACES)
		return -EINVAL;

	guard(mutex)(&po7_lock);

	if (!po7_last[iface])
		return 0;

	return simple_read_from_buffer(ubuf, count, ppos,
				       po7_last[iface], strlen(po7_last[iface]));
}

static const struct file_operations po7_call_fops = {
	.owner = THIS_MODULE,
	.write = po7_call_write,
	.read  = po7_call_read,
	.llseek = default_llseek,
};

/*
 * Create the debugfs directory on the first bound device and add one file
 * per interface.
 */
static void po7_bind(enum po7_iface iface, struct wmi_device *wdev)
{
	char name[16];

	guard(mutex)(&po7_lock);

	po7_wdev[iface] = wdev;

	/*
	 * A device can be unbound and bound again through sysfs while the
	 * module stays loaded. The buffer and the debugfs file outlive the
	 * binding, so they are set up once: allocating again would leak the
	 * first buffer, and a second file of the same name is refused.
	 */
	if (po7_file[iface])
		return;

	if (!po7_last[iface]) {
		po7_last[iface] = kzalloc(PO7_TEXT_LEN, GFP_KERNEL);
		if (!po7_last[iface])
			return;
		scnprintf(po7_last[iface], PO7_TEXT_LEN, "no call yet\n");
	}

	if (!po7_debugfs)
		po7_debugfs = debugfs_create_dir("po7probe", NULL);

	/* The gaming file keeps its established name. */
	if (iface == PO7_GAMING)
		scnprintf(name, sizeof(name), "call");
	else
		scnprintf(name, sizeof(name), "call_%s", po7_iface_name[iface]);

	po7_file[iface] = debugfs_create_file(name, 0600, po7_debugfs,
					      (void *)(uintptr_t)iface,
					      &po7_call_fops);
	if (IS_ERR(po7_file[iface])) {
		po7_file[iface] = NULL;
		return;
	}

	pr_info("po7probe: %s bound -> /sys/kernel/debug/po7probe/%s\n",
		po7_iface_name[iface], name);
}

static int po7_probe_gaming(struct wmi_device *wdev, const void *context)
{
	po7_bind(PO7_GAMING, wdev);

	if (sweep)
		po7_run_sweep();

	return 0;
}

static int po7_probe_apge(struct wmi_device *wdev, const void *context)
{
	po7_bind(PO7_APGE, wdev);
	return 0;
}

static int po7_probe_wmbe(struct wmi_device *wdev, const void *context)
{
	po7_bind(PO7_WMBE, wdev);
	return 0;
}

static int po7_probe_biosset(struct wmi_device *wdev, const void *context)
{
	po7_bind(PO7_BIOSSET, wdev);
	return 0;
}

static int po7_probe_utility(struct wmi_device *wdev, const void *context)
{
	po7_bind(PO7_UTILITY, wdev);
	return 0;
}

static int po7_probe_bioscfg(struct wmi_device *wdev, const void *context)
{
	po7_bind(PO7_BIOSCFG, wdev);
	return 0;
}

static void po7_unbind(struct wmi_device *wdev)
{
	int i;

	guard(mutex)(&po7_lock);
	for (i = 0; i < PO7_NUM_IFACES; i++)
		if (po7_wdev[i] == wdev)
			po7_wdev[i] = NULL;
}

#define PO7_DRIVER(sym, guid, probefn)					\
static const struct wmi_device_id sym##_ids[] = {			\
	{ .guid_string = guid },					\
	{ }								\
};									\
MODULE_DEVICE_TABLE(wmi, sym##_ids);					\
static struct wmi_driver sym = {					\
	.driver = { .name = #sym },					\
	.id_table = sym##_ids,						\
	.probe = probefn,						\
	.remove = po7_unbind,						\
}

PO7_DRIVER(po7probe_gaming, ACER_GAMING_GUID, po7_probe_gaming);
PO7_DRIVER(po7probe_apge,   ACER_APGE_GUID,   po7_probe_apge);
PO7_DRIVER(po7probe_wmbe,   ACER_WMBE_GUID,   po7_probe_wmbe);
PO7_DRIVER(po7probe_biosset, ACER_BIOSSET_GUID, po7_probe_biosset);
PO7_DRIVER(po7probe_utility, ACER_UTILITY_GUID, po7_probe_utility);
PO7_DRIVER(po7probe_bioscfg, ACER_BIOSCFG_GUID, po7_probe_bioscfg);

static struct wmi_driver * const po7_drivers[] = {
	&po7probe_gaming, &po7probe_apge, &po7probe_wmbe,
	&po7probe_biosset, &po7probe_utility, &po7probe_bioscfg,
};

/* Call with all drivers unregistered, so nothing can bind any more. */
static void po7_cleanup(void)
{
	int i;

	debugfs_remove_recursive(po7_debugfs);
	po7_debugfs = NULL;

	for (i = 0; i < PO7_NUM_IFACES; i++) {
		po7_file[i] = NULL;
		kfree(po7_last[i]);
		po7_last[i] = NULL;
	}
}

static int __init po7probe_init(void)
{
	int i, ret;

	if (!dmi_check_system(po7_dmi_table)) {
		if (!ignore_dmi) {
			pr_info("po7probe: not a Predator PO7-640 (%s %s); refusing to load. "
				"Load with ignore_dmi=1 to override.\n",
				dmi_get_system_info(DMI_SYS_VENDOR) ?: "?",
				dmi_get_system_info(DMI_PRODUCT_NAME) ?: "?");
			return -ENODEV;
		}
		pr_warn("po7probe: board is not a PO7-640 and ignore_dmi=1 was given; "
			"these method IDs mean different things elsewhere\n");
	}

	for (i = 0; i < ARRAY_SIZE(po7_drivers); i++) {
		ret = wmi_driver_register(po7_drivers[i]);
		if (ret) {
			while (--i >= 0)
				wmi_driver_unregister(po7_drivers[i]);
			/*
			 * Drivers registered before the failure may have bound
			 * already. Their debugfs files must not outlive the
			 * module text.
			 */
			po7_cleanup();
			return ret;
		}
	}

	return 0;
}

static void __exit po7probe_exit(void)
{
	int i;

	for (i = 0; i < ARRAY_SIZE(po7_drivers); i++)
		wmi_driver_unregister(po7_drivers[i]);

	po7_cleanup();

	pr_info("po7probe: unloaded\n");
}

module_init(po7probe_init);
module_exit(po7probe_exit);

MODULE_AUTHOR("arn-c0de <arn-c0de@protonmail.com>");
MODULE_DESCRIPTION("Exploration of the Acer WMI interfaces (Predator Orion PO7-640)");
MODULE_LICENSE("GPL");
