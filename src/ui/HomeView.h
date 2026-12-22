// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <QElapsedTimer>
#include <QTimer>
#include <QWidget>
#include <array>

#include "InstrumentModels.h"

// The home screen: a card for each instrument, in relief (OpenGL), the one chosen in front of the others. Left and
// right, the wheel, a drag or a click: another card; Enter or a click on the card in front: into its page.
// Without OpenGL 2 (or with SECTORRIG_NO_OPENGL=1 in the environment), the same cards as pictures.
class HomeView : public QWidget {
    Q_OBJECT
public:
    explicit HomeView(QWidget* parent = nullptr);
    ~HomeView() override;
    static QString placeName(int i);
    static QString placeInfo(int i);
    static QColor placeColor(int i);
    int current() const { return m_current; }
    void setCurrent(int i);
    bool usesOpenGl() const { return m_gl; }

    // For the canvas, which draws them.
    struct CardState { QMatrix4x4 matrix; float light = 1, turn = 0; };
    CardState card(int i) const;
    QMatrix4x4 camera(QSize s) const;
    void paintTexts(QPainter& p, QSize s);
    QImage face(int i) const;
    static constexpr float kW = 1.5f, kH = 2.12f;

signals:
    void chosen(int place);

protected:
    void changeEvent(QEvent* e) override;
    void showEvent(QShowEvent* e) override;
    void hideEvent(QHideEvent* e) override;
    void resizeEvent(QResizeEvent* e) override;
    void keyPressEvent(QKeyEvent* e) override;
    void wheelEvent(QWheelEvent* e) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void leaveEvent(QEvent* e) override;

private:
    void step(int by);
    void enter();
    void tick();
    void wake();
    int cardAt(QPointF p) const;
    double offset(int i) const;           // of a card from the front, -2.5 to 2.5: they go round

    QWidget* m_canvas = nullptr;
    bool m_gl = false;
    int m_current = 0;
    double m_at = 0, m_speed = 0, m_target = 0;   // the card in front, as a place on the ring
    double m_enter = 0;                   // 0 to 1 while going into a page
    bool m_entering = false;
    QPointF m_tilt, m_tiltWanted;         // the card in front leans towards the mouse
    double m_wheel = 0;
    bool m_down = false, m_dragged = false;
    QPointF m_from;
    double m_fromAt = 0;
    QTimer m_timer;
    QElapsedTimer m_clock;
    double m_time = 0;
};
