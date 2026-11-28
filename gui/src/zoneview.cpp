/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 arn-c0de <arn-c0de@protonmail.com> */
#include "zoneview.h"

#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>

/* Relative dot positions inside the chassis outline. Placement is a guess. */
static const QPointF kDotPos[LedController::ZoneCount] = {
	{ 0.30, 0.16 },   /* 0 - the only area shipped with an animated effect */
	{ 0.30, 0.34 },
	{ 0.30, 0.52 },
	{ 0.70, 0.26 },
	{ 0.70, 0.48 },
	{ 0.50, 0.76 },
};

static constexpr qreal kDotRadius = 17.0;

ZoneView::ZoneView(QWidget *parent)
	: QWidget(parent)
	, m_states(LedController::ZoneCount)
	, m_names(LedController::ZoneCount)
	, m_selected(LedController::ZoneCount, false)
{
	setMinimumSize(300, 380);
	setCursor(Qt::PointingHandCursor);
	for (int zone = 0; zone < LedController::ZoneCount; ++zone)
		m_names[zone] = tr("Zone %1").arg(zone);
}

QVector<int> ZoneView::selection() const
{
	QVector<int> zones;
	for (int zone = 0; zone < LedController::ZoneCount; ++zone)
		if (m_selected[zone])
			zones.append(zone);
	return zones;
}

void ZoneView::setSelection(const QVector<int> &zones)
{
	m_selected.fill(false);
	for (int zone : zones)
		if (zone >= 0 && zone < LedController::ZoneCount)
			m_selected[zone] = true;
	update();
	emit selectionChanged();
}

void ZoneView::selectAll()
{
	m_selected.fill(true);
	update();
	emit selectionChanged();
}

void ZoneView::setZoneState(int zone, const ZoneState &state)
{
	if (zone < 0 || zone >= LedController::ZoneCount)
		return;
	m_states[zone] = state;
	update();
}

void ZoneView::setZoneName(int zone, const QString &name)
{
	if (zone < 0 || zone >= LedController::ZoneCount)
		return;
	m_names[zone] = name;
	update();
}

QString ZoneView::zoneName(int zone) const
{
	if (zone < 0 || zone >= LedController::ZoneCount)
		return QString();
	return m_names[zone];
}

QPointF ZoneView::dotCenter(int zone) const
{
	const qreal margin = 24.0;
	const qreal w = width() - 2 * margin;
	const qreal h = height() - 2 * margin;
	return QPointF(margin + kDotPos[zone].x() * w,
		       margin + kDotPos[zone].y() * h);
}

int ZoneView::zoneAt(const QPointF &pos) const
{
	for (int zone = 0; zone < LedController::ZoneCount; ++zone) {
		const QPointF d = pos - dotCenter(zone);
		if (d.x() * d.x() + d.y() * d.y() <= (kDotRadius + 6) * (kDotRadius + 6))
			return zone;
	}
	return -1;
}

void ZoneView::mousePressEvent(QMouseEvent *event)
{
	if (event->button() != Qt::LeftButton)
		return;

	const int zone = zoneAt(event->position());
	if (zone < 0) {
		if (!(event->modifiers() & Qt::ControlModifier)) {
			m_selected.fill(false);
			update();
			emit selectionChanged();
		}
		return;
	}

	/* Plain click adds to the selection; several zones at once is the point. */
	m_selected[zone] = !m_selected[zone];
	update();
	emit selectionChanged();
}

void ZoneView::mouseDoubleClickEvent(QMouseEvent *event)
{
	const int zone = zoneAt(event->position());
	if (zone >= 0)
		emit zoneDoubleClicked(zone);
}

void ZoneView::paintEvent(QPaintEvent *)
{
	QPainter p(this);
	p.setRenderHint(QPainter::Antialiasing);

	const qreal margin = 24.0;
	const QRectF body(margin, margin,
			  width() - 2 * margin, height() - 2 * margin);

	/* Chassis outline: tower body with a glass side panel hinted on the right. */
	p.fillRect(rect(), palette().window());

	QPainterPath outline;
	outline.addRoundedRect(body, 12, 12);
	p.setPen(QPen(palette().mid().color(), 2));
	p.setBrush(QColor(28, 28, 32));
	p.drawPath(outline);

	p.setPen(QPen(palette().mid().color(), 1, Qt::DashLine));
	p.drawLine(QPointF(body.center().x(), body.top() + 8),
		   QPointF(body.center().x(), body.bottom() - 8));

	QFont small = font();
	small.setPointSizeF(small.pointSizeF() - 1.0);
	p.setFont(small);
	p.setPen(palette().mid().color());
	p.drawText(QRectF(body.left(), body.top() - 20, body.width() / 2, 18),
		   Qt::AlignCenter, tr("front"));
	p.drawText(QRectF(body.center().x(), body.top() - 20, body.width() / 2, 18),
		   Qt::AlignCenter, tr("interior"));

	for (int zone = 0; zone < LedController::ZoneCount; ++zone) {
		const QPointF c = dotCenter(zone);
		const ZoneState &state = m_states[zone];
		const bool lit = (zone == m_highlight) || state.on;

		QColor fill = state.color;
		if (zone == m_highlight)
			fill = Qt::white;
		else if (!state.on)
			fill = QColor(52, 52, 58);

		if (lit) {
			QRadialGradient glow(c, kDotRadius * 2.4);
			QColor halo = fill;
			halo.setAlpha(110);
			glow.setColorAt(0.0, halo);
			halo.setAlpha(0);
			glow.setColorAt(1.0, halo);
			p.setPen(Qt::NoPen);
			p.setBrush(glow);
			p.drawEllipse(c, kDotRadius * 2.4, kDotRadius * 2.4);
		}

		p.setBrush(fill);
		p.setPen(m_selected[zone]
				 ? QPen(palette().highlight().color(), 3)
				 : QPen(QColor(90, 90, 96), 1));
		p.drawEllipse(c, kDotRadius, kDotRadius);

		p.setPen(m_selected[zone] ? palette().highlight().color()
					  : palette().text().color());
		p.drawText(QRectF(c.x() - 60, c.y() + kDotRadius + 4, 120, 18),
			   Qt::AlignCenter, m_names[zone]);
	}
}
