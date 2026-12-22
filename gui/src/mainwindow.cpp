/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 arn-c0de <arn-c0de@protonmail.com> */
#include "mainwindow.h"

#include <QApplication>
#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QSlider>
#include <QStatusBar>
#include <QTabWidget>
#include <QTimer>
#include <QVBoxLayout>

#include <cmath>

/* Quick palette. Acer's own default for every area is 00AEC7. */
static const char *kPalette[] = {
	"#ff0000", "#ff5500", "#ff9900", "#ffdd00",
	"#aaff00", "#00ff00", "#00ffaa", "#00aec7",
	"#00aaff", "#0044ff", "#7700ff", "#cc00ff",
	"#ff0088", "#ff88bb", "#ffffff", "#404040",
};

MainWindow::MainWindow()
{
	setWindowTitle(tr("PO7-640 Linux Control Center v%1")
			       .arg(QApplication::applicationVersion()));
	statusBar()->addPermanentWidget(new QLabel(
		QStringLiteral("v") + QApplication::applicationVersion(), this));

	/* Loaded first: the fan sliders take their initial position from it. */
	m_hadConfig = m_settings.load(Settings::configPath());

	auto *tabs = new QTabWidget(this);
	tabs->addTab(buildLightingTab(), tr("Lighting"));
	tabs->addTab(buildFanTab(), tr("Fans"));
	setCentralWidget(tabs);

	QString why;
	const bool ledReady = m_led.available(&why);
	if (!ledReady)
		report(why, true);

	if (!m_fans.available())
		report(tr("predator_orion hwmon device not found; "
			  "load the module with: sudo modprobe predator_orion"), true);

	/*
	 * Back up whatever was set before this program first touched anything,
	 * so "Restore backup" always leads back to the original behaviour.
	 * Written once and then left alone.
	 */
	if (ledReady || m_fans.available()) {
		const Settings found = Settings::fromHardware(m_led, m_fans);
		Settings backup;

		/*
		 * A backup taken while the probe or the driver was missing only
		 * covers the other half. The missing half is added the first
		 * time it can be read - nothing here has written to it before
		 * that, so it is still the original state.
		 */
		if (!backup.load(Settings::backupPath())) {
			if (found.hasLighting() || found.hasFans())
				found.save(Settings::backupPath());
		} else if (backup.adoptMissing(found)) {
			backup.save(Settings::backupPath());
		}

		/* Same for the profile: never store a half that was not read. */
		m_settings.adoptMissing(found);
	}

	m_applyAtStartup->setChecked(m_settings.applyAtStartup());

	for (int zone = 0; zone < LedController::ZoneCount; ++zone)
		m_zones->setZoneName(zone, m_settings.zone(zone).name);

	if (m_settings.applyAtStartup() && (ledReady || m_fans.available())) {
		QString error;
		if (m_settings.applyTo(m_led, m_fans, &error))
			report(tr("Saved settings applied."));
		else
			report(error, true);
	}

	refreshZones();
	onSelectionChanged();

	m_fanTimer = new QTimer(this);
	connect(m_fanTimer, &QTimer::timeout, this, &MainWindow::refreshFans);
	m_fanTimer->start(1000);
	refreshFans();

	m_blinkTimer = new QTimer(this);
	connect(m_blinkTimer, &QTimer::timeout, this, [this] {
		if (++m_blinkTicks > 7) {
			m_blinkTimer->stop();
			m_zones->setHighlight(-1);
			return;
		}
		m_zones->setHighlight(m_blinkTicks % 2 ? m_blinkZone : -1);
	});
}

QWidget *MainWindow::buildPalette()
{
	auto *box = new QGroupBox(tr("Colour"), this);
	auto *grid = new QGridLayout(box);
	grid->setSpacing(4);

	const int columns = 8;
	for (int i = 0; i < int(sizeof(kPalette) / sizeof(kPalette[0])); ++i) {
		const QColor color(kPalette[i]);
		auto *swatch = new QPushButton(box);
		swatch->setFixedSize(30, 26);
		swatch->setToolTip(color.name());
		swatch->setStyleSheet(
			QStringLiteral("background-color: %1; border: 1px solid #555;")
				.arg(color.name()));
		connect(swatch, &QPushButton::clicked, this,
			[this, color] { applyColor(color); });
		grid->addWidget(swatch, i / columns, i % columns);
	}

	auto *custom = new QPushButton(tr("Pick a colour…"), box);
	connect(custom, &QPushButton::clicked, this, &MainWindow::chooseColor);
	grid->addWidget(custom, 2, 0, 1, columns);

	return box;
}

QWidget *MainWindow::buildProfileBox()
{
	auto *box = new QGroupBox(tr("Profile"), this);
	auto *layout = new QVBoxLayout(box);

	m_applyAtStartup = new QCheckBox(tr("Apply these settings at startup"), box);
	m_applyAtStartup->setToolTip(
		tr("Fan setpoints are lost when the driver unloads. With this on, "
		   "'po7cc --restore' puts them back — see the systemd unit."));
	connect(m_applyAtStartup, &QCheckBox::toggled, this, [this](bool on) {
		m_settings.setApplyAtStartup(on);
		saveSettings();
	});
	layout->addWidget(m_applyAtStartup);

	auto *buttons = new QHBoxLayout;
	auto *backup = new QPushButton(tr("Restore backup"), box);
	backup->setToolTip(tr("Back to the state found on the first run"));
	connect(backup, &QPushButton::clicked, this, &MainWindow::restoreBackup);

	auto *defaults = new QPushButton(tr("Acer defaults"), box);
	defaults->setToolTip(tr("Effect 1 on area 0, static elsewhere, all 00AEC7, "
				"fans back to the firmware"));
	connect(defaults, &QPushButton::clicked, this, &MainWindow::restoreAcerDefaults);

	buttons->addWidget(backup);
	buttons->addWidget(defaults);
	layout->addLayout(buttons);

	auto *note = new QLabel(tr("Changes are saved to %1 as you make them.")
					.arg(Settings::configPath()), box);
	note->setWordWrap(true);
	QFont small = note->font();
	small.setPointSizeF(small.pointSizeF() - 1.0);
	note->setFont(small);
	layout->addWidget(note);

	return box;
}

QWidget *MainWindow::buildLightingTab()
{
	auto *page = new QWidget(this);
	auto *layout = new QHBoxLayout(page);

	m_zones = new ZoneView(page);
	connect(m_zones, &ZoneView::selectionChanged,
		this, &MainWindow::onSelectionChanged);
	connect(m_zones, &ZoneView::zoneDoubleClicked,
		this, &MainWindow::renameZone);
	layout->addWidget(m_zones, 1);

	auto *side = new QVBoxLayout;
	layout->addLayout(side, 1);

	m_selectionLabel = new QLabel(page);
	m_selectionLabel->setWordWrap(true);
	side->addWidget(m_selectionLabel);

	auto *selectButtons = new QHBoxLayout;
	auto *selectAll = new QPushButton(tr("Select all"), page);
	connect(selectAll, &QPushButton::clicked, m_zones, &ZoneView::selectAll);
	auto *selectNone = new QPushButton(tr("Clear"), page);
	connect(selectNone, &QPushButton::clicked, m_zones,
		[this] { m_zones->setSelection({}); });
	auto *rename = new QPushButton(tr("Rename…"), page);
	rename->setToolTip(tr("Or double-click a zone"));
	connect(rename, &QPushButton::clicked, this, &MainWindow::renameSelected);
	auto *identify = new QPushButton(tr("Identify"), page);
	identify->setToolTip(tr("Blink the selected zone white to find it on the case"));
	connect(identify, &QPushButton::clicked, this, &MainWindow::identifySelected);
	selectButtons->addWidget(selectAll);
	selectButtons->addWidget(selectNone);
	selectButtons->addWidget(rename);
	selectButtons->addWidget(identify);
	side->addLayout(selectButtons);

	side->addWidget(buildPalette());

	auto *effectBox = new QGroupBox(tr("Effect"), page);
	auto *effectLayout = new QGridLayout(effectBox);

	m_effect = new QComboBox(effectBox);
	effectLayout->addWidget(new QLabel(tr("ID"), effectBox), 0, 0);
	effectLayout->addWidget(m_effect, 0, 1, 1, 2);

	auto addSlider = [&](int row, const QString &text, QSlider **slider,
			     QLabel **value) {
		*slider = new QSlider(Qt::Horizontal, effectBox);
		(*slider)->setRange(0, 255);
		(*slider)->setValue(5);
		*value = new QLabel(QStringLiteral("5"), effectBox);
		(*value)->setMinimumWidth(28);
		connect(*slider, &QSlider::valueChanged, *value,
			qOverload<int>(&QLabel::setNum));
		effectLayout->addWidget(new QLabel(text, effectBox), row, 0);
		effectLayout->addWidget(*slider, row, 1);
		effectLayout->addWidget(*value, row, 2);
	};
	addSlider(1, tr("Speed"), &m_speed, &m_speedValue);
	addSlider(2, tr("Duration"), &m_duration, &m_durationValue);
	addSlider(3, tr("Type"), &m_type, &m_typeValue);
	m_type->setValue(0);

	/* Grey out the fields the chosen effect does not use. */
	connect(m_effect, qOverload<int>(&QComboBox::currentIndexChanged), this, [this] {
		const int effect = m_effect->currentData().toInt();
		m_speed->setEnabled(LedController::effectUsesSpeed(effect));
		m_duration->setEnabled(LedController::effectUsesDuration(effect));
		m_type->setEnabled(LedController::effectUsesType(effect));
	});

	auto *apply = new QPushButton(tr("Apply effect"), effectBox);
	connect(apply, &QPushButton::clicked, this, &MainWindow::applyEffect);
	effectLayout->addWidget(apply, 4, 0, 1, 3);

	auto *note = new QLabel(
		tr("Effect names are not verified yet, so the numeric IDs are "
		   "shown. Colour only becomes visible on a static effect — a "
		   "running animation overwrites it."), effectBox);
	note->setWordWrap(true);
	QFont noteFont = note->font();
	noteFont.setPointSizeF(noteFont.pointSizeF() - 1.0);
	note->setFont(noteFont);
	effectLayout->addWidget(note, 5, 0, 1, 3);

	side->addWidget(effectBox);

	auto *power = new QHBoxLayout;
	auto *on = new QPushButton(tr("On"), page);
	connect(on, &QPushButton::clicked, this, [this] { setZonesOn(true); });
	auto *off = new QPushButton(tr("Off"), page);
	connect(off, &QPushButton::clicked, this, [this] { setZonesOn(false); });
	auto *allOff = new QPushButton(tr("All off"), page);
	connect(allOff, &QPushButton::clicked, this, [this] {
		m_zones->selectAll();
		setZonesOn(false);
	});
	power->addWidget(on);
	power->addWidget(off);
	power->addWidget(allOff);
	side->addLayout(power);

	side->addWidget(buildProfileBox());
	side->addStretch();
	return page;
}

QWidget *MainWindow::buildFanTab()
{
	auto *page = new QWidget(this);
	auto *layout = new QVBoxLayout(page);

	m_temps = new QLabel(page);
	layout->addWidget(m_temps);

	m_fanNotice = new QLabel(page);
	m_fanNotice->setWordWrap(true);
	m_fanNotice->setStyleSheet(QStringLiteral("color: #ff6b6b;"));
	m_fanNotice->hide();
	layout->addWidget(m_fanNotice);

	auto *box = new QGroupBox(tr("Channels"), page);
	auto *grid = new QGridLayout(box);
	grid->addWidget(new QLabel(tr("Channel"), box), 0, 0);
	grid->addWidget(new QLabel(tr("Setpoint"), box), 0, 1);
	grid->addWidget(new QLabel(box), 0, 2);
	grid->addWidget(new QLabel(tr("Live PWM"), box), 0, 3);
	grid->addWidget(new QLabel(tr("Speed"), box), 0, 4);
	grid->addWidget(new QLabel(tr("Firmware"), box), 0, 5);

	m_fanRows.resize(FanController::ChannelCount + 1);   /* 1-based channels */

	for (int channel = 1; channel <= FanController::ChannelCount; ++channel) {
		FanRow row;
		grid->addWidget(new QLabel(QString::number(channel), box), channel, 0);

		row.slider = new QSlider(Qt::Horizontal, box);
		row.slider->setRange(m_settings.minPercent(), 100);
		row.slider->setValue(qBound(m_settings.minPercent(),
					    m_settings.fan(channel).percent, 100));
		row.initialised = m_hadConfig;
		grid->addWidget(row.slider, channel, 1);

		row.value = new QLabel(box);
		row.value->setMinimumWidth(44);
		grid->addWidget(row.value, channel, 2);

		row.live = new QLabel(QStringLiteral("—"), box);
		row.live->setMinimumWidth(56);
		row.live->setToolTip(tr("What the chip reports right now. The "
					"firmware keeps nudging this towards its "
					"own target, so it drifts away from the "
					"setpoint."));
		grid->addWidget(row.live, channel, 3);

		row.rpm = new QLabel(QStringLiteral("—"), box);
		row.rpm->setMinimumWidth(88);
		grid->addWidget(row.rpm, channel, 4);

		row.automatic = new QCheckBox(box);
		row.automatic->setToolTip(tr("Hand this channel back to the firmware"));
		grid->addWidget(row.automatic, channel, 5);

		/*
		 * Write after a short pause instead of on sliderReleased: that
		 * signal never fires when the groove is clicked or the value is
		 * changed with the keyboard, which made those look broken.
		 */
		row.debounce = new QTimer(this);
		row.debounce->setSingleShot(true);
		row.debounce->setInterval(150);
		connect(row.debounce, &QTimer::timeout, this, [this, channel] {
			setFanPercent(channel, m_fanRows[channel].slider->value());
		});

		connect(row.slider, &QSlider::valueChanged, this,
			[this, channel](int percent) {
				FanRow &r = m_fanRows[channel];
				r.value->setText(QStringLiteral("%1 %").arg(percent));
				if (r.updating)
					return;   /* refresh, not the user */
				r.debounce->start();
			});

		connect(row.automatic, &QCheckBox::toggled, this,
			[this, channel](bool on) {
				if (!m_fanRows[channel].updating)
					setFanAuto(channel, on);
			});

		m_fanRows[channel] = row;
		row.value->setText(QStringLiteral("%1 %").arg(row.slider->value()));
	}
	layout->addWidget(box);

	m_allowLowSpeed = new QCheckBox(
		tr("Allow speeds below 20 % (cooling can suffer)"), page);
	m_allowLowSpeed->setChecked(m_settings.allowLowSpeed());
	connect(m_allowLowSpeed, &QCheckBox::toggled, this, [this](bool allow) {
		m_settings.setAllowLowSpeed(allow);
		for (int channel = 1; channel <= FanController::ChannelCount; ++channel) {
			FanRow &row = m_fanRows[channel];
			const bool raised = row.slider->value() < m_settings.minPercent();

			row.updating = true;
			row.slider->setMinimum(m_settings.minPercent());
			row.updating = false;

			/*
			 * The clamp above moved the handle without writing. A
			 * manual channel would keep running below the floor
			 * while the slider shows the floor, so write it.
			 */
			if (raised && !m_settings.fan(channel).automatic)
				setFanPercent(channel, row.slider->value());
		}
		saveSettings();
	});
	layout->addWidget(m_allowLowSpeed);

	auto *note = new QLabel(
		tr("Moving a slider takes that channel off firmware control. "
		   "Channel 1 reports no trustworthy speed, its PWM works anyway; "
		   "channel 4 regulates itself and is probably the AIO pump. In "
		   "manual mode the driver rewrites the value every 250 ms, so if "
		   "it stops the firmware takes over within seconds."), page);
	note->setWordWrap(true);
	layout->addWidget(note);

	layout->addStretch();
	return page;
}

void MainWindow::onSelectionChanged()
{
	const QVector<int> selection = m_zones->selection();

	if (selection.isEmpty()) {
		m_selectionLabel->setText(tr("No zone selected. Click the dots — "
					     "several at once is fine, double-click "
					     "renames."));
	} else {
		QStringList names;
		for (int zone : selection)
			names << m_zones->zoneName(zone);
		m_selectionLabel->setText(tr("Selected: %1").arg(names.join(", ")));
	}

	/*
	 * Offer only the effects every selected zone supports, so a batch
	 * apply cannot fail halfway through.
	 */
	const int previous = m_effect->currentData().isValid()
				     ? m_effect->currentData().toInt() : 0;
	m_effect->clear();
	for (int effect = 0; effect <= LedController::MaxEffect; ++effect) {
		bool all = !selection.isEmpty();
		for (int zone : selection)
			all = all && LedController::effectSupported(zone, effect);
		if (all)
			m_effect->addItem(tr("Effect %1").arg(effect), effect);
	}
	const int restore = m_effect->findData(previous);
	if (restore >= 0)
		m_effect->setCurrentIndex(restore);
}

void MainWindow::applyColor(const QColor &color)
{
	const QVector<int> selection = m_zones->selection();
	if (selection.isEmpty()) {
		report(tr("Select at least one zone first."));
		return;
	}

	adoptHardwareState();

	/*
	 * A failure part-way leaves the earlier zones changed on the hardware,
	 * so they are saved and redrawn either way; otherwise the profile and
	 * the display would both show the state from before the attempt.
	 */
	bool ok = true;
	for (int zone : selection) {
		if (!m_led.setColor(zone, color)) {
			ok = false;
			break;
		}
		m_settings.zone(zone).color = color;
	}
	const QString error = m_led.lastError();

	saveSettings();
	refreshZones();
	if (ok)
		report(tr("%1 set on %2 zone(s).").arg(color.name()).arg(selection.size()));
	else
		report(error, true);
}

void MainWindow::chooseColor()
{
	const QColor color = QColorDialog::getColor(QColor(0x00, 0xae, 0xc7), this,
						    tr("Zone colour"));
	if (color.isValid())
		applyColor(color);
}

void MainWindow::applyEffect()
{
	const QVector<int> selection = m_zones->selection();
	if (selection.isEmpty()) {
		report(tr("Select at least one zone first."));
		return;
	}
	if (!m_effect->currentData().isValid()) {
		report(tr("The selected zones share no common effect."));
		return;
	}

	adoptHardwareState();

	const int effect = m_effect->currentData().toInt();
	bool ok = true;
	QString error;
	for (int zone : selection) {
		if (!m_led.setBehavior(zone, true, effect, m_speed->value(),
				       m_duration->value(), m_type->value())) {
			ok = false;
			error = m_led.lastError();
			break;
		}
		rememberZone(zone);
	}

	saveSettings();
	refreshZones();
	if (ok)
		report(tr("Effect %1 applied to %2 zone(s).").arg(effect).arg(selection.size()));
	else
		report(error, true);
}

void MainWindow::setZonesOn(bool on)
{
	const QVector<int> selection = m_zones->selection();
	if (selection.isEmpty()) {
		report(tr("Select at least one zone first."));
		return;
	}

	adoptHardwareState();

	bool ok = true;
	QString error;
	for (int zone : selection) {
		const ZoneSetting &saved = m_settings.zone(zone);

		/*
		 * Switching on restores what that zone last ran, falling back to
		 * Acer's shipped profile: area 0 animates, the others are static.
		 */
		int effect = saved.effect;
		int speed = saved.speed, duration = saved.duration, type = saved.type;
		if (on && !LedController::effectSupported(zone, effect)) {
			effect   = (zone == 0) ? 1 : 0;
			speed    = (zone == 0) ? 5 : 0;
			duration = (zone == 0) ? 5 : 0;
			type     = 0;
		}

		if (!m_led.setBehavior(zone, on, effect, speed, duration, type)) {
			ok = false;
			error = m_led.lastError();
			break;
		}
		rememberZone(zone);
	}

	saveSettings();
	refreshZones();
	if (!ok)
		report(error, true);
	else
		report(on ? tr("%1 zone(s) on.").arg(selection.size())
			  : tr("%1 zone(s) off.").arg(selection.size()));
}

void MainWindow::identifySelected()
{
	const QVector<int> selection = m_zones->selection();
	if (selection.size() != 1) {
		report(tr("Select exactly one zone to identify it."));
		return;
	}

	const int zone = selection.first();

	adoptHardwareState();

	if (!m_led.setBehavior(zone, true, 0, 0, 0, 0) ||
	    !m_led.setColor(zone, Qt::white)) {
		report(m_led.lastError(), true);
		return;
	}

	m_blinkZone = zone;
	m_blinkTicks = 0;
	m_blinkTimer->start(400);

	/*
	 * The zone stays white until something else is applied, so record it.
	 * Otherwise the saved profile and the hardware disagree, and the next
	 * restore would silently undo what is on screen.
	 */
	rememberZone(zone);
	saveSettings();

	report(tr("Zone %1 is now white. Rename it once you see which part it is.")
		       .arg(zone));
}

void MainWindow::renameSelected()
{
	const QVector<int> selection = m_zones->selection();
	if (selection.size() != 1) {
		report(tr("Select exactly one zone to rename it, or double-click it."));
		return;
	}
	renameZone(selection.first());
}

void MainWindow::renameZone(int zone)
{
	if (zone < 0 || zone >= LedController::ZoneCount)
		return;

	bool ok = false;
	const QString name = QInputDialog::getText(
		this, tr("Rename zone %1").arg(zone), tr("Name of the case part:"),
		QLineEdit::Normal, m_zones->zoneName(zone), &ok);

	const QString cleaned = name.simplified().left(Settings::MaxNameLength);
	if (!ok || cleaned.isEmpty())
		return;

	m_zones->setZoneName(zone, cleaned);
	m_settings.zone(zone).name = cleaned;
	saveSettings();
	onSelectionChanged();
}

void MainWindow::refreshZones()
{
	if (!m_led.available())
		return;
	for (int zone = 0; zone < LedController::ZoneCount; ++zone)
		m_zones->setZoneState(zone, m_led.readState(zone));
}

void MainWindow::refreshFans()
{
	/* Picks the device up again after the module was reloaded. */
	if (!m_fans.refresh()) {
		m_temps->setText(tr("predator_orion hwmon device not found"));
		for (int channel = 1; channel <= FanController::ChannelCount; ++channel) {
			m_fanRows[channel].live->setText(QStringLiteral("—"));
			m_fanRows[channel].rpm->setText(QStringLiteral("—"));
		}
		return;
	}

	QStringList temps;
	for (int index = 1; index <= 4; ++index) {
		const double value = m_fans.temperature(index);
		if (!std::isnan(value))
			temps << tr("temp%1 %2 °C").arg(index).arg(value, 0, 'f', 1);
	}
	m_temps->setText(temps.join(QStringLiteral("   ")));

	for (int channel = 1; channel <= FanController::ChannelCount; ++channel) {
		FanRow &row = m_fanRows[channel];

		const int percent = m_fans.percent(channel);
		row.live->setText(percent < 0 ? QStringLiteral("—")
					      : QStringLiteral("%1 %").arg(percent));

		const int rpm = m_fans.rpm(channel);
		row.rpm->setText(rpm < 0 ? tr("no reading") : tr("%1 rpm").arg(rpm));

		const bool automatic = m_fans.isAuto(channel);

		row.updating = true;
		row.automatic->setChecked(automatic);

		/*
		 * The handle is a setpoint, not a reading, and is placed once.
		 * Following the live value would drag it around every second:
		 * the firmware constantly walks the PWM back towards its own
		 * target, so reading and setpoint never agree for long.
		 */
		if (!row.initialised && percent >= 0) {
			row.slider->setValue(qBound(row.slider->minimum(), percent,
						    row.slider->maximum()));
			row.initialised = true;
		}
		row.updating = false;
	}
}

void MainWindow::setFanPercent(int channel, int percent)
{
	adoptHardwareState();

	if (!m_fans.setPercent(channel, percent)) {
		m_fanNotice->setText(m_fans.lastError());
		m_fanNotice->show();
		report(m_fans.lastError(), true);
		return;
	}

	m_fanNotice->hide();
	m_settings.fan(channel).automatic = false;
	m_settings.fan(channel).percent = percent;
	saveSettings();

	/* Writing pwmN puts the channel in manual mode; reflect that. */
	FanRow &row = m_fanRows[channel];
	row.updating = true;
	row.automatic->setChecked(false);
	row.updating = false;

	report(tr("Channel %1 → %2 %").arg(channel).arg(percent));
}

void MainWindow::setFanAuto(int channel, bool automatic)
{
	adoptHardwareState();

	const bool ok = automatic
			? m_fans.setAuto(channel)
			: m_fans.setPercent(channel, m_fanRows[channel].slider->value());

	if (!ok) {
		m_fanNotice->setText(m_fans.lastError());
		m_fanNotice->show();
		report(m_fans.lastError(), true);

		/* The switch did not take, so do not pretend it did. */
		FanRow &row = m_fanRows[channel];
		row.updating = true;
		row.automatic->setChecked(!automatic);
		row.updating = false;
		return;
	}

	m_fanNotice->hide();
	m_settings.fan(channel).automatic = automatic;
	if (!automatic)
		m_settings.fan(channel).percent = m_fanRows[channel].slider->value();
	saveSettings();

	report(automatic ? tr("Channel %1 back under firmware control").arg(channel)
			 : tr("Channel %1 in manual mode").arg(channel));
	refreshFans();
}

void MainWindow::rememberZone(int zone)
{
	const ZoneState state = m_led.readState(zone);
	ZoneSetting &saved = m_settings.zone(zone);

	if (!state.valid)
		return;

	saved.on       = state.on;
	saved.effect   = state.effect;
	saved.speed    = state.speed;
	saved.duration = state.duration;
	saved.type     = state.type;
	saved.color    = state.color;
}

/*
 * Called before anything is written. The probe or the driver may have been
 * loaded after this program started; the half of the profile that was unknown
 * until now is read first, so saving one changed zone does not store the
 * untouched ones as "off".
 */
void MainWindow::adoptHardwareState()
{
	if (m_settings.hasLighting() && m_settings.hasFans())
		return;

	m_fans.refresh();
	m_settings.adoptMissing(Settings::fromHardware(m_led, m_fans));
}

void MainWindow::saveSettings()
{
	QString error;
	if (!m_settings.save(Settings::configPath(), &error))
		report(error, true);
}

void MainWindow::applySettings(const Settings &settings, const QString &what)
{
	QString error;
	if (!settings.applyTo(m_led, m_fans, &error)) {
		report(error, true);
		return;
	}

	adoptHardwareState();

	/*
	 * Keep the names; a restore is about the hardware state, not labels.
	 * A half the source never captured was not applied either, so it is
	 * not copied into the profile.
	 */
	for (int zone = 0; settings.hasLighting() && zone < LedController::ZoneCount;
	     ++zone) {
		const QString name = m_settings.zone(zone).name;
		m_settings.zone(zone) = settings.zone(zone);
		m_settings.zone(zone).name = name;
	}
	for (int channel = 1;
	     settings.hasFans() && channel <= FanController::ChannelCount; ++channel) {
		m_settings.fan(channel) = settings.fan(channel);

		FanRow &row = m_fanRows[channel];
		row.updating = true;
		row.automatic->setChecked(settings.fan(channel).automatic);
		row.slider->setValue(qBound(row.slider->minimum(),
					    settings.fan(channel).percent,
					    row.slider->maximum()));
		row.initialised = true;
		row.updating = false;
	}

	saveSettings();
	refreshZones();
	refreshFans();

	if (!settings.hasLighting() && !settings.hasFans())
		report(tr("Nothing to restore: no state was captured."), true);
	else if (!settings.hasLighting())
		report(what + QLatin1Char(' ') +
		       tr("Lighting was not captured and is unchanged."));
	else if (!settings.hasFans())
		report(what + QLatin1Char(' ') +
		       tr("Fans were not captured and are unchanged."));
	else
		report(what);
}

void MainWindow::restoreBackup()
{
	Settings backup;
	if (!backup.load(Settings::backupPath())) {
		report(tr("No backup found at %1.").arg(Settings::backupPath()), true);
		return;
	}
	applySettings(backup, tr("Backup restored (state of the first run)."));
}

void MainWindow::restoreAcerDefaults()
{
	const auto answer = QMessageBox::question(
		this, tr("Acer defaults"),
		tr("Put every zone back to Acer's shipped profile and hand all "
		   "four fan channels back to the firmware?"));

	if (answer == QMessageBox::Yes)
		applySettings(Settings::acerDefaults(), tr("Acer defaults restored."));
}

void MainWindow::report(const QString &message, bool error)
{
	statusBar()->showMessage(message, error ? 0 : 4000);
	statusBar()->setStyleSheet(error ? QStringLiteral("color: #ff6b6b;")
					 : QString());
}
