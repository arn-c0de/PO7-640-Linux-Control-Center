/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 arn-c0de <arn-c0de@protonmail.com> */
/*
 * Persistent state for the control center.
 *
 * Two files under /etc/po7ctl:
 *
 *   po7cc.conf   what the user last set, reapplied on request at startup
 *   backup.conf  the state found on the very first run, so there is always
 *                a way back to how the machine behaved before this program
 *
 * The firmware keeps LED colours across a power cycle by itself, but fan
 * setpoints are lost whenever the driver unloads, so restoring is what makes
 * a setting survive a reboot. po7cc --restore does exactly that without a
 * GUI, which is what the systemd unit calls.
 */
#pragma once

#include <QColor>
#include <QString>
#include <QVector>

#include "hardware.h"

struct ZoneSetting {
	QString name;
	bool on = false;
	int effect = 0;
	int speed = 0;
	int duration = 0;
	int type = 0;
	QColor color = QColor(0x00, 0xae, 0xc7);
};

struct FanSetting {
	bool automatic = true;
	int percent = 50;
};

class Settings {
public:
	static QString configPath();
	static QString backupPath();

	/* Acer's shipped profile: area 0 animated, the rest static, all 00AEC7. */
	static Settings acerDefaults();

	/* Snapshot of what the hardware reports right now. */
	static Settings fromHardware(LedController &led, FanController &fans);

	bool load(const QString &path);
	bool save(const QString &path, QString *error = nullptr) const;
	static bool exists(const QString &path);

	/*
	 * Which halves of this object describe something real. A snapshot
	 * taken while the probe or the driver was missing knows nothing about
	 * that half; its zones would still read "off, effect 0", and applying
	 * them would switch the lighting off instead of restoring anything.
	 * applyTo() therefore leaves a half that was never captured alone.
	 */
	bool hasLighting() const { return m_hasLighting; }
	bool hasFans() const { return m_hasFans; }

	/*
	 * Fills in the halves this object lacks from another one, typically a
	 * fresh fromHardware() snapshot. Zone names are kept. Returns true
	 * when something was taken over.
	 */
	bool adoptMissing(const Settings &other);

	/* Zone names are user text; kept short enough to fit under a dot. */
	static constexpr int MaxNameLength = 40;

	/* Writes every captured zone and fan channel back to the hardware. */
	bool applyTo(LedController &led, FanController &fans, QString *error) const;

	ZoneSetting &zone(int index) { return m_zones[index]; }
	const ZoneSetting &zone(int index) const { return m_zones[index]; }
	FanSetting &fan(int channel) { return m_fans[channel]; }
	const FanSetting &fan(int channel) const { return m_fans[channel]; }

	bool applyAtStartup() const { return m_applyAtStartup; }
	void setApplyAtStartup(bool on) { m_applyAtStartup = on; }

	/*
	 * Off by default: manual setpoints below LowSpeedPercent are then
	 * raised to it on load and on apply, so a 0 % left in the file cannot
	 * stop the fans at boot without the opt-in being saved alongside.
	 */
	bool allowLowSpeed() const { return m_allowLowSpeed; }
	void setAllowLowSpeed(bool on) { m_allowLowSpeed = on; }
	int minPercent() const
	{
		return m_allowLowSpeed ? 0 : FanController::LowSpeedPercent;
	}

	Settings();

private:
	QVector<ZoneSetting> m_zones;
	QVector<FanSetting> m_fans;      /* index 0 unused, channels are 1-based */
	bool m_applyAtStartup = false;
	bool m_allowLowSpeed = false;
	bool m_hasLighting = false;
	bool m_hasFans = false;
};
