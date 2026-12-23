// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <QAbstractScrollArea>
#include <QColor>

#include "arrange/Arrange.h"

QColor sourceColor(rt::arrange::Source s);           // orange guitar, blue bass, pink voice, green keyboard, grey file

// The tracks of the arrangement and their clips. A clip: drag it along or to another track, drag an end to cut it
// shorter, a top corner to fade it. The ruler: click to put the playhead, drag for the part to repeat. Ctrl + wheel: zoom.
class TimelineView : public QAbstractScrollArea {
    Q_OBJECT
public:
    explicit TimelineView(rt::arrange::Arrange& a, QWidget* parent = nullptr);
    void refresh();                       // tracks or clips changed
    void showPlayhead();                  // called while it plays
    void setSnap(bool on) { m_snap = on; }
    void zoom(double by, int around = -1);
    void zoomToFit();
    int selectedClip() const { return m_clip; }
    int selectedTrack() const { return m_track; }
    void splitSelected();
    void duplicateSelected();
    void removeSelected();
    void setGain(double db);              // of the clip selected
    bool cycle(int64_t& from, int64_t& to) const { from = m_cycleFrom; to = m_cycleTo; return to > from; }

signals:
    void edited();
    void cycleChanged();
    void renameWanted(int track);
    void removeWanted(int track);
    void pitchWanted(int track, int clip);

protected:
    void paintEvent(QPaintEvent*) override;
    void resizeEvent(QResizeEvent*) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void mouseDoubleClickEvent(QMouseEvent* e) override;
    void wheelEvent(QWheelEvent* e) override;
    void contextMenuEvent(QContextMenuEvent* e) override;
    void keyPressEvent(QKeyEvent* e) override;

private:
    enum Part { Nothing, Ruler, Head, Mute, Solo, Body, Left, Right, FadeIn, FadeOut };
    struct Hit { Part part = Nothing; int track = 0, clip = 0; };
    Hit hit(QPointF p) const;
    double x(int64_t frame) const;
    int64_t frame(double x) const;
    int64_t snapped(int64_t frame, bool free) const;
    int laneAt(double y) const;           // its index, or -1
    double laneTop(int index) const;
    const rt::arrange::Clip* clip(int id, int* track = nullptr) const;
    void layoutBars();

    rt::arrange::Arrange& m_arrange;
    double m_scale = 100.0 / rt::arrange::kRate;   // pixels a frame
    bool m_snap = true;
    int m_clip = 0, m_track = 0;
    Hit m_drag;
    QPointF m_from;
    rt::arrange::Clip m_before;
    bool m_moved = false;
    int64_t m_cycleFrom = 0, m_cycleTo = 0;
    double m_headX = -1;
};
