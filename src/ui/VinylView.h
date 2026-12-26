// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <QWidget>
#include <cstdint>
#include <vector>

#include "audio/VinylStudio.h"

// A side of a record: its sound, its songs with their edges to drag, or what is coming in while it is recorded. The
// wheel goes nearer, around the pointer; with Shift, along.
class VinylView : public QWidget {
    Q_OBJECT
public:
    explicit VinylView(rt::audio::VinylStudio& studio, QWidget* parent = nullptr);
    void setPosition(int64_t f);
    void setSelected(int track);
    void setFirst(int number) { m_first = number; }        // of the first song of this side in the disc
    void whole();                                          // the whole side seen
    int64_t from() const { return m_from; }
    int64_t span() const { return m_span; }
    void setFrom(int64_t f);
    int64_t length() const;
    void setLive(const std::vector<float>* peaks) { m_live = peaks; update(); }       // null: not recording

signals:
    void seekWanted(qint64 frame);
    void trackClicked(int track);
    void moved();                                          // what is seen: for the scroll bar
    void edgeMoved(qint64 frame);

protected:
    void paintEvent(QPaintEvent*) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void mouseDoubleClickEvent(QMouseEvent* e) override;
    void wheelEvent(QWheelEvent* e) override;

private:
    struct Edge { int track = -1; bool end = false; };
    Edge edgeAt(double x) const;
    double xOf(int64_t f) const;
    int64_t frameAt(double x) const;
    void hold();                                           // what is seen stays inside the side
    rt::audio::VinylStudio& m_studio;
    const std::vector<float>* m_live = nullptr;
    int m_side = 0, m_selected = -1, m_first = 1;
    int64_t m_at = 0, m_from = 0, m_span = 0;
    Edge m_drag;
    bool m_seeking = false;
    std::vector<rt::arrange::VinylTrack> m_moving;         // while an edge is dragged
};
