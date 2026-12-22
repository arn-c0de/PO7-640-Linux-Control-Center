/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 arn-c0de <arn-c0de@protonmail.com> */
#include "hardware.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QVector>

#include <unistd.h>

#include <array>

/* Area bit masks, low 16 bits of the first u64. */
static const unsigned char kZoneMask[LedController::ZoneCount] = {
	0x01, 0x02, 0x04, 0x08, 0x10, 0x20
};

/* Bit sets returned by GetLightingPatternArea (method 4) on this PO7-640. */
static unsigned int zoneEffectBits(int zone)
{
	switch (zone) {
	case 0:  return 0x0387ffu;
	case 1:  return 0x1c7c0fu;
	default: return 0x007c0fu;
	}
}

LedController::LedController(const QString &callPath)
	: m_callPath(callPath)
{
}

QString LedController::whyUnavailable() const
{
	/*
	 * /sys/kernel/debug is 0700 root, so an unprivileged process cannot even
	 * traverse it and every stat() below would claim the file is missing.
	 * Say what is actually wrong instead.
	 */
	if (geteuid() != 0)
		return QObject::tr("Not running as root: lighting is read-only. "
				   "Start the program with po7cc-launcher.");

	const QFileInfo info(m_callPath);

	if (!info.exists())
		return QObject::tr("%1 is missing. Load the probe with:\n"
				   "sudo make -C research/probe load-rw")
			.arg(m_callPath);
	if (!info.isWritable())
		return QObject::tr("%1 is not writable. Start this program as root.")
			.arg(m_callPath);
	return QString();
}

/*
 * The probe takes "<method> <length> <hex bytes>". Building the line from the
 * bytes themselves keeps the length and the digits in step: a field can never
 * come out a digit too wide and shift everything behind it.
 */
bool LedController::call(int method, const QByteArray &input, QString *reply)
{
	const QByteArray line = QByteArray::number(method) + ' ' +
				QByteArray::number(input.size()) + ' ' +
				input.toHex() + '\n';

	QFile out(m_callPath);
	if (!out.open(QIODevice::WriteOnly)) {
		m_error = QObject::tr("cannot open %1 for writing: %2")
				  .arg(m_callPath, out.errorString());
		return false;
	}
	const qint64 written = out.write(line);
	const bool flushed = out.flush();
	out.close();

	if (written != line.size() || !flushed) {
		m_error = QObject::tr("WMI method %1 rejected: %2")
				  .arg(method).arg(out.errorString());
		return false;
	}

	if (!reply)
		return true;

	QFile in(m_callPath);
	if (!in.open(QIODevice::ReadOnly)) {
		m_error = QObject::tr("cannot read back %1: %2")
				  .arg(m_callPath, in.errorString());
		return false;
	}
	*reply = QString::fromLatin1(in.readAll()).trimmed();
	in.close();

	if (reply->contains(QStringLiteral("error="))) {
		m_error = QObject::tr("WMI method %1: %2").arg(method).arg(*reply);
		return false;
	}
	return true;
}

/* Every method starts with the u16 area mask; the rest is zero until set. */
static QByteArray zoneInput(int zone, int size)
{
	QByteArray input(size, '\0');
	input[0] = char(kZoneMask[zone]);
	return input;
}

/*
 * SetGamingLedBehavior (method 5), ten input bytes:
 *   u16 area mask, u8 status, u16 effect | 0x0700, u8 speed, u8 duration,
 *   u8 type, u16 reserved
 */
bool LedController::setBehavior(int zone, const ZoneBehavior &behavior)
{
	if (!validZone(zone))
		return false;

	/* The effect is one byte on the wire; refuse what does not fit. */
	if (behavior.effect < 0 || behavior.effect > MaxEffect) {
		m_error = QObject::tr("effect %1 is out of range (0 to %2)")
				  .arg(behavior.effect).arg(MaxEffect);
		return false;
	}

	const ZoneBehavior wire = normalized(behavior);

	QByteArray input = zoneInput(zone, 10);
	input[2] = char(wire.on ? 1 : 0);
	input[3] = char(wire.effect);
	input[4] = 0x07;
	input[5] = char(wire.speed);
	input[6] = char(wire.duration);
	input[7] = char(wire.type);

	return call(5, input, nullptr);
}

/* SetGamingRgbSetting (method 7): u16 area mask, u8 r, u8 g, u8 b, u8 pad[3] */
bool LedController::setColor(int zone, const QColor &color)
{
	if (!validZone(zone))
		return false;

	QByteArray input = zoneInput(zone, 8);
	input[2] = char(color.red());
	input[3] = char(color.green());
	input[4] = char(color.blue());

	return call(7, input, nullptr);
}

/* "gaming method=6 len=8 out=[00 01 01 03 ...]" */
static QVector<int> parseOutBytes(const QString &reply)
{
	QVector<int> bytes;
	const int at = reply.indexOf(QStringLiteral("out="));
	if (at < 0)
		return bytes;

	QString blob = reply.mid(at + 4).trimmed();
	blob.remove(QLatin1Char('['));
	blob.remove(QLatin1Char(']'));

	static const QRegularExpression sep(QStringLiteral("[\\s,]+"));
	const QStringList parts = blob.split(sep, Qt::SkipEmptyParts);
	for (const QString &part : parts) {
		bool ok = false;
		const int value = part.toInt(&ok, 16);

		/*
		 * Anything that is not one byte means the reply is not in the
		 * format assumed here. Dropping just that token would shift
		 * every later field by one, so the whole reply is discarded.
		 */
		if (!ok || value < 0 || value > 0xff)
			return QVector<int>();
		bytes.append(value);
	}
	return bytes;
}

ZoneState LedController::readState(int zone)
{
	ZoneState state;
	if (!validZone(zone))
		return state;

	QString reply;
	if (call(6, zoneInput(zone, 8), &reply)) {
		const QVector<int> b = parseOutBytes(reply);
		if (b.size() >= 8) {
			state.on       = b[2] != 0;
			state.effect   = b[3];
			state.speed    = b[5];
			state.duration = b[6];
			state.type     = b[7];
			state.valid    = true;
		}
	}

	if (call(8, zoneInput(zone, 4), &reply)) {
		const QVector<int> b = parseOutBytes(reply);
		if (b.size() >= 5)
			state.color = QColor(b[2], b[3], b[4]);
	}

	return state;
}

bool LedController::effectSupported(int zone, int effect)
{
	if (!validZone(zone) || effect < 0 || effect > MaxEffect)
		return false;
	return (zoneEffectBits(zone) >> effect) & 1u;
}

ZoneBehavior LedController::acerDefault(int zone)
{
	ZoneBehavior behavior;

	behavior.on = true;
	if (zone == 0) {
		behavior.effect = 1;
		behavior.speed = 5;
		behavior.duration = 5;
	}
	return behavior;
}

/*
 * Which fields each effect takes. One table for the three questions asked of
 * it: what the sliders offer, and what normalized() zeroes or forces.
 * research/led/po7-led.sh carries the same table in normalize_effect_fields.
 */
enum EffectField : unsigned char {
	UsesSpeed  = 1,   /* speed and duration always go together */
	UsesType   = 2,
	ForcesType = 4,   /* type is sent as 1, not user supplied */
	Unverified = 8,   /* in no area's capability set; sent as given */
};

static constexpr std::array<unsigned char, LedController::MaxEffect + 1> kEffectFields = {
	/*  0 */ 0,
	/*  1 */ UsesSpeed | UsesType,
	/*  2 */ UsesSpeed | UsesType,
	/*  3 */ UsesSpeed | UsesType,
	/*  4 */ 0,
	/*  5 */ 0,
	/*  6 */ UsesSpeed,
	/*  7 */ UsesSpeed,
	/*  8 */ UsesSpeed,
	/*  9 */ UsesSpeed | UsesType,
	/* 10 */ 0,
	/* 11 */ 0,
	/* 12 */ 0,
	/* 13 */ 0,
	/* 14 */ 0,
	/* 15 */ UsesType,
	/* 16 */ 0,
	/* 17 */ UsesType,
	/* 18 */ 0,
	/* 19 */ UsesSpeed | ForcesType,
	/* 20 */ UsesSpeed | ForcesType,
	/* 21 */ Unverified,
	/* 22 */ Unverified,
	/* 23 */ Unverified,
};

static unsigned effectFields(int effect)
{
	if (effect < 0 || effect > LedController::MaxEffect)
		return Unverified;
	return kEffectFields[size_t(effect)];
}

bool LedController::effectUsesSpeed(int effect)
{
	return effectFields(effect) & UsesSpeed;
}

bool LedController::effectUsesDuration(int effect)
{
	return effectUsesSpeed(effect);
}

bool LedController::effectUsesType(int effect)
{
	return effectFields(effect) & UsesType;
}

ZoneBehavior LedController::normalized(const ZoneBehavior &behavior)
{
	const unsigned fields = effectFields(behavior.effect);
	ZoneBehavior wire = behavior;

	if (!(fields & Unverified)) {
		if (!(fields & UsesSpeed)) {
			wire.speed = 0;
			wire.duration = 0;
		}
		if (fields & ForcesType)
			wire.type = 1;
		else if (!(fields & UsesType))
			wire.type = 0;
	}

	wire.speed    = qBound(0, wire.speed, 255);
	wire.duration = qBound(0, wire.duration, 255);
	wire.type     = qBound(0, wire.type, 255);
	return wire;
}

static bool isOurHwmon(const QString &dir)
{
	QFile name(dir + QStringLiteral("/name"));
	if (!name.open(QIODevice::ReadOnly))
		return false;
	return QString::fromLatin1(name.readAll()).trimmed() ==
	       QStringLiteral("predator_orion");
}

FanController::FanController()
{
	locate();
}

bool FanController::locate()
{
	const QString root = QStringLiteral("/sys/class/hwmon");
	const QStringList entries =
		QDir(root).entryList(QDir::Dirs | QDir::NoDotAndDotDot);

	m_path.clear();
	for (const QString &entry : entries) {
		const QString dir = root + QLatin1Char('/') + entry;
		if (isOurHwmon(dir)) {
			m_path = dir;
			return true;
		}
	}
	return false;
}

bool FanController::refresh()
{
	if (!m_path.isEmpty() && isOurHwmon(m_path))
		return true;
	return locate();
}

int FanController::percentToPwm(int percent)
{
	return (qBound(0, percent, 100) * 255 + 50) / 100;
}

int FanController::pwmToPercent(long pwm)
{
	return int((qBound(0L, pwm, 255L) * 100 + 127) / 255);
}

std::optional<long> FanController::readAttr(const QString &attr)
{
	if (m_path.isEmpty())
		return std::nullopt;

	QFile file(m_path + QLatin1Char('/') + attr);
	if (!file.open(QIODevice::ReadOnly))
		return std::nullopt;

	bool ok = false;
	const long value = QString::fromLatin1(file.readAll()).trimmed().toLong(&ok);
	if (!ok)
		return std::nullopt;
	return value;
}

bool FanController::writeAttr(const QString &attr, long value)
{
	if (m_path.isEmpty()) {
		m_error = QObject::tr("the predator_orion hwmon device was not found");
		return false;
	}

	QFile file(m_path + QLatin1Char('/') + attr);
	if (!file.open(QIODevice::WriteOnly)) {
		m_error = QObject::tr("cannot write %1: %2")
				  .arg(attr, file.errorString());
		return false;
	}
	const QByteArray bytes = QByteArray::number(qlonglong(value)) + '\n';
	const bool ok = file.write(bytes) == bytes.size() && file.flush();
	if (!ok)
		m_error = QObject::tr("cannot write %1: %2")
				  .arg(attr, file.errorString());
	file.close();
	return ok;
}

std::optional<int> FanController::rpm(int channel)
{
	if (const auto value = readAttr(QStringLiteral("fan%1_input").arg(channel)))
		return int(*value);
	return std::nullopt;
}

std::optional<int> FanController::percent(int channel)
{
	if (const auto value = readAttr(QStringLiteral("pwm%1").arg(channel)))
		return pwmToPercent(*value);
	return std::nullopt;
}

bool FanController::isAuto(int channel)
{
	/* 1 = manual, 2 = firmware; unreadable counts as firmware. */
	return readAttr(QStringLiteral("pwm%1_enable").arg(channel)).value_or(2) != 1;
}

std::optional<double> FanController::temperature(int index)
{
	if (const auto value = readAttr(QStringLiteral("temp%1_input").arg(index)))
		return double(*value) / 1000.0;
	return std::nullopt;
}

/* Writing pwmN implicitly takes the channel into manual mode. */
bool FanController::setPercent(int channel, int percent)
{
	return writeAttr(QStringLiteral("pwm%1").arg(channel),
			 percentToPwm(percent));
}

bool FanController::setAuto(int channel)
{
	return writeAttr(QStringLiteral("pwm%1_enable").arg(channel), 2);
}
