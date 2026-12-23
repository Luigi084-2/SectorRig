// SPDX-License-Identifier: GPL-3.0-or-later
#include "Knob.h"

#include <QColor>
#include <QFont>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPaintEvent>
#include <QPainter>
#include <QPalette>
#include <QPen>
#include <QPointF>
#include <QRadialGradient>
#include <QRectF>
#include <QSizePolicy>
#include <QString>
#include <QWheelEvent>
#include <QWidget>
#include <cmath>

Knob::Knob(double min, double max, double first, const QString& unit, QWidget* parent)
    : QWidget(parent), m_min(min), m_max(max), m_first(first), m_value(first), m_unit(unit) {
    setFocusPolicy(Qt::StrongFocus);
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
}

void Knob::setName(const QString& name, const QString& help) {
    m_name = name;
    setAccessibleName(name);
    setToolTip(help);
    update();
}

void Knob::setValue(double v) {
    v = std::clamp(v, m_min, m_max);
    if (v == m_value) return;
    m_value = v;
    update();
}

void Knob::turn(double v) {
    v = std::clamp(v, m_min, m_max);
    if (v == m_value) return;
    m_value = v;
    update();
    emit turned(v);
}

double Knob::toTurn(double v) const { return m_log ? std::log(v / m_min) / std::log(m_max / m_min) : (v - m_min) / (m_max - m_min); }
double Knob::fromTurn(double t) const { t = std::clamp(t, 0.0, 1.0); return m_log ? m_min * std::pow(m_max / m_min, t) : m_min + t * (m_max - m_min); }

void Knob::mousePressEvent(QMouseEvent* e) {
    if (e->button() != Qt::LeftButton) return;
    m_turning = true;
    m_y = e->position().y();
    m_from = toTurn(m_value);
    update();
    emit grabbed();
}
void Knob::mouseMoveEvent(QMouseEvent* e) {
    if (!m_turning) return;
    turn(fromTurn(m_from + (m_y - e->position().y()) / (e->modifiers() & Qt::ShiftModifier ? 1200 : 160)));
}
void Knob::mouseReleaseEvent(QMouseEvent*) { if (m_turning) emit released(); m_turning = false; update(); }
void Knob::mouseDoubleClickEvent(QMouseEvent*) { m_turning = false; turn(m_first); }
void Knob::wheelEvent(QWheelEvent* e) {
    turn(fromTurn(toTurn(m_value) + e->angleDelta().y() / 120.0 / (e->modifiers() & Qt::ShiftModifier ? 200 : 40)));
    e->accept();
}
void Knob::keyPressEvent(QKeyEvent* e) {
    const double t = toTurn(m_value), step = 1.0 / 40;
    switch (e->key()) {
    case Qt::Key_Up: case Qt::Key_Right: turn(fromTurn(t + step)); break;
    case Qt::Key_Down: case Qt::Key_Left: turn(fromTurn(t - step)); break;
    case Qt::Key_Home: turn(m_first); break;
    default: QWidget::keyPressEvent(e);
    }
}

void Knob::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QPointF c(width() / 2.0, 18);
    const QRectF ring(c.x() - 15, c.y() - 15, 30, 30);
    const auto t = [this](double v) { return toTurn(v); };
    const QColor ink = palette().color(QPalette::WindowText);
    p.setPen(QPen(QColor(ink.red(), ink.green(), ink.blue(), 55), 3, Qt::SolidLine, Qt::FlatCap));
    p.drawArc(ring, -45 * 16, 270 * 16);
    const double zero = m_min < 0 && m_max > 0 ? t(0) : 0;
    p.setPen(QPen(isEnabled() ? m_color : ink, 3, Qt::SolidLine, Qt::FlatCap));
    p.drawArc(ring, static_cast<int>((225 - 270 * zero) * 16), static_cast<int>(-270 * (t(m_value) - zero) * 16));
    QRadialGradient g(c - QPointF(3, 4), 16);
    g.setColorAt(0, QColor(0x5c, 0x60, 0x68));
    g.setColorAt(1, QColor(0x18, 0x1a, 0x1e));
    p.setBrush(g);
    p.setPen(QPen(hasFocus() ? m_color : QColor(0, 0, 0, 150), 1.2));
    p.drawEllipse(c, 11, 11);
    const double a = (225 - 270 * t(m_value)) * 3.14159265 / 180;
    p.setPen(QPen(QColor(0xf6, 0xf6, 0xf0), 2, Qt::SolidLine, Qt::RoundCap));
    p.drawLine(c + QPointF(std::cos(a) * 4, -std::sin(a) * 4), c + QPointF(std::cos(a) * 9.5, -std::sin(a) * 9.5));
    if (m_automated) {
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(0xff, 0x4d, 0x3d));
        p.drawEllipse(QPointF(width() - 7.0, 6), 3, 3);
    }
    QFont f = font();
    f.setPixelSize(10);
    p.setFont(f);
    p.setPen(ink);
    const QString text = m_turning ? QString::number(m_value, 'f', m_max - m_min <= 30 ? 1 : 0) + (m_unit.isEmpty() ? QString() : QLatin1Char(' ') + m_unit) : m_name;
    p.drawText(QRectF(0, 35, width(), 14), Qt::AlignCenter, p.fontMetrics().elidedText(text, Qt::ElideRight, width()));
}
