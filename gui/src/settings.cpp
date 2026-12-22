/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 arn-c0de <arn-c0de@protonmail.com> */
#include "settings.h"

#include <QDir>
#include <QFileInfo>
#include <QSettings>

static const char *kConfigDir = "/etc/po7ctl";

/*
 * Names in the profile file, used by load() and save() alike. "General" with
 * a capital: QSettings writes that group as [%General] whatever its case, and
 * hands it back as "General". With lower-case keys the next process found
 * none of them.
 */
namespace Key {
constexpr QLatin1String applyAtStartup("General/applyAtStartup");
constexpr QLatin1String allowLowSpeed("General/allowLowSpeed");
constexpr QLatin1String hasLighting("General/hasLighting");
constexpr QLatin1String hasFans("General/hasFans");

constexpr QLatin1String name("name");
constexpr QLatin1String on("on");
constexpr QLatin1String effect("effect");
constexpr QLatin1String speed("speed");
constexpr QLatin1String duration("duration");
constexpr QLatin1String type("type");
constexpr QLatin1String colour("colour");

constexpr QLatin1String automatic("automatic");
constexpr QLatin1String percent("percent");

static QString zoneGroup(int zone)
{
	return QStringLiteral("zone%1").arg(zone);
}

static QString fanGroup(int channel)
{
	return QStringLiteral("fan%1").arg(channel);
}
}

Settings::Settings()
{
	for (int zone = 0; zone < LedController::ZoneCount; ++zone)
		this->zone(zone).name = QStringLiteral("Zone %1").arg(zone);
}

QString Settings::configPath()
{
	return QString::fromLatin1(kConfigDir) + QStringLiteral("/po7cc.conf");
}

QString Settings::backupPath()
{
	return QString::fromLatin1(kConfigDir) + QStringLiteral("/backup.conf");
}

Settings Settings::acerDefaults()
{
	Settings settings;

	for (int zone = 0; zone < LedController::ZoneCount; ++zone)
		settings.zone(zone).setBehavior(LedController::acerDefault(zone));

	for (FanSetting &fan : settings.m_fans)
		fan.automatic = true;

	settings.m_hasLighting = true;
	settings.m_hasFans = true;
	return settings;
}

Settings Settings::fromHardware(LedController &led, FanController &fans)
{
	Settings settings;

	if (led.available()) {
		/* All or nothing: one unreadable zone makes the half unknown. */
		settings.m_hasLighting = true;

		for (int zone = 0; zone < LedController::ZoneCount; ++zone) {
			const ZoneState state = led.readState(zone);

			if (!state.valid) {
				settings.m_hasLighting = false;
				break;
			}
			settings.zone(zone).setBehavior(state);
		}
	}

	if (fans.available()) {
		settings.m_hasFans = true;

		for (int channel = 1; channel <= FanController::ChannelCount; ++channel) {
			FanSetting &f = settings.fan(channel);

			f.automatic = fans.isAuto(channel);
			f.percent = fans.percent(channel).value_or(f.percent);
		}
	}

	return settings;
}

bool Settings::load(const QString &path)
{
	if (!QFileInfo::exists(path))
		return false;

	QSettings ini(path, QSettings::IniFormat);

	/* Unreadable or not an INI file: treat it like a missing one. */
	if (ini.status() != QSettings::NoError)
		return false;

	m_applyAtStartup = ini.value(Key::applyAtStartup, false).toBool();

	/*
	 * Files written before these keys existed describe both halves as far
	 * as anyone can tell, so a missing key means "captured".
	 */
	m_hasLighting = ini.value(Key::hasLighting, true).toBool();
	m_hasFans = ini.value(Key::hasFans, true).toBool();
	m_allowLowSpeed = ini.value(Key::allowLowSpeed, false).toBool();

	/*
	 * The file is read with root privileges and its values go straight to
	 * the hardware, so they get the same range check as anything typed on
	 * a command line. Every field is one byte on the wire; an out-of-range
	 * effect would shift the WMI payload and send a different command.
	 */
	for (int zone = 0; zone < LedController::ZoneCount; ++zone) {
		ini.beginGroup(Key::zoneGroup(zone));
		ZoneSetting &z = this->zone(zone);
		const auto bounded = [&ini](QLatin1String key, int fallback, int max) {
			return qBound(0, ini.value(key, fallback).toInt(), max);
		};

		const QString name = ini.value(Key::name, z.name)
					     .toString().simplified();
		if (!name.isEmpty())
			z.name = name.left(MaxNameLength);

		z.on       = ini.value(Key::on, z.on).toBool();
		z.effect   = bounded(Key::effect, z.effect, LedController::MaxEffect);
		z.speed    = bounded(Key::speed, z.speed, 255);
		z.duration = bounded(Key::duration, z.duration, 255);
		z.type     = bounded(Key::type, z.type, 255);

		const QString colour = ini.value(Key::colour).toString();
		if (QColor::isValidColorName(colour))
			z.color = QColor(colour);

		ini.endGroup();
	}

	for (int channel = 1; channel <= FanController::ChannelCount; ++channel) {
		ini.beginGroup(Key::fanGroup(channel));
		FanSetting &f = fan(channel);

		f.automatic = ini.value(Key::automatic, f.automatic).toBool();

		/*
		 * An unreadable number ("40%", "abc") converts to 0, which would
		 * stop the fan when low speeds are allowed. The setpoint is then
		 * unknown, so the firmware keeps the channel.
		 */
		bool ok = false;
		const int percent = ini.value(Key::percent, f.percent).toInt(&ok);
		if (ok)
			f.percent = qBound(minPercent(), percent, 100);
		else
			f.automatic = true;
		ini.endGroup();
	}

	return true;
}

bool Settings::save(const QString &path, QString *error) const
{
	if (!QDir().mkpath(QFileInfo(path).absolutePath())) {
		if (error)
			*error = QObject::tr("cannot create the directory for %1 "
					     "(run as root)").arg(path);
		return false;
	}

	QSettings ini(path, QSettings::IniFormat);

	/*
	 * QSettings merges into whatever is already in the file. Anything it
	 * does not recognise therefore survives every save, and a section left
	 * over from an earlier key layout keeps shadowing the value written
	 * here - a file can end up with two [%General] blocks disagreeing about
	 * applyAtStartup, and the later one wins on read. The saved profile is
	 * a complete picture of this object, so write it as one.
	 */
	ini.clear();
	ini.setValue(Key::applyAtStartup, m_applyAtStartup);
	ini.setValue(Key::allowLowSpeed, m_allowLowSpeed);
	ini.setValue(Key::hasLighting, m_hasLighting);
	ini.setValue(Key::hasFans, m_hasFans);

	for (int zone = 0; zone < LedController::ZoneCount; ++zone) {
		ini.beginGroup(Key::zoneGroup(zone));
		const ZoneSetting &z = this->zone(zone);

		ini.setValue(Key::name, z.name);
		ini.setValue(Key::on, z.on);
		ini.setValue(Key::effect, z.effect);
		ini.setValue(Key::speed, z.speed);
		ini.setValue(Key::duration, z.duration);
		ini.setValue(Key::type, z.type);
		ini.setValue(Key::colour, z.color.name());
		ini.endGroup();
	}

	for (int channel = 1; channel <= FanController::ChannelCount; ++channel) {
		ini.beginGroup(Key::fanGroup(channel));
		const FanSetting &f = fan(channel);

		ini.setValue(Key::automatic, f.automatic);
		ini.setValue(Key::percent, f.percent);
		ini.endGroup();
	}

	ini.sync();

	if (ini.status() != QSettings::NoError) {
		if (error)
			*error = QObject::tr("cannot write %1 (run as root)").arg(path);
		return false;
	}
	return true;
}

bool Settings::applyTo(LedController &led, FanController &fans, QString *error) const
{
	bool ok = true;

	if (m_hasLighting && led.available()) {
		for (int zone = 0; zone < LedController::ZoneCount; ++zone) {
			const ZoneSetting &z = this->zone(zone);

			/*
			 * Behaviour first: the colour of a zone running an
			 * animation would be overwritten by the animation, and
			 * setting it afterwards is what makes a static zone show
			 * the stored colour.
			 */
			if (!led.setBehavior(zone, z) || !led.setColor(zone, z.color)) {
				if (error && ok)
					*error = led.lastError();
				ok = false;
			}
		}
	}

	if (m_hasFans && fans.available()) {
		for (int channel = 1; channel <= FanController::ChannelCount; ++channel) {
			const FanSetting &f = fan(channel);
			/*
			 * Checked here as well, not only in load(): a snapshot
			 * from fromHardware() or a profile built in code never
			 * went through load().
			 */
			const int percent = qBound(minPercent(), f.percent, 100);
			const bool done = f.automatic ? fans.setAuto(channel)
						      : fans.setPercent(channel, percent);
			if (!done) {
				if (error && ok)
					*error = fans.lastError();
				ok = false;
			}
		}
	}

	return ok;
}

bool Settings::adoptMissing(const Settings &other)
{
	bool changed = false;

	if (!m_hasLighting && other.m_hasLighting) {
		copyLighting(other);
		m_hasLighting = true;
		changed = true;
	}

	if (!m_hasFans && other.m_hasFans) {
		copyFans(other);
		m_hasFans = true;
		changed = true;
	}

	return changed;
}

void Settings::takeOver(const Settings &other)
{
	if (other.m_hasLighting)
		copyLighting(other);
	if (other.m_hasFans)
		copyFans(other);
}

void Settings::copyLighting(const Settings &other)
{
	for (int zone = 0; zone < LedController::ZoneCount; ++zone)
		this->zone(zone).setBehavior(other.zone(zone));
}

bool Settings::updateBackup(const QString &path, const Settings &found,
			    bool *complete)
{
	Settings backup;
	bool written = false;
	bool onDisk = false;

	/*
	 * A backup taken while the probe or the driver was missing only covers
	 * the other half. The missing half is added the first time it can be
	 * read - nothing has written to it before that, so it is still the
	 * original state.
	 */
	if (!backup.load(path)) {
		backup = found;
		written = (found.hasLighting() || found.hasFans()) &&
			  found.save(path);
		onDisk = written;
	} else if (backup.adoptMissing(found)) {
		written = backup.save(path);
		onDisk = written;
	} else {
		onDisk = true;
	}

	if (complete)
		*complete = onDisk && backup.hasLighting() && backup.hasFans();
	return written;
}
