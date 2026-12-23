// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <QWidget>
#include <memory>
#include <vector>

#include "arrange/Arrange.h"

class MixHand;

// The curve of the precise equalizer over the sound that comes out of it. A point: drag it (left and right the
// frequency, up and down the level), wheel for its width, double click to put it back to 0 dB.
class EqView : public QWidget {
    Q_OBJECT
public:
    EqView(rt::arrange::Arrange& a, MixHand* hand, int track, int fx, QWidget* parent = nullptr);
    ~EqView() override;
    void tick();                      // while it shows: the sound
    // The whole song on average, with this curve, and another disc to compare it with (arrange::spectrum; empty: none).
    void setAverages(const std::vector<float>& song, const std::vector<float>& reference) { m_song = song; m_reference = reference; update(); }
    QSize sizeHint() const override { return {560, 230}; }

protected:
    void paintEvent(QPaintEvent*) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent*) override;
    void mouseDoubleClickEvent(QMouseEvent* e) override;
    void wheelEvent(QWheelEvent* e) override;

private:
    struct Handle { int freq, gain, q; };        // which knobs; -1: none
    static const Handle kHandles[7];
    std::vector<float> knobs() const;
    double xOf(double hz) const, hzOf(double x) const, yOf(double db) const, dbOf(double y) const;
    QPointF place(int handle, const std::vector<float>& k) const;
    int at(QPointF p) const;
    rt::arrange::Arrange& m_arrange;
    MixHand* m_hand;
    std::shared_ptr<rt::arrange::Strip> m_strip;
    int m_track, m_fx, m_drag = -1, m_over = -1;
    std::vector<float> m_song, m_reference;
    std::vector<float> m_sound;                   // dB, one a bar of the drawing
};
