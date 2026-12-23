// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <QPointF>
#include <QRectF>
#include <QWidget>

#include "rig/Rig.h"

// The rig drawn: amplifiers, cabinets and pedals with their knobs, and the cables between them.
// A cable: drag from a jack to another; drag it off its plug to pull it out. A box: drag it, drop it on a cable to
// put it in. A knob: drag up or down (Shift: finely), wheel, double click for its first value. The round switch
// turns a pedal on and off. Right click: menu. Ctrl + wheel: zoom.
class RigView : public QWidget {
    Q_OBJECT
public:
    explicit RigView(rt::rig::Rig& rig, QWidget* parent = nullptr);
    void refresh();                                  // the rig changed elsewhere
    void arrange(int width);                         // boxes put in order from left to right, in rows
    int addBlock(const QString& specId);             // where it belongs on the way of the sound; its number
    static QString text(const char* english);        // names of blocks and knobs, translated
    static double toTurn(const rt::rig::Param& p, double value);     // 0 to 1, on the scale of the ear for Hz and ms
    static double fromTurn(const rt::rig::Param& p, double turn);
    static QString valueText(const rt::rig::Param& p, double value);
    QSize sizeHint() const override;

signals:
    void changed();

protected:
    void paintEvent(QPaintEvent*) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void mouseDoubleClickEvent(QMouseEvent* e) override;
    void wheelEvent(QWheelEvent* e) override;
    void contextMenuEvent(QContextMenuEvent* e) override;
    void keyPressEvent(QKeyEvent* e) override;
    bool event(QEvent* e) override;

private:
    using Node = rt::rig::Rig::Node;
    using Cable = rt::rig::Rig::Cable;
    struct Hit { enum What { Nothing, Out, In, Knob, Switch, File, Body, Wire } what = Nothing; int node = 0, index = 0; Cable cable; };
    Hit hit(QPointF p) const;
    QRectF box(const Node& n) const;
    int columns(const Node& n) const;
    QPointF knob(const Node& n, int i) const;
    QPointF footswitch(const Node& n) const;
    QRectF fileLabel(const Node& n) const;
    QPointF jackIn(const Node& n, int port) const;
    QPointF jackOut(const Node& n) const;
    class QPainterPath wire(QPointF a, QPointF b) const;
    QPainterPath wire(const Cable& c) const;
    void drawNode(QPainter& p, const Node& n) const;
    QPointF at(QPointF widget) const { return widget / m_zoom; }
    void resizeToContent();
    void setKnob(const Hit& h, float value);
    void chooseFile(int node);

    rt::rig::Rig& m_rig;
    double m_zoom = 1;
    int m_selected = 0;
    Hit m_drag;
    QPointF m_from, m_mouse;     // where the drag began, where the mouse is (rig coordinates)
    float m_fromValue = 0;
    bool m_moved = false;
};
