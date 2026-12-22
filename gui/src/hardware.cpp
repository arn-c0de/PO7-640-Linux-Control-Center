/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 arn-c0de <arn-c0de@protonmail.com> */
#include "hardware.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>

#include <unistd.h>

#include <cmath>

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

bool LedController::available(QString *why) const
{
	/*
	 * /sys/kernel/debug is 0700 root, so an unprivileged process cannot even
	 * traverse it and every stat() below would claim the file is missing.
	 * Say what is actually wrong instead.
	 */
	if (geteuid() != 0) {
		if (why)
			*why = QObject::tr("Not running as root: lighting is read-only. "
					   "Start the program with po7cc-launcher.");
		return false;
	}

	QFileInfo info(m_callPath);

	if (!info.exists()) {
		if (why)
			*why = QObject::tr("%1 is missing. Load the probe with:\n"
					   "sudo make -C research/probe load-rw")
				       .arg(m_callPath);
		return false;
	}
	if (!info.isWritable()) {
		if (why)
			*why = QObject::tr("%1 is not writable. Start this program as root.")
				       .arg(m_callPath);
		return false;
	}
	return true;
}

bool LedController::call(int method, int length, const QString &payload,
			 QString *reply)
{
	const QString line = QStringLiteral("%1 %2 %3\n")
				     .arg(method).arg(length).arg(payload);

	QFile out(m_callPath);
	if (!out.open(QIODevice::WriteOnly)) {
		m_error = QObject::tr("cannot open %1 for writing: %2")
				  .arg(m_callPath, out.errorString());
		return false;
	}
	const QByteArray bytes = line.toLatin1();
	const qint64 written = out.write(bytes);
	const bool flushed = out.flush();
	out.close();

	if (written != bytes.size() || !flushed) {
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

/*
 * SetGamingLedBehavior (method 5), ten input bytes:
 *   u16 area mask, u8 status, u16 effect | 0x0700, u8 speed, u8 duration,
 *   u8 type, u16 reserved
 */
bool LedController::setBehavior(int zone, bool on, int effect,
				int speed, int duration, int type)
{
	if (zone < 0 || zone >= ZoneCount)
		return false;

	/*
	 * Every field is one byte on the wire and is formatted with two hex
	 * digits. A value that does not fit produces a third digit, which
	 * shifts everything after it and sends a different command than the
	 * one asked for - so refuse rather than pack it.
	 */
	if (effect < 0 || effect > MaxEffect) {
		m_error = QObject::tr("effect %1 is out of range (0 to %2)")
				  .arg(effect).arg(MaxEffect);
		return false;
	}

	normalizeEffect(effect, &speed, &duration, &type);

	const QString payload = QStringLiteral("%1%2%3%4%5%6%7")
		.arg(kZoneMask[zone], 2, 16, QLatin1Char('0'))
		.arg(QStringLiteral("00"))
		.arg(on ? 1 : 0, 2, 16, QLatin1Char('0'))
		.arg(effect, 2, 16, QLatin1Char('0'))
		.arg(QStringLiteral("07"))
		.arg(QStringLiteral("%1%2%3")
			     .arg(speed, 2, 16, QLatin1Char('0'))
			     .arg(duration, 2, 16, QLatin1Char('0'))
			     .arg(type, 2, 16, QLatin1Char('0')))
		.arg(QStringLiteral("0000"));

	return call(5, 10, payload, nullptr);
}

/* SetGamingRgbSetting (method 7): u16 area mask, u8 r, u8 g, u8 b, u8 pad[3] */
bool LedController::setColor(int zone, const QColor &color)
{
	if (zone < 0 || zone >= ZoneCount)
		return false;

	const QString payload = QStringLiteral("%1%2%3%4%5%6")
		.arg(kZoneMask[zone], 2, 16, QLatin1Char('0'))
		.arg(QStringLiteral("00"))
		.arg(color.red(), 2, 16, QLatin1Char('0'))
		.arg(color.green(), 2, 16, QLatin1Char('0'))
		.arg(color.blue(), 2, 16, QLatin1Char('0'))
		.arg(QStringLiteral("000000"));

	return call(7, 8, payload, nullptr);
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
	if (zone < 0 || zone >= ZoneCount)
		return state;

	const QString mask = QStringLiteral("%1")
		.arg(kZoneMask[zone], 2, 16, QLatin1Char('0'));

	QString reply;
	if (call(6, 8, mask + QStringLiteral("00000000000000"), &reply)) {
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

	if (call(8, 4, mask + QStringLiteral("000000"), &reply)) {
		const QVector<int> b = parseOutBytes(reply);
		if (b.size() >= 5)
			state.color = QColor(b[2], b[3], b[4]);
	}

	return state;
}

bool LedController::effectSupported(int zone, int effect)
{
	if (zone < 0 || zone >= ZoneCount || effect < 0 || effect > MaxEffect)
		return false;
	return (zoneEffectBits(zone) >> effect) & 1u;
}

QVector<int> LedController::supportedEffects(int zone)
{
	QVector<int> list;
	for (int effect = 0; effect <= MaxEffect; ++effect)
		if (effectSupported(zone, effect))
			list.append(effect);
	return list;
}

bool LedController::effectUsesSpeed(int effect)
{
	switch (effect) {
	case 1: case 2: case 3: case 9:
	case 6: case 7: case 8:
	case 19: case 20:
		return true;
	default:
		return false;
	}
}

bool LedController::effectUsesDuration(int effect)
{
	return effectUsesSpeed(effect);
}

bool LedController::effectUsesType(int effect)
{
	switch (effect) {
	case 1: case 2: case 3: case 9:
	case 15: case 17:
		return true;
	default:
		return false;   /* 19 and 20 are forced to 1, not user supplied */
	}
}

void LedController::normalizeEffect(int effect, int *speed, int *duration, int *type)
{
	switch (effect) {
	case 0: case 4: case 5: case 10: case 11: case 12:
	case 13: case 14: case 16: case 18:
		*speed = 0; *duration = 0; *type = 0;
		break;
	case 6: case 7: case 8:
		*type = 0;
		break;
	case 15: case 17:
		*speed = 0; *duration = 0;
		break;
	case 19: case 20:
		*type = 1;
		break;
	default:
		break;   /* 1, 2, 3, 9 keep every field */
	}

	*speed    = qBound(0, *speed, 255);
	*duration = qBound(0, *duration, 255);
	*type     = qBound(0, *type, 255);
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

bool FanController::readAttr(const QString &attr, long *value)
{
	if (m_path.isEmpty())
		return false;

	QFile file(m_path + QLatin1Char('/') + attr);
	if (!file.open(QIODevice::ReadOnly))
		return false;

	bool ok = false;
	const long parsed = QString::fromLatin1(file.readAll()).trimmed().toLong(&ok);
	file.close();
	if (!ok)
		return false;

	*value = parsed;
	return true;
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

int FanController::rpm(int channel)
{
	long value = 0;
	if (!readAttr(QStringLiteral("fan%1_input").arg(channel), &value))
		return -1;
	return int(value);
}

int FanController::percent(int channel)
{
	long value = 0;
	if (!readAttr(QStringLiteral("pwm%1").arg(channel), &value))
		return -1;
	return pwmToPercent(value);
}

bool FanController::isAuto(int channel)
{
	long value = 0;
	if (!readAttr(QStringLiteral("pwm%1_enable").arg(channel), &value))
		return true;
	return value != 1;   /* 1 = manual, 2 = firmware */
}

double FanController::temperature(int index)
{
	long value = 0;
	if (!readAttr(QStringLiteral("temp%1_input").arg(index), &value))
		return std::nan("");
	return double(value) / 1000.0;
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
