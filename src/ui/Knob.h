// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <QColor>
#include <QWidget>
#include <algorithm>

// A knob with its name under it: drag up or down (Shift: finely), wheel, arrows, double click for its first value.
class Knob : public QWidget {
    Q_OBJECT
public:
    Knob(double min, double max, double first, const QString& unit, QWidget* parent = nullptr);
    void setName(const QString& name, const QString& help);
    void setColor(const QColor& c) { m_color = c; update(); }
    void setValue(double v);                 // no signal
    double value() const { return m_value; }
    void setLogarithmic() { m_log = m_min > 0; }                  // on the scale of the ear: Hz, ms
    void setAutomated(bool on) { if (on != m_automated) { m_automated = on; update(); } }   // a dot: it moves by itself
    bool turning() const { return m_turning; }
    QSize sizeHint() const override { return {52, 50}; }

signals:
    void turned(double value);
    void grabbed();                          // the mouse takes it, and lets it go
    void released();

protected:
    void paintEvent(QPaintEvent*) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void mouseDoubleClickEvent(QMouseEvent*) override;
    void wheelEvent(QWheelEvent* e) override;
    void keyPressEvent(QKeyEvent* e) override;

private:
    void turn(double v);
    double m_min, m_max, m_first, m_value;
    QString m_unit, m_name;
    QColor m_color{0xff, 0x9a, 0x2e};
    double m_y = 0, m_from = 0;
    double toTurn(double v) const, fromTurn(double t) const;
    bool m_log = false, m_turning = false, m_automated = false;
};
