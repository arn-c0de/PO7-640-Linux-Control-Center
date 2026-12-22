/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 arn-c0de <arn-c0de@protonmail.com> */
/*
 * Hardware-free tests. Nothing here opens /sys or the probe: the LED
 * controller is pointed at a scratch file, and no Settings object is applied
 * to a controller, so running this on a real PO7-640 changes nothing.
 */
#include <QFile>
#include <QTemporaryDir>
#include <QtTest>

#include "hardware.h"
#include "sessionenv.h"
#include "settings.h"

class Po7ccTest : public QObject {
	Q_OBJECT

private:
	static QByteArray contents(const QString &path)
	{
		QFile file(path);
		return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
	}

	static bool writeFile(const QString &path, const QByteArray &text)
	{
		QFile file(path);
		return file.open(QIODevice::WriteOnly) &&
		       file.write(text) == text.size();
	}

private slots:
	void percentSurvivesRoundTrip()
	{
		for (int percent = 0; percent <= 100; ++percent) {
			const int pwm = FanController::percentToPwm(percent);
			QVERIFY(pwm >= 0 && pwm <= 255);
			QCOMPARE(FanController::pwmToPercent(pwm), percent);
		}
		QCOMPARE(FanController::percentToPwm(100), 255);
		QCOMPARE(FanController::percentToPwm(0), 0);
		QCOMPARE(FanController::percentToPwm(250), 255);
		QCOMPARE(FanController::percentToPwm(-3), 0);
	}

	/* Same vectors as research/led/test-po7-led.sh. */
	void ledPayloads()
	{
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString call = dir.filePath(QStringLiteral("call"));
		LedController led(call);

		QVERIFY(led.setBehavior(0, false, 1, 5, 5, 0));
		QCOMPARE(contents(call), QByteArray("5 10 01000001070505000000\n"));

		QVERIFY(led.setBehavior(3, true, 3, 9, 8, 7));
		QCOMPARE(contents(call), QByteArray("5 10 08000103070908070000\n"));

		/* Fields the effect does not use are zeroed, 19 forces type 1. */
		QVERIFY(led.setBehavior(0, true, 7, 6, 5, 9));
		QCOMPARE(contents(call), QByteArray("5 10 01000107070605000000\n"));
		QVERIFY(led.setBehavior(1, true, 19, 5, 5, 0));
		QCOMPARE(contents(call), QByteArray("5 10 02000113070505010000\n"));
		QVERIFY(led.setBehavior(0, true, 15, 6, 7, 8));
		QCOMPARE(contents(call), QByteArray("5 10 0100010f070000080000\n"));
		QVERIFY(led.setBehavior(0, true, 4, 5, 5, 0));
		QCOMPARE(contents(call), QByteArray("5 10 01000104070000000000\n"));

		/* A full byte must stay two digits. */
		QVERIFY(led.setBehavior(5, true, 1, 255, 300, 255));
		QCOMPARE(contents(call), QByteArray("5 10 2000010107ffffff0000\n"));

		QVERIFY(led.setColor(2, QColor(0x12, 0x34, 0xab)));
		QCOMPARE(contents(call), QByteArray("7 8 04001234ab000000\n"));

		/* Out of range must be refused, not packed into a wider field. */
		QVERIFY(!led.setBehavior(0, true, 24, 0, 0, 0));
		QVERIFY(!led.setBehavior(6, true, 0, 0, 0, 0));
		QVERIFY(!led.setColor(-1, Qt::white));
	}

	/* What the sliders offer has to match what normalizeEffect() keeps. */
	void effectFieldsAgreeWithNormalisation()
	{
		for (int effect = 0; effect <= 20; ++effect) {
			ZoneBehavior asked;
			asked.on = true;
			asked.effect = effect;
			asked.speed = 9;
			asked.duration = 8;
			asked.type = 7;
			asked.color = QColor(Qt::red);
			const ZoneBehavior wire = LedController::normalized(asked);

			const bool usesSpeed = LedController::effectUsesSpeed(effect);
			QCOMPARE(LedController::effectUsesDuration(effect), usesSpeed);
			QCOMPARE(wire.speed, usesSpeed ? 9 : 0);
			QCOMPARE(wire.duration, usesSpeed ? 8 : 0);

			if (LedController::effectUsesType(effect))
				QCOMPARE(wire.type, 7);
			else
				QCOMPARE(wire.type, effect == 19 || effect == 20 ? 1 : 0);

			/* Nothing else is touched. */
			QVERIFY(wire.on);
			QCOMPARE(wire.effect, effect);
			QCOMPARE(wire.color, QColor(Qt::red));
		}
	}

	void acerDefaultProfile()
	{
		const ZoneBehavior first = LedController::acerDefault(0);
		QVERIFY(first.on);
		QCOMPARE(first.effect, 1);
		QCOMPARE(first.speed, 5);
		QCOMPARE(first.duration, 5);
		QCOMPARE(first.type, 0);
		QCOMPARE(first.color, kAcerColor);

		for (int zone = 1; zone < LedController::ZoneCount; ++zone) {
			const ZoneBehavior rest = LedController::acerDefault(zone);
			QVERIFY(rest.on);
			QCOMPARE(rest.effect, 0);
			QCOMPARE(rest.speed, 0);
			QCOMPARE(rest.duration, 0);
			QVERIFY(LedController::effectSupported(zone, rest.effect));
		}
	}

	void effectTable()
	{
		QVERIFY(LedController::effectSupported(0, 4));
		QVERIFY(!LedController::effectSupported(1, 4));
		QVERIFY(LedController::effectSupported(1, 19));
		QVERIFY(!LedController::effectSupported(2, 19));
		QVERIFY(!LedController::effectSupported(0, 24));
	}

	void settingsRoundTrip()
	{
		QTemporaryDir dir;
		const QString path = dir.filePath(QStringLiteral("sub/po7cc.conf"));

		Settings out = Settings::acerDefaults();
		out.setApplyAtStartup(true);
		out.zone(2).name = QStringLiteral("Front strip");
		out.zone(2).color = QColor(0x10, 0x20, 0x30);
		out.fan(3).automatic = false;
		out.fan(3).percent = 65;
		QVERIFY(out.save(path));

		Settings in;
		QVERIFY(in.load(path));
		QVERIFY(in.applyAtStartup());
		QVERIFY(in.hasLighting());
		QVERIFY(in.hasFans());
		QCOMPARE(in.zone(2).name, QStringLiteral("Front strip"));
		QCOMPARE(in.zone(2).color, QColor(0x10, 0x20, 0x30));
		QCOMPARE(in.zone(0).effect, 1);
		QVERIFY(!in.fan(3).automatic);
		QCOMPARE(in.fan(3).percent, 65);
	}

	/*
	 * QSettings shares what it holds for a path within one process. Reading
	 * a copy is what the next start of the program sees.
	 */
	void generalKeysSurviveARestart()
	{
		QTemporaryDir dir;
		const QString path = dir.filePath(QStringLiteral("po7cc.conf"));
		const QString copy = dir.filePath(QStringLiteral("copy.conf"));

		Settings out;
		out.setApplyAtStartup(true);
		out.setAllowLowSpeed(true);
		QVERIFY(out.save(path));
		QVERIFY(QFile::copy(path, copy));

		Settings in;
		QVERIFY(in.load(copy));
		QVERIFY(in.applyAtStartup());
		QVERIFY(in.allowLowSpeed());
		QVERIFY(!in.hasLighting());
		QVERIFY(!in.hasFans());
	}

	void missingFileIsNotLoaded()
	{
		Settings settings;
		QVERIFY(!settings.load(QStringLiteral("/nonexistent/po7cc.conf")));
	}

	/* A fresh object knows nothing, and that survives being saved. */
	void uncapturedHalvesStayUncaptured()
	{
		QTemporaryDir dir;
		const QString path = dir.filePath(QStringLiteral("backup.conf"));

		Settings blank;
		QVERIFY(!blank.hasLighting());
		QVERIFY(!blank.hasFans());
		QVERIFY(blank.save(path));

		Settings in = Settings::acerDefaults();
		QVERIFY(in.load(path));
		QVERIFY(!in.hasLighting());
		QVERIFY(!in.hasFans());
	}

	/* Files from before the keys existed count as complete. */
	void legacyFileCountsAsCaptured()
	{
		QTemporaryDir dir;
		const QString path = dir.filePath(QStringLiteral("old.conf"));
		QVERIFY(writeFile(path, "[general]\napplyAtStartup=true\n\n"
					"[fan1]\nautomatic=false\npercent=70\n"));

		Settings in;
		QVERIFY(in.load(path));
		QVERIFY(in.hasLighting());
		QVERIFY(in.hasFans());
		QCOMPARE(in.fan(1).percent, 70);
	}

	void loadClampsWhatGoesToTheHardware()
	{
		QTemporaryDir dir;
		const QString path = dir.filePath(QStringLiteral("hostile.conf"));
		QVERIFY(writeFile(path,
			"[zone0]\neffect=4096\nspeed=-7\nduration=999\ntype=abc\n"
			"colour=not-a-colour\nname=" + QByteArray(500, 'x') + "\n"
			"[fan1]\nautomatic=false\npercent=0\n"
			"[fan2]\nautomatic=false\npercent=5000\n"));

		Settings in;
		QVERIFY(in.load(path));
		QCOMPARE(in.zone(0).effect, LedController::MaxEffect);
		QCOMPARE(in.zone(0).speed, 0);
		QCOMPARE(in.zone(0).duration, 255);
		QCOMPARE(in.zone(0).type, 0);
		QVERIFY(in.zone(0).color.isValid());
		QCOMPARE(in.zone(0).name.size(), Settings::MaxNameLength);

		/* 0 % without the saved opt-in is raised to the floor. */
		QCOMPARE(in.fan(1).percent, FanController::LowSpeedPercent);
		QCOMPARE(in.fan(2).percent, 100);
	}

	void lowSpeedNeedsTheSavedOptIn()
	{
		QTemporaryDir dir;
		const QString path = dir.filePath(QStringLiteral("low.conf"));

		Settings out = Settings::acerDefaults();
		out.setAllowLowSpeed(true);
		out.fan(1).automatic = false;
		out.fan(1).percent = 5;
		QVERIFY(out.save(path));

		Settings in;
		QVERIFY(in.load(path));
		QCOMPARE(in.fan(1).percent, 5);
	}

	/* A typo must not turn into 0 % once low speeds are allowed. */
	void unreadablePercentLeavesTheFanToTheFirmware()
	{
		QTemporaryDir dir;
		const QString path = dir.filePath(QStringLiteral("typo.conf"));
		QVERIFY(writeFile(path,
			"[%General]\nallowLowSpeed=true\n\n"
			"[fan1]\nautomatic=false\npercent=40%\n\n"
			"[fan2]\nautomatic=false\npercent=\n\n"
			"[fan3]\nautomatic=false\npercent=0\n"));

		Settings in;
		QVERIFY(in.load(path));
		QVERIFY(in.allowLowSpeed());
		QVERIFY(in.fan(1).automatic);
		QVERIFY(in.fan(1).percent > 0);
		QVERIFY(in.fan(2).automatic);
		QVERIFY(!in.fan(3).automatic);
		QCOMPARE(in.fan(3).percent, 0);
	}

	void adoptMissingFillsOnlyWhatIsMissing()
	{
		Settings found = Settings::acerDefaults();
		found.zone(1).color = QColor(Qt::red);
		found.fan(2).automatic = false;
		found.fan(2).percent = 80;

		Settings blank;
		blank.zone(1).name = QStringLiteral("Logo");
		QVERIFY(blank.adoptMissing(found));
		QVERIFY(blank.hasLighting());
		QVERIFY(blank.hasFans());
		QCOMPARE(blank.zone(1).color, QColor(Qt::red));
		QCOMPARE(blank.zone(1).name, QStringLiteral("Logo"));
		QCOMPARE(blank.fan(2).percent, 80);

		/* Already complete: nothing is overwritten. */
		Settings other = Settings::acerDefaults();
		other.zone(1).color = QColor(Qt::green);
		QVERIFY(!blank.adoptMissing(other));
		QCOMPARE(blank.zone(1).color, QColor(Qt::red));

		/* A source that knows nothing contributes nothing. */
		Settings empty, target;
		QVERIFY(!target.adoptMissing(empty));
		QVERIFY(!target.hasLighting());
	}

private:
	/* A profile that knows the fans but was saved without the probe loaded. */
	static Settings fansOnly(const QString &path, int percent)
	{
		Settings settings;
		if (!writeFile(path, "[%General]\nhasLighting=false\nhasFans=true\n"
				     "[fan2]\nautomatic=false\npercent=" +
				     QByteArray::number(percent) + "\n"))
			return settings;
		settings.load(path);
		return settings;
	}

private slots:
	/* A restore copies what the source knows, and leaves the labels alone. */
	void takeOverCopiesCapturedHalvesOnly()
	{
		QTemporaryDir dir;

		Settings profile = Settings::acerDefaults();
		profile.zone(3).name = QStringLiteral("Top");
		profile.zone(3).color = QColor(Qt::red);

		const Settings source = fansOnly(dir.filePath(QStringLiteral("f.conf")), 45);
		QVERIFY(source.hasFans());
		QVERIFY(!source.hasLighting());

		profile.takeOver(source);
		QCOMPARE(profile.fan(2).percent, 45);
		QVERIFY(!profile.fan(2).automatic);
		QCOMPARE(profile.zone(3).color, QColor(Qt::red));

		profile.takeOver(Settings::acerDefaults());
		QCOMPARE(profile.zone(3).color, kAcerColor);
		QCOMPARE(profile.zone(3).name, QStringLiteral("Top"));
		QVERIFY(profile.fan(2).automatic);

		/* What a blank profile counts as captured does not change. */
		Settings blank;
		blank.takeOver(Settings::acerDefaults());
		QVERIFY(!blank.hasLighting());
		QVERIFY(!blank.hasFans());
	}

	void backupIsWrittenOnceAndOnlyCompleted()
	{
		QTemporaryDir dir;
		const QString path = dir.filePath(QStringLiteral("backup.conf"));
		const QString copy = dir.filePath(QStringLiteral("copy.conf"));

		bool complete = true;

		/* Nothing could be read: no file, so a later run can still back up. */
		QVERIFY(!Settings::updateBackup(path, Settings(), &complete));
		QVERIFY(!QFile::exists(path));
		QVERIFY(!complete);

		/* First run with only the fan driver loaded. */
		complete = true;
		QVERIFY(Settings::updateBackup(
			path, fansOnly(dir.filePath(QStringLiteral("f.conf")), 60),
			&complete));
		QVERIFY(!complete);

		/* Still no probe: nothing to add, and still not complete. */
		complete = true;
		QVERIFY(!Settings::updateBackup(
			path, fansOnly(dir.filePath(QStringLiteral("g.conf")), 70),
			&complete));
		QVERIFY(!complete);

		/* Later the probe is there too: lighting is added, fans are kept. */
		Settings later = Settings::acerDefaults();
		later.zone(1).color = QColor(Qt::green);
		later.fan(2).percent = 90;
		QVERIFY(Settings::updateBackup(path, later, &complete));
		QVERIFY(complete);

		QVERIFY(QFile::copy(path, copy));
		Settings backup;
		QVERIFY(backup.load(copy));
		QVERIFY(backup.hasLighting());
		QVERIFY(backup.hasFans());
		QCOMPARE(backup.zone(1).color, QColor(Qt::green));
		QCOMPARE(backup.fan(2).percent, 60);
		QVERIFY(!backup.fan(2).automatic);

		/* Complete now: whatever is found afterwards changes nothing. */
		Settings changed = Settings::acerDefaults();
		changed.zone(1).color = QColor(Qt::blue);
		const QByteArray before = contents(path);
		complete = false;
		QVERIFY(!Settings::updateBackup(path, changed, &complete));
		QVERIFY(complete);
		QCOMPARE(contents(path), before);
	}

	void firstBackupIsWhatWasFound()
	{
		QTemporaryDir dir;
		const QString path = dir.filePath(QStringLiteral("etc/backup.conf"));

		Settings found = Settings::acerDefaults();
		found.zone(4).color = QColor(Qt::magenta);
		bool complete = false;
		QVERIFY(Settings::updateBackup(path, found, &complete));
		QVERIFY(complete);

		Settings backup;
		QVERIFY(backup.load(path));
		QCOMPARE(backup.zone(4).color, QColor(Qt::magenta));
		QVERIFY(backup.hasLighting() && backup.hasFans());
	}

	/* Every variable the launcher passes has to be one the program accepts. */
	void launcherPassesOnlyAcceptedNames()
	{
		const QList<QByteArray> names = QByteArray(PO7CC_SESSION_VARS).split(' ');
		QVERIFY(!names.isEmpty());
		for (const QByteArray &name : names)
			QVERIFY2(SessionEnv::isAllowedName(name), name.constData());
		QVERIFY(!SessionEnv::isAllowedName("LD_PRELOAD"));
	}

	void sessionEnvAcceptsOnlyTheSession_data()
	{
		QTest::addColumn<QByteArray>("assignment");
		QTest::addColumn<bool>("ok");

		QTest::newRow("x11") << QByteArray("DISPLAY=:0") << true;
		QTest::newRow("x11 screen") << QByteArray("DISPLAY=:1.0") << true;
		QTest::newRow("wayland") << QByteArray("WAYLAND_DISPLAY=wayland-0") << true;
		QTest::newRow("xauth") << QByteArray("XAUTHORITY=/run/user/1000/.mutter-Xwaylandauth.AB12CD") << true;
		QTest::newRow("runtime") << QByteArray("XDG_RUNTIME_DIR=/run/user/1000") << true;
		QTest::newRow("platform") << QByteArray("QT_QPA_PLATFORM=wayland;xcb") << true;

		/* Both can pull GTK, and with it modules the session names, into root. */
		QTest::newRow("desktop") << QByteArray("XDG_CURRENT_DESKTOP=ubuntu:GNOME") << false;
		QTest::newRow("theme") << QByteArray("QT_QPA_PLATFORMTHEME=gtk3") << false;
		QTest::newRow("preload") << QByteArray("LD_PRELOAD=/tmp/x.so") << false;
		QTest::newRow("plugins") << QByteArray("QT_PLUGIN_PATH=/tmp") << false;
		QTest::newRow("path") << QByteArray("PATH=/tmp") << false;
		QTest::newRow("empty") << QByteArray("DISPLAY=") << false;
		QTest::newRow("no value") << QByteArray("DISPLAY") << false;
		QTest::newRow("no name") << QByteArray("=:0") << false;
		QTest::newRow("relative") << QByteArray("XAUTHORITY=.Xauthority") << false;
		QTest::newRow("dotdot") << QByteArray("XDG_RUNTIME_DIR=/run/user/../../etc") << false;
		QTest::newRow("newline") << QByteArray("DISPLAY=:0\nLD_PRELOAD=x") << false;
		QTest::newRow("plugin args") << QByteArray("QT_QPA_PLATFORM=xcb:dir=/tmp") << false;
		QTest::newRow("shell") << QByteArray("DISPLAY=$(id)") << false;
		QTest::newRow("prefix") << QByteArray("DISPLAYX=:0") << false;
	}

	void sessionEnvAcceptsOnlyTheSession()
	{
		QFETCH(QByteArray, assignment);
		QFETCH(bool, ok);
		QCOMPARE(SessionEnv::accept(assignment, nullptr, nullptr), ok);
	}

	void sessionEnvIsRemovedFromTheArguments()
	{
		qunsetenv("XDG_SESSION_TYPE");
		qunsetenv("LD_PRELOAD");

		const QList<QByteArray> rest = SessionEnv::consume({
			"po7cc", "--session-env", "XDG_SESSION_TYPE=wayland",
			"--restore", "--session-env", "LD_PRELOAD=/tmp/x.so", "--force",
		});

		QCOMPARE(rest, (QList<QByteArray>{ "po7cc", "--restore", "--force" }));
		QCOMPARE(qgetenv("XDG_SESSION_TYPE"), QByteArray("wayland"));
		QVERIFY(qEnvironmentVariableIsEmpty("LD_PRELOAD"));

		/* A trailing option without a value must not read past the end. */
		QCOMPARE(SessionEnv::consume({ "po7cc", "--session-env" }),
			 (QList<QByteArray>{ "po7cc" }));
	}
};

QTEST_GUILESS_MAIN(Po7ccTest)
#include "test_po7cc.moc"
