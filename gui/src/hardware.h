/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 arn-c0de <arn-c0de@protonmail.com> */
/*
 * Hardware access for the PO7-640 control panel.
 *
 * LedController speaks Acer's AcerGamingFunction WMI through the po7probe
 * debugfs file. The wire format is the one implemented by
 * research/led/po7-led.sh.
 *
 * FanController uses the predator_orion hwmon interface, exactly like
 * tools/po7ctl.
 */
#pragma once

#include <QByteArray>
#include <QColor>
#include <QString>

#include <optional>

/* Acer's own colour for every area as shipped. */
inline const QColor kAcerColor(0x00, 0xae, 0xc7);

/* What one lighting area does: the fields of WMI methods 5 and 7. */
struct ZoneBehavior {
	bool on = false;
	int effect = 0;
	int speed = 0;
	int duration = 0;
	int type = 0;
	QColor color = kAcerColor;
};

/* A behaviour read back from the hardware; valid is false when that failed. */
struct ZoneState : ZoneBehavior {
	bool valid = false;
};

class LedController {
public:
	static constexpr int ZoneCount = 6;
	static constexpr bool validZone(int zone)
	{
		return zone >= 0 && zone < ZoneCount;
	}

	/* Highest effect id in the capability bit sets of method 4. */
	static constexpr int MaxEffect = 23;

	explicit LedController(const QString &callPath =
			       QStringLiteral("/sys/kernel/debug/po7probe/call"));

	/*
	 * Empty when the probe can be used; otherwise what is wrong - po7probe
	 * missing, loaded without allow_write=1, or no root.
	 */
	QString whyUnavailable() const;
	bool available() const { return whyUnavailable().isEmpty(); }

	/* The colour is not part of this call; see setColor(). */
	bool setBehavior(int zone, const ZoneBehavior &behavior);
	bool setBehavior(int zone, bool on, int effect,
			 int speed, int duration, int type)
	{
		ZoneBehavior behavior;
		behavior.on = on;
		behavior.effect = effect;
		behavior.speed = speed;
		behavior.duration = duration;
		behavior.type = type;
		return setBehavior(zone, behavior);
	}
	bool setColor(int zone, const QColor &color);
	ZoneState readState(int zone);

	/* From GetLightingPatternArea (method 4) on this board. */
	static bool effectSupported(int zone, int effect);

	/*
	 * Acer's shipped profile for one area, switched on: only area 0 runs
	 * an animation (effect 1, speed 5, duration 5), the rest are static.
	 */
	static ZoneBehavior acerDefault(int zone);

	/*
	 * The behaviour as it goes on the wire: fields its effect does not use
	 * are zero, a forced type is set, and everything fits a byte. A
	 * non-zero value in an unused field is not rejected by the firmware,
	 * but its effect is undefined.
	 */
	static ZoneBehavior normalized(const ZoneBehavior &behavior);
	static bool effectUsesSpeed(int effect);
	static bool effectUsesDuration(int effect);
	static bool effectUsesType(int effect);

	QString lastError() const { return m_error; }

private:
	/* Sends the input bytes of one WMI method; reply is optional. */
	bool call(int method, const QByteArray &input, QString *reply);

	QString m_callPath;
	QString m_error;
};

class FanController {
public:
	static constexpr int ChannelCount = 4;
	static constexpr int TempCount = 4;

	/* Same floor as po7ctl: lower needs an explicit, saved opt-in. */
	static constexpr int LowSpeedPercent = 20;

	FanController();

	/*
	 * Percent and the 8-bit duty the driver takes, rounded to nearest in
	 * both directions so a value survives the round trip. Truncating lost
	 * a step each time: 50 % was written as 127 and read back as 49 %.
	 */
	static int percentToPwm(int percent);
	static int pwmToPercent(long pwm);

	/*
	 * Looks the hwmon directory up again when the known one is gone. The
	 * number in hwmonN is handed out at load time, so reloading the module
	 * while the program runs moves the device somewhere else.
	 */
	bool refresh();

	bool available() const { return !m_path.isEmpty(); }

	/* Empty when the driver exports no reading (rpm of channel 1). */
	std::optional<int> rpm(int channel);
	std::optional<int> percent(int channel);
	bool isAuto(int channel);
	std::optional<double> temperature(int index);   /* index 1..TempCount */

	bool setPercent(int channel, int percent);
	bool setAuto(int channel);

	QString lastError() const { return m_error; }

private:
	bool locate();
	std::optional<long> readAttr(const QString &attr);
	bool writeAttr(const QString &attr, long value);

	QString m_path;
	QString m_error;
};
