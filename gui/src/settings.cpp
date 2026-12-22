/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 arn-c0de <arn-c0de@protonmail.com> */
#include "settings.h"

#include <QDir>
#include <QFileInfo>
#include <QSettings>

static const char *kConfigDir = "/etc/po7ctl";

Settings::Settings()
	: m_zones(LedController::ZoneCount)
	, m_fans(FanController::ChannelCount + 1)
{
	for (int zone = 0; zone < LedController::ZoneCount; ++zone)
		m_zones[zone].name = QStringLiteral("Zone %1").arg(zone);
}

QString Settings::configPath()
{
	return QString::fromLatin1(kConfigDir) + QStringLiteral("/po7cc.conf");
}

QString Settings::backupPath()
{
	return QString::fromLatin1(kConfigDir) + QStringLiteral("/backup.conf");
}

bool Settings::exists(const QString &path)
{
	return QFileInfo::exists(path);
}

Settings Settings::acerDefaults()
{
	Settings settings;

	for (int zone = 0; zone < LedController::ZoneCount; ++zone) {
		ZoneSetting &z = settings.m_zones[zone];
		z.on = true;
		z.color = QColor(0x00, 0xae, 0xc7);

		/* Only area 0 ships with an animation: effect 1, speed 5, duration 5. */
		z.effect   = (zone == 0) ? 1 : 0;
		z.speed    = (zone == 0) ? 5 : 0;
		z.duration = (zone == 0) ? 5 : 0;
		z.type     = 0;
	}

	for (int channel = 1; channel <= FanController::ChannelCount; ++channel)
		settings.m_fans[channel].automatic = true;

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
			ZoneSetting &z = settings.m_zones[zone];

			if (!state.valid) {
				settings.m_hasLighting = false;
				break;
			}

			z.on       = state.on;
			z.effect   = state.effect;
			z.speed    = state.speed;
			z.duration = state.duration;
			z.type     = state.type;
			z.color    = state.color;
		}
	}

	if (fans.available()) {
		settings.m_hasFans = true;

		for (int channel = 1; channel <= FanController::ChannelCount; ++channel) {
			FanSetting &f = settings.m_fans[channel];
			const int percent = fans.percent(channel);

			f.automatic = fans.isAuto(channel);
			if (percent >= 0)
				f.percent = percent;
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

	/*
	 * "General" with a capital: QSettings writes that group as [%General]
	 * whatever its case, and hands it back as "General". With lower-case
	 * keys the next process found none of them.
	 */
	m_applyAtStartup = ini.value(QStringLiteral("General/applyAtStartup"),
				     false).toBool();

	/*
	 * Files written before these keys existed describe both halves as far
	 * as anyone can tell, so a missing key means "captured".
	 */
	m_hasLighting = ini.value(QStringLiteral("General/hasLighting"),
				  true).toBool();
	m_hasFans = ini.value(QStringLiteral("General/hasFans"), true).toBool();
	m_allowLowSpeed = ini.value(QStringLiteral("General/allowLowSpeed"),
				    false).toBool();

	/*
	 * The file is read with root privileges and its values go straight to
	 * the hardware, so they get the same range check as anything typed on
	 * a command line. Every field is one byte on the wire; an out-of-range
	 * effect would shift the WMI payload and send a different command.
	 */
	for (int zone = 0; zone < LedController::ZoneCount; ++zone) {
		ini.beginGroup(QStringLiteral("zone%1").arg(zone));
		ZoneSetting &z = m_zones[zone];

		const QString name = ini.value(QStringLiteral("name"), z.name)
					     .toString().simplified();
		if (!name.isEmpty())
			z.name = name.left(MaxNameLength);

		z.on       = ini.value(QStringLiteral("on"), z.on).toBool();
		z.effect   = qBound(0, ini.value(QStringLiteral("effect"),
						 z.effect).toInt(),
				    LedController::MaxEffect);
		z.speed    = qBound(0, ini.value(QStringLiteral("speed"),
						 z.speed).toInt(), 255);
		z.duration = qBound(0, ini.value(QStringLiteral("duration"),
						 z.duration).toInt(), 255);
		z.type     = qBound(0, ini.value(QStringLiteral("type"),
						 z.type).toInt(), 255);

		const QString colour = ini.value(QStringLiteral("colour")).toString();
		if (QColor::isValidColorName(colour))
			z.color = QColor(colour);

		ini.endGroup();
	}

	for (int channel = 1; channel <= FanController::ChannelCount; ++channel) {
		ini.beginGroup(QStringLiteral("fan%1").arg(channel));
		FanSetting &f = m_fans[channel];

		f.automatic = ini.value(QStringLiteral("automatic"), f.automatic).toBool();

		/*
		 * An unreadable number ("40%", "abc") converts to 0, which would
		 * stop the fan when low speeds are allowed. The setpoint is then
		 * unknown, so the firmware keeps the channel.
		 */
		bool ok = false;
		const int percent = ini.value(QStringLiteral("percent"),
					      f.percent).toInt(&ok);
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
	ini.setValue(QStringLiteral("General/applyAtStartup"), m_applyAtStartup);
	ini.setValue(QStringLiteral("General/allowLowSpeed"), m_allowLowSpeed);
	ini.setValue(QStringLiteral("General/hasLighting"), m_hasLighting);
	ini.setValue(QStringLiteral("General/hasFans"), m_hasFans);

	for (int zone = 0; zone < LedController::ZoneCount; ++zone) {
		ini.beginGroup(QStringLiteral("zone%1").arg(zone));
		const ZoneSetting &z = m_zones[zone];

		ini.setValue(QStringLiteral("name"), z.name);
		ini.setValue(QStringLiteral("on"), z.on);
		ini.setValue(QStringLiteral("effect"), z.effect);
		ini.setValue(QStringLiteral("speed"), z.speed);
		ini.setValue(QStringLiteral("duration"), z.duration);
		ini.setValue(QStringLiteral("type"), z.type);
		ini.setValue(QStringLiteral("colour"), z.color.name());
		ini.endGroup();
	}

	for (int channel = 1; channel <= FanController::ChannelCount; ++channel) {
		ini.beginGroup(QStringLiteral("fan%1").arg(channel));
		const FanSetting &f = m_fans[channel];

		ini.setValue(QStringLiteral("automatic"), f.automatic);
		ini.setValue(QStringLiteral("percent"), f.percent);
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
			const ZoneSetting &z = m_zones[zone];

			/*
			 * Behaviour first: the colour of a zone running an
			 * animation would be overwritten by the animation, and
			 * setting it afterwards is what makes a static zone show
			 * the stored colour.
			 */
			if (!led.setBehavior(zone, z.on, z.effect, z.speed,
					     z.duration, z.type) ||
			    !led.setColor(zone, z.color)) {
				if (error && ok)
					*error = led.lastError();
				ok = false;
			}
		}
	}

	if (m_hasFans && fans.available()) {
		for (int channel = 1; channel <= FanController::ChannelCount; ++channel) {
			const FanSetting &f = m_fans[channel];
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
		for (int zone = 0; zone < LedController::ZoneCount; ++zone) {
			const QString name = m_zones[zone].name;
			m_zones[zone] = other.m_zones[zone];
			m_zones[zone].name = name;
		}
		m_hasLighting = true;
		changed = true;
	}

	if (!m_hasFans && other.m_hasFans) {
		for (int channel = 1; channel <= FanController::ChannelCount; ++channel)
			m_fans[channel] = other.m_fans[channel];
		m_hasFans = true;
		changed = true;
	}

	return changed;
}
