/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 arn-c0de <arn-c0de@protonmail.com> */
/*
 * Schematic of the chassis with one clickable dot per lighting area.
 *
 * The physical position of each area is NOT established yet. The dots are
 * laid out plausibly and carry editable labels, so the view doubles as the
 * mapping instrument: use
 * "Identify" until a dot matches what is blinking on the case, then rename it.
 */
#pragma once

#include <QVector>
#include <QWidget>

#include <array>

#include "hardware.h"

class ZoneView : public QWidget {
	Q_OBJECT

public:
	explicit ZoneView(QWidget *parent = nullptr);

	QVector<int> selection() const;
	void setSelection(const QVector<int> &zones);
	void selectAll();

	void setZoneState(int zone, const ZoneState &state);

	/*
	 * The label drawn under a dot. The names themselves belong to the
	 * profile; the view only shows what it is given.
	 */
	void setZoneName(int zone, const QString &name);

	/* Draws the zone at full brightness regardless of its real state. */
	void setHighlight(int zone) { m_highlight = zone; update(); }

	QSize sizeHint() const override { return QSize(360, 440); }

signals:
	void selectionChanged();
	void zoneDoubleClicked(int zone);

protected:
	void paintEvent(QPaintEvent *event) override;
	void mousePressEvent(QMouseEvent *event) override;
	void mouseDoubleClickEvent(QMouseEvent *event) override;

private:
	QRectF bodyRect() const;
	QPointF dotCenter(int zone) const;
	int zoneAt(const QPointF &pos) const;
	void selectionEdited();

	std::array<ZoneState, LedController::ZoneCount> m_states;
	std::array<QString, LedController::ZoneCount> m_names;
	std::array<bool, LedController::ZoneCount> m_selected = {};
	int m_highlight = -1;
};
