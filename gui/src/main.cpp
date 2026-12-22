/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 arn-c0de <arn-c0de@protonmail.com> */
/*
 * PO7-640 Linux Control Center - graphical front end.
 *
 * Writing to the po7probe debugfs file and to the hwmon PWM attributes needs
 * root, so the program is normally started through gui.sh or po7cc-launcher,
 * which use pkexec. Running it as an ordinary user still works: the interface
 * comes up read-only and says why.
 *
 * With --restore it applies the saved settings and exits, no GUI and no
 * display needed. That is what po7cc-restore.service calls at boot, because
 * fan setpoints do not survive the driver unloading.
 */
#include <QApplication>
#include <QCoreApplication>
#include <QTextStream>

#include <sys/stat.h>

#include <vector>

#include "mainwindow.h"
#include "sessionenv.h"
#include "settings.h"

static int restoreSavedSettings(bool force)
{
	QTextStream err(stderr);

	Settings settings;
	if (!settings.load(Settings::configPath())) {
		err << "po7cc: no saved settings at " << Settings::configPath()
		    << "\n";
		return 1;
	}

	/*
	 * The unit is enabled once and then left alone; whether it does
	 * anything is the "Apply these settings at startup" switch in the
	 * profile. Not an error, so the unit does not show up as failed.
	 */
	if (!force && !settings.applyAtStartup()) {
		QTextStream(stdout)
			<< "po7cc: applying at startup is switched off in "
			<< Settings::configPath() << ", nothing restored "
			   "(use --restore --force to apply anyway)\n";
		return 0;
	}

	LedController led;
	FanController fans;

	QString why;
	if (settings.hasLighting() && !led.available(&why))
		err << "po7cc: lighting skipped: " << why << "\n";

	/*
	 * Lighting is optional here - it needs the research probe, and the
	 * firmware keeps colours across a power cycle anyway. Fan setpoints do
	 * not survive the driver unloading, and putting them back is the whole
	 * reason po7cc-restore.service exists. Without the driver there is
	 * nothing to restore, so fail rather than let the unit report success.
	 */
	if (settings.hasFans() && !fans.available()) {
		err << "po7cc: predator_orion hwmon not found, "
		       "no fan setpoint was restored\n";
		return 1;
	}

	QString error;
	if (!settings.applyTo(led, fans, &error)) {
		err << "po7cc: " << error << "\n";
		return 1;
	}
	return 0;
}

static int turnLightingOff()
{
	QTextStream err(stderr);
	QTextStream out(stdout);
	LedController led;
	QString why;

	if (!led.available(&why)) {
		err << "po7cc: cannot switch lighting off: " << why << "\n";
		return 1;
	}

	for (int zone = 0; zone < LedController::ZoneCount; ++zone) {
		/* Keep the normal Acer effect parameters; only change the status. */
		const int effect = zone == 0 ? 1 : 0;
		const int speed = zone == 0 ? 5 : 0;
		const int duration = zone == 0 ? 5 : 0;
		if (!led.setBehavior(zone, false, effect, speed, duration, 0)) {
			err << "po7cc: cannot switch zone " << zone << " off: "
			    << led.lastError() << "\n";
			return 1;
		}
	}

	out << "PO7-640 lighting switched off.\n";
	return 0;
}

int main(int argc, char **argv)
{
	/*
	 * pkexec keeps the caller's umask unless PAM sets one. With a umask of
	 * 0 the profile directory in /etc would be created world-writable.
	 */
	umask(022);

	/*
	 * Before anything from Qt looks at the environment: take the session
	 * variables the launcher handed over and drop those arguments, so the
	 * rest of the program sees an ordinary command line.
	 */
	QList<QByteArray> arguments;
	for (int i = 0; i < argc; ++i)
		arguments.append(QByteArray(argv[i]));
	arguments = SessionEnv::consume(arguments);

	std::vector<char *> args;
	for (QByteArray &argument : arguments)
		args.push_back(argument.data());
	args.push_back(nullptr);
	argc = int(arguments.size());
	argv = args.data();

	bool force = false;
	for (int i = 1; i < argc; ++i)
		if (!qstrcmp(argv[i], "--force"))
			force = true;

	for (int i = 1; i < argc; ++i) {
		const QString arg = QString::fromLocal8Bit(argv[i]);

		if (arg == QLatin1String("--restore")) {
			QCoreApplication app(argc, argv);
			return restoreSavedSettings(force);
		}
		if (arg == QLatin1String("--led-off")) {
			QCoreApplication app(argc, argv);
			return turnLightingOff();
		}
		if (arg == QLatin1String("--version") || arg == QLatin1String("-V")) {
			QTextStream(stdout) << "po7cc " PO7CC_VERSION "\n";
			return 0;
		}
		if (arg == QLatin1String("--help") || arg == QLatin1String("-h")) {
			QTextStream(stdout)
				<< "Usage: po7cc [--restore [--force]|--led-off|--version]\n"
				<< "  --restore   apply the saved settings and exit, if\n"
				<< "              'apply at startup' is switched on\n"
				<< "  --force     with --restore: apply regardless\n"
				<< "  --led-off   switch all chassis lighting off and exit\n"
				<< "  --version   print the version and exit\n";
			return 0;
		}
	}

	/*
	 * Qt parses options of its own, and -platformpluginpath, -platform and
	 * -plugin load a library the caller names. pkexec hands the caller's
	 * arguments to this root process, so Qt gets the program name only.
	 */
	int guiArgc = qMin(argc, 1);
	argv[guiArgc] = nullptr;

	QApplication app(guiArgc, argv);
	app.setApplicationName(QStringLiteral("PO7-640 Linux Control Center"));
	app.setApplicationVersion(QStringLiteral(PO7CC_VERSION));
	app.setOrganizationName(QStringLiteral("po7cc"));

	MainWindow window;
	window.resize(960, 660);
	window.show();

	return app.exec();
}
