/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 arn-c0de <arn-c0de@protonmail.com> */
#pragma once

#include <QMainWindow>

#include <array>
#include <functional>

#include "hardware.h"
#include "settings.h"
#include "zoneview.h"

class QCheckBox;
class QComboBox;
class QGridLayout;
class QLabel;
class QSlider;
class QTimer;

/*
 * One row of the fan tab.
 *
 * The slider holds the setpoint the user chose, not the value read back.
 * Those two differ constantly: the firmware walks an externally written PWM
 * towards its own target, so following the reading would make the handle
 * jump around once a second. The live value has its own label.
 */
struct FanRow {
	QLabel *rpm = nullptr;
	QLabel *live = nullptr;
	QLabel *value = nullptr;
	QSlider *slider = nullptr;
	QCheckBox *automatic = nullptr;
	QTimer *debounce = nullptr;   /* coalesces dragging into one write */
	bool updating = false;        /* set while the code, not the user, edits */
	bool initialised = false;     /* handle has a meaningful position */
};

class MainWindow : public QMainWindow {
	Q_OBJECT

public:
	MainWindow();

private slots:
	void onSelectionChanged();
	void applyColor(const QColor &color);
	void chooseColor();
	void applyEffect();
	void setZonesOn(bool on);
	void identifySelected();
	void renameZone(int zone);
	void renameSelected();
	void refreshFans();
	void refreshZones();
	void restoreBackup();
	void restoreAcerDefaults();

private:
	QWidget *buildLightingTab();
	QWidget *buildFanTab();
	QWidget *buildPalette();
	QWidget *buildProfileBox();
	void buildFanRow(int channel, QGridLayout *grid, QWidget *box);

	/*
	 * Runs change on every selected zone until one fails, then saves,
	 * redraws and reports done(number of zones) or the LED error. A
	 * failure part-way leaves the earlier zones changed on the hardware,
	 * so saving and redrawing happen either way.
	 */
	void changeSelectedZones(const std::function<bool(int zone)> &change,
				 const std::function<QString(int count)> &done);

	/* Channels are 1-based, like pwmN in sysfs. */
	FanRow &fanRow(int channel) { return m_fanRows[size_t(channel - 1)]; }
	void showFanError();

	void setFanPercent(int channel, int percent);
	void setFanAuto(int channel, bool automatic);
	void applySettings(const Settings &settings, const QString &what);
	void rememberZone(int zone);
	void adoptHardwareState();
	void saveSettings();
	void report(const QString &message, bool error = false);

	LedController m_led;
	FanController m_fans;
	Settings m_settings;

	ZoneView *m_zones = nullptr;
	QLabel *m_selectionLabel = nullptr;
	QComboBox *m_effect = nullptr;
	QSlider *m_speed = nullptr;
	QSlider *m_duration = nullptr;
	QSlider *m_type = nullptr;
	QCheckBox *m_applyAtStartup = nullptr;

	std::array<FanRow, FanController::ChannelCount> m_fanRows;
	QLabel *m_temps = nullptr;
	QLabel *m_fanNotice = nullptr;
	QCheckBox *m_allowLowSpeed = nullptr;

	bool m_hadConfig = false;
	bool m_backupComplete = false;
	QTimer *m_fanTimer = nullptr;
	QTimer *m_blinkTimer = nullptr;
	int m_blinkZone = -1;
	int m_blinkTicks = 0;
};
