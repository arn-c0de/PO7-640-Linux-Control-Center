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

#include <QString>

#include <array>

#include "hardware.h"

/* A stored behaviour plus the label the user gave the area. */
struct ZoneSetting : ZoneBehavior {
	QString name;

	/* Takes over what the area does and keeps its name. */
	void setBehavior(const ZoneBehavior &behavior)
	{
		ZoneBehavior::operator=(behavior);
	}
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

	/*
	 * Copies every half other has captured into this object, whether or
	 * not this one had it already. Zone names are kept. What this object
	 * counts as captured does not change: the caller has just written
	 * other to the hardware, and a half that could not be written there
	 * stays as unknown as it was.
	 */
	void takeOver(const Settings &other);

	/*
	 * Keeps the backup at path complete: writes found when there is no
	 * backup yet, and adds a half an earlier backup lacks. A half that is
	 * already in the file is never touched, so the file keeps describing
	 * the state before this program wrote anything. Returns true when the
	 * file was written. *complete is set when the file now holds both
	 * halves, so the caller knows there is nothing left to add.
	 */
	static bool updateBackup(const QString &path, const Settings &found,
				 bool *complete = nullptr);

	/* Zone names are user text; kept short enough to fit under a dot. */
	static constexpr int MaxNameLength = 40;

	/* Writes every captured zone and fan channel back to the hardware. */
	bool applyTo(LedController &led, FanController &fans, QString *error) const;

	ZoneSetting &zone(int index) { return m_zones[size_t(index)]; }
	const ZoneSetting &zone(int index) const { return m_zones[size_t(index)]; }

	/* Channels are 1-based, like pwmN in sysfs. */
	FanSetting &fan(int channel) { return m_fans[size_t(channel - 1)]; }
	const FanSetting &fan(int channel) const { return m_fans[size_t(channel - 1)]; }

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
	void copyLighting(const Settings &other);
	void copyFans(const Settings &other) { m_fans = other.m_fans; }

	std::array<ZoneSetting, LedController::ZoneCount> m_zones;
	std::array<FanSetting, FanController::ChannelCount> m_fans;
	bool m_applyAtStartup = false;
	bool m_allowLowSpeed = false;
	bool m_hasLighting = false;
	bool m_hasFans = false;
};
