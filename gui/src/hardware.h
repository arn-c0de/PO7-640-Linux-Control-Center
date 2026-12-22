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

#include <QColor>
#include <QString>
#include <QVector>

struct ZoneState {
	bool on = false;
	int effect = 0;
	int speed = 0;
	int duration = 0;
	int type = 0;
	QColor color = QColor(0x00, 0xae, 0xc7);
	bool valid = false;
};

class LedController {
public:
	static constexpr int ZoneCount = 6;

	/* Highest effect id in the capability bit sets of method 4. */
	static constexpr int MaxEffect = 23;

	explicit LedController(const QString &callPath =
			       QStringLiteral("/sys/kernel/debug/po7probe/call"));

	/* False when po7probe is missing or was loaded without allow_write=1. */
	bool available(QString *why = nullptr) const;

	bool setBehavior(int zone, bool on, int effect,
			 int speed, int duration, int type);
	bool setColor(int zone, const QColor &color);
	ZoneState readState(int zone);

	/* From GetLightingPatternArea (method 4) on this board. */
	static bool effectSupported(int zone, int effect);
	static QVector<int> supportedEffects(int zone);

	/*
	 * Fields an effect does not use are sent as zero. A non-zero value
	 * there is not rejected, but its effect is undefined.
	 */
	static void normalizeEffect(int effect, int *speed, int *duration, int *type);
	static bool effectUsesSpeed(int effect);
	static bool effectUsesDuration(int effect);
	static bool effectUsesType(int effect);

	QString lastError() const { return m_error; }

private:
	bool call(int method, int length, const QString &payload, QString *reply);

	QString m_callPath;
	QString m_error;
};

class FanController {
public:
	static constexpr int ChannelCount = 4;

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
	QString path() const { return m_path; }

	/* -1 when the driver exports no reading (channel 1). */
	int rpm(int channel);
	int percent(int channel);
	bool isAuto(int channel);
	double temperature(int index);   /* index 1..4, NaN when absent */

	bool setPercent(int channel, int percent);
	bool setAuto(int channel);

	QString lastError() const { return m_error; }

private:
	bool locate();
	bool readAttr(const QString &attr, long *value);
	bool writeAttr(const QString &attr, long value);

	QString m_path;
	QString m_error;
};
