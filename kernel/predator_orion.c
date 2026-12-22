// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 arn-c0de <arn-c0de@protonmail.com>
/*
 * Fan and temperature control for the Acer Predator Orion PO7-640.
 *
 * The board drives its fans through an ITE IT8637E Super I/O on the LPC bus.
 * That chip appears in no driver table in the kernel and is not publicly
 * documented; the register layout implemented here was determined by
 * observation on the running machine.
 *
 * Platform quirk: the firmware regulates the fans itself and walks an
 * externally written PWM value back towards its own target at roughly four
 * units per second. This driver therefore rewrites the value periodically in
 * manual mode instead of disabling the automatic mode.
 *
 * That is a deliberate choice. If the driver dies or is unloaded, the
 * firmware resumes control within seconds and thermal protection stays
 * intact. A hard-disabled automatic mode would freeze the last value even
 * with a hot CPU.
 */

#define pr_fmt(fmt) KBUILD_MODNAME ": " fmt

#include <linux/cleanup.h>
#include <linux/dmi.h>
#include <linux/hwmon.h>
#include <linux/io.h>
#include <linux/ioport.h>
#include <linux/lockdep.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/platform_device.h>
#include <linux/workqueue.h>

/* --- Super I/O configuration space --- */

#define SIO_PORT		0x2e
#define SIO_DATA		(SIO_PORT + 1)
#define SIO_CHIP_ID		0x8637
#define SIO_LDN_EC		0x04

#define SIO_REG_LDN		0x07
#define SIO_REG_DEVID_HI	0x20
#define SIO_REG_DEVID_LO	0x21
#define SIO_REG_ACTIVATE	0x30
#define SIO_REG_BASE_HI		0x60
#define SIO_REG_BASE_LO		0x61

/* --- Environment Controller --- */

#define EC_EXTENT		8
#define EC_ADDR_OFFSET		5
#define EC_DATA_OFFSET		6

#define PO7_NUM_FANS		4
#define PO7_NUM_TEMPS		4

/*
 * PWM duty sits at offset +3 of an 8-byte block starting at 0x60.
 * Tach is 16 bit across a low/high register pair.
 */
static const u8 reg_pwm[PO7_NUM_FANS]     = { 0x63, 0x6b, 0x73, 0x7b };
static const u8 reg_tach_lo[PO7_NUM_FANS] = { 0x0d, 0x0e, 0x0f, 0x80 };
static const u8 reg_tach_hi[PO7_NUM_FANS] = { 0x18, 0x19, 0x1a, 0x81 };
static const u8 reg_temp[PO7_NUM_TEMPS]   = { 0x29, 0x2a, 0x2b, 0x2c };

/*
 * Channel 1 reports a tach count around 73, which would be over 18000 rpm
 * under the 16-bit formula. The value is unexplained, so no speed is
 * exported for that channel rather than reporting a wrong one. Its PWM
 * control works independently of this.
 */
#define PO7_FAN_TACH_VALID	(BIT(1) | BIT(2) | BIT(3))

/* Tach formula of the chip: revolutions per minute from the count. */
#define PO7_TACH_CONSTANT	1350000U

/* Rewrite interval in manual mode. The firmware drifts at 4 units/s. */
#define PO7_REASSERT_MS		250

/* pwm_target value meaning "leave this channel to the firmware". */
#define PO7_PWM_AUTO		(-1)

static bool force;
module_param(force, bool, 0444);
MODULE_PARM_DESC(force,
		 "use the register range even when another driver has claimed it");

static bool ignore_dmi;
module_param(ignore_dmi, bool, 0444);
MODULE_PARM_DESC(ignore_dmi,
		 "load on boards other than the PO7-640 (dangerous)");

/*
 * The IT8637E chip ID alone is not an identification. The register layout
 * used here was recovered on this one board by observation; another vendor
 * can wire the same Super I/O differently, and writing this layout there
 * would drive the wrong fans. The board has to match as well.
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

struct po7_data {
	unsigned short ec_base;
	struct mutex lock;		/* serialises index/data access */
	struct delayed_work reassert;
	struct device *hwmon_dev;

	/*
	 * Setpoints for manual mode, PO7_PWM_AUTO for firmware control.
	 * Touched from both sysfs and the reassert worker, so accessed with
	 * READ_ONCE/WRITE_ONCE. Each element stands on its own; there is no
	 * invariant across channels that would need the mutex.
	 */
	int pwm_target[PO7_NUM_FANS];
};

/* --- Super I/O access --- */

static inline void superio_outb(int reg, int val)
{
	outb(reg, SIO_PORT);
	outb(val, SIO_DATA);
}

static inline int superio_inb(int reg)
{
	outb(reg, SIO_PORT);
	return inb(SIO_DATA);
}

static void superio_enter(void)
{
	outb(0x87, SIO_PORT);
	outb(0x01, SIO_PORT);
	outb(0x55, SIO_PORT);
	outb(0x55, SIO_PORT);
}

static void superio_exit(void)
{
	outb(0x02, SIO_PORT);
	outb(0x02, SIO_DATA);
}

/* --- EC register access --- */

/* Index/data pair; the caller holds data->lock. */
static u8 __po7_ec_read(struct po7_data *data, u8 reg)
{
	lockdep_assert_held(&data->lock);

	outb(reg, data->ec_base + EC_ADDR_OFFSET);
	return inb(data->ec_base + EC_DATA_OFFSET);
}

static u8 po7_ec_read(struct po7_data *data, u8 reg)
{
	guard(mutex)(&data->lock);

	return __po7_ec_read(data, reg);
}

static void po7_ec_write(struct po7_data *data, u8 reg, u8 val)
{
	guard(mutex)(&data->lock);

	outb(reg, data->ec_base + EC_ADDR_OFFSET);
	outb(val, data->ec_base + EC_DATA_OFFSET);
}

/*
 * The count is split across two registers that the chip updates on its own.
 * Both halves are read under one lock so no other access can slip in between,
 * and the high byte is read again afterwards: if it moved, the low byte may
 * belong to either count, so the pair is read once more.
 */
static unsigned int po7_read_tach(struct po7_data *data, int fan)
{
	u8 hi, lo, again;

	guard(mutex)(&data->lock);

	hi = __po7_ec_read(data, reg_tach_hi[fan]);
	lo = __po7_ec_read(data, reg_tach_lo[fan]);
	again = __po7_ec_read(data, reg_tach_hi[fan]);
	if (again != hi) {
		hi = again;
		lo = __po7_ec_read(data, reg_tach_lo[fan]);
	}

	return (hi << 8) | lo;
}

/* A channel entered manual mode or got a new setpoint: rewrite from now on. */
static void po7_kick_reassert(struct po7_data *data)
{
	mod_delayed_work(system_wq, &data->reassert,
			 msecs_to_jiffies(PO7_REASSERT_MS));
}

/*
 * Rewrite every channel held in manual mode and reschedule as long as at
 * least one channel is still driven by us.
 */
static void po7_reassert_work(struct work_struct *work)
{
	struct po7_data *data = container_of(to_delayed_work(work),
					     struct po7_data, reassert);
	bool active = false;
	int i;

	for (i = 0; i < PO7_NUM_FANS; i++) {
		int target = READ_ONCE(data->pwm_target[i]);

		if (target == PO7_PWM_AUTO)
			continue;
		po7_ec_write(data, reg_pwm[i], target);
		active = true;
	}

	if (active)
		schedule_delayed_work(&data->reassert,
				      msecs_to_jiffies(PO7_REASSERT_MS));
}

/* --- hwmon --- */

static umode_t po7_is_visible(const void *drvdata, enum hwmon_sensor_types type,
			      u32 attr, int channel)
{
	switch (type) {
	case hwmon_fan:
		/* Do not offer channels without a trustworthy tach reading. */
		if (!(PO7_FAN_TACH_VALID & BIT(channel)))
			return 0;
		return 0444;
	case hwmon_pwm:
		return 0644;
	case hwmon_temp:
		return 0444;
	default:
		return 0;
	}
}

static int po7_read(struct device *dev, enum hwmon_sensor_types type, u32 attr,
		    int channel, long *val)
{
	struct po7_data *data = dev_get_drvdata(dev);
	unsigned int tach;

	switch (type) {
	case hwmon_fan:
		if (attr != hwmon_fan_input)
			return -EOPNOTSUPP;
		tach = po7_read_tach(data, channel);
		/* 0 and 0xffff mark an unpopulated header. */
		if (tach == 0 || tach == 0xffff)
			*val = 0;
		else
			*val = PO7_TACH_CONSTANT / tach;
		return 0;

	case hwmon_pwm:
		switch (attr) {
		case hwmon_pwm_input:
			*val = po7_ec_read(data, reg_pwm[channel]);
			return 0;
		case hwmon_pwm_enable:
			/* 1 = manual (we rewrite), 2 = firmware. */
			*val = READ_ONCE(data->pwm_target[channel]) == PO7_PWM_AUTO
				? 2 : 1;
			return 0;
		default:
			return -EOPNOTSUPP;
		}

	case hwmon_temp:
		if (attr != hwmon_temp_input)
			return -EOPNOTSUPP;
		/* Two's complement degrees Celsius, as on every ITE EC. */
		*val = (long)(s8)po7_ec_read(data, reg_temp[channel]) * 1000;
		return 0;

	default:
		return -EOPNOTSUPP;
	}
}

static int po7_write(struct device *dev, enum hwmon_sensor_types type, u32 attr,
		     int channel, long val)
{
	struct po7_data *data = dev_get_drvdata(dev);

	if (type != hwmon_pwm)
		return -EOPNOTSUPP;

	switch (attr) {
	case hwmon_pwm_input:
		if (val < 0 || val > 255)
			return -EINVAL;
		/*
		 * Writing pwmN implicitly takes the channel into manual mode.
		 * That is how most hwmon drivers behave and what the usual
		 * tools expect.
		 */
		WRITE_ONCE(data->pwm_target[channel], val);
		po7_ec_write(data, reg_pwm[channel], val);
		po7_kick_reassert(data);
		return 0;

	case hwmon_pwm_enable:
		if (val == 1) {
			/*
			 * Adopt the current reading as the setpoint, but only
			 * when leaving firmware control. A channel already in
			 * manual mode keeps its setpoint: the reading has
			 * drifted towards the firmware's target since the last
			 * rewrite, and tools such as fancontrol write 1 here
			 * again and again.
			 */
			if (READ_ONCE(data->pwm_target[channel]) != PO7_PWM_AUTO)
				return 0;
			WRITE_ONCE(data->pwm_target[channel],
				   po7_ec_read(data, reg_pwm[channel]));
			po7_kick_reassert(data);
		} else if (val == 2) {
			/*
			 * Stop rewriting. The firmware walks the channel back
			 * to its own target on its own.
			 */
			WRITE_ONCE(data->pwm_target[channel], PO7_PWM_AUTO);
		} else {
			return -EINVAL;
		}
		return 0;

	default:
		return -EOPNOTSUPP;
	}
}

static const struct hwmon_channel_info * const po7_info[] = {
	HWMON_CHANNEL_INFO(fan,
			   HWMON_F_INPUT, HWMON_F_INPUT,
			   HWMON_F_INPUT, HWMON_F_INPUT),
	HWMON_CHANNEL_INFO(pwm,
			   HWMON_PWM_INPUT | HWMON_PWM_ENABLE,
			   HWMON_PWM_INPUT | HWMON_PWM_ENABLE,
			   HWMON_PWM_INPUT | HWMON_PWM_ENABLE,
			   HWMON_PWM_INPUT | HWMON_PWM_ENABLE),
	HWMON_CHANNEL_INFO(temp,
			   HWMON_T_INPUT, HWMON_T_INPUT,
			   HWMON_T_INPUT, HWMON_T_INPUT),
	NULL
};

static const struct hwmon_ops po7_hwmon_ops = {
	.is_visible = po7_is_visible,
	.read = po7_read,
	.write = po7_write,
};

static const struct hwmon_chip_info po7_chip_info = {
	.ops = &po7_hwmon_ops,
	.info = po7_info,
};

/* --- setup --- */

/*
 * Read chip ID and EC base address from the Super I/O configuration space.
 * Returns 0 and fills *base, or an error code.
 */
static int po7_find_ec(unsigned short *base)
{
	unsigned int devid, addr = 0;
	int active = 0;

	if (!request_muxed_region(SIO_PORT, 2, KBUILD_MODNAME))
		return -EBUSY;

	superio_enter();
	devid = (superio_inb(SIO_REG_DEVID_HI) << 8) |
		 superio_inb(SIO_REG_DEVID_LO);

	/* Nothing past the ID is touched on a chip that is not ours. */
	if (devid == SIO_CHIP_ID) {
		superio_outb(SIO_REG_LDN, SIO_LDN_EC);
		active = superio_inb(SIO_REG_ACTIVATE) & 1;
		addr = (superio_inb(SIO_REG_BASE_HI) << 8) |
			superio_inb(SIO_REG_BASE_LO);
	}
	superio_exit();
	release_region(SIO_PORT, 2);

	if (devid != SIO_CHIP_ID) {
		pr_info("no IT8637E at 0x%02x (read 0x%04x)\n", SIO_PORT, devid);
		return -ENODEV;
	}
	if (!active) {
		pr_err("Environment Controller is not enabled\n");
		return -ENODEV;
	}
	if (!addr || addr == 0xffff) {
		pr_err("Environment Controller has no valid base address\n");
		return -ENODEV;
	}

	*base = addr;
	return 0;
}

static struct platform_device *po7_pdev;

/*
 * Stop rewriting. Nothing needs to be restored: the firmware takes over again
 * by itself within seconds.
 */
static void po7_stop_reassert(void *arg)
{
	struct po7_data *data = arg;
	int i;

	for (i = 0; i < PO7_NUM_FANS; i++)
		WRITE_ONCE(data->pwm_target[i], PO7_PWM_AUTO);

	cancel_delayed_work_sync(&data->reassert);
}

static int po7_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct po7_data *data;
	int i, ret;

	data = devm_kzalloc(dev, sizeof(*data), GFP_KERNEL);
	if (!data)
		return -ENOMEM;

	data->ec_base = *(const unsigned short *)dev_get_platdata(dev);
	mutex_init(&data->lock);
	INIT_DELAYED_WORK(&data->reassert, po7_reassert_work);

	for (i = 0; i < PO7_NUM_FANS; i++)
		data->pwm_target[i] = PO7_PWM_AUTO;

	if (!devm_request_region(dev, data->ec_base, EC_EXTENT, KBUILD_MODNAME)) {
		if (!force) {
			dev_err(dev,
				"register range 0x%04x-0x%04x is taken. "
				"Load with force=1 to use it anyway.\n",
				data->ec_base, data->ec_base + EC_EXTENT - 1);
			return -EBUSY;
		}
		dev_warn(dev, "register range 0x%04x taken, force=1 given\n",
			 data->ec_base);
	}

	platform_set_drvdata(pdev, data);

	/*
	 * Registered before the hwmon device, so devres runs it after the
	 * hwmon device is gone. In .remove it would be too early: the sysfs
	 * files are still live then, and a write to pwmN in that window
	 * would queue the worker again, to run on freed memory once the
	 * module is unloaded.
	 */
	ret = devm_add_action_or_reset(dev, po7_stop_reassert, data);
	if (ret)
		return ret;

	data->hwmon_dev = devm_hwmon_device_register_with_info(
		dev, "predator_orion", data, &po7_chip_info, NULL);
	if (IS_ERR(data->hwmon_dev))
		return PTR_ERR(data->hwmon_dev);

	dev_info(dev, "IT8637E at 0x%04x, %d fan channels\n",
		 data->ec_base, PO7_NUM_FANS);
	return 0;
}

static struct platform_driver po7_driver = {
	.driver = {
		.name = KBUILD_MODNAME,
	},
	.probe = po7_probe,
};

static int __init po7_init(void)
{
	unsigned short base;
	int ret;

	if (!dmi_check_system(po7_dmi_table)) {
		if (!ignore_dmi) {
			pr_info("not a Predator PO7-640 (%s %s); refusing to load. "
				"Load with ignore_dmi=1 to override.\n",
				dmi_get_system_info(DMI_SYS_VENDOR) ?: "?",
				dmi_get_system_info(DMI_PRODUCT_NAME) ?: "?");
			return -ENODEV;
		}
		pr_warn("board is not a PO7-640 and ignore_dmi=1 was given; "
			"the register layout may not apply here\n");
	}

	ret = po7_find_ec(&base);
	if (ret)
		return ret;

	ret = platform_driver_register(&po7_driver);
	if (ret)
		return ret;

	po7_pdev = platform_device_register_data(NULL, KBUILD_MODNAME, -1,
						 &base, sizeof(base));
	if (IS_ERR(po7_pdev)) {
		platform_driver_unregister(&po7_driver);
		return PTR_ERR(po7_pdev);
	}

	return 0;
}

static void __exit po7_exit(void)
{
	platform_device_unregister(po7_pdev);
	platform_driver_unregister(&po7_driver);
}

module_init(po7_init);
module_exit(po7_exit);

MODULE_AUTHOR("arn-c0de <arn-c0de@protonmail.com>");
MODULE_DESCRIPTION("Fan and temperature control for Acer Predator Orion PO7-640");
MODULE_LICENSE("GPL");
