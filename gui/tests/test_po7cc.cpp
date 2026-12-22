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

		QVERIFY(led.setColor(2, QColor(0x12, 0x34, 0xab)));
		QCOMPARE(contents(call), QByteArray("7 8 04001234ab000000\n"));

		/* Out of range must be refused, not packed into a wider field. */
		QVERIFY(!led.setBehavior(0, true, 24, 0, 0, 0));
		QVERIFY(!led.setBehavior(6, true, 0, 0, 0, 0));
		QVERIFY(!led.setColor(-1, Qt::white));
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
		QFile file(path);
		QVERIFY(file.open(QIODevice::WriteOnly));
		file.write("[general]\napplyAtStartup=true\n\n[fan1]\nautomatic=false\npercent=70\n");
		file.close();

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
		QFile file(path);
		QVERIFY(file.open(QIODevice::WriteOnly));
		file.write("[zone0]\neffect=4096\nspeed=-7\nduration=999\ntype=abc\n"
			   "colour=not-a-colour\nname=" + QByteArray(500, 'x') + "\n"
			   "[fan1]\nautomatic=false\npercent=0\n"
			   "[fan2]\nautomatic=false\npercent=5000\n");
		file.close();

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
		QFile file(path);
		QVERIFY(file.open(QIODevice::WriteOnly));
		file.write("[%General]\nallowLowSpeed=true\n\n"
			   "[fan1]\nautomatic=false\npercent=40%\n\n"
			   "[fan2]\nautomatic=false\npercent=\n\n"
			   "[fan3]\nautomatic=false\npercent=0\n");
		file.close();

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
