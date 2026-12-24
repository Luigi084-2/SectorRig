// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <QAbstractScrollArea>
#include <QColor>
#include <QString>
#include <map>
#include <set>
#include <vector>

#include "arrange/Arrange.h"

QColor sourceColor(rt::arrange::Source s);           // orange guitar, blue bass, pink voice, green keyboard, grey file

// The tracks of the arrangement and their clips. A clip: drag it along or to another track, drag an end to cut it
// shorter, a top corner to fade it. Under a track, its takes when they are shown: drag along one to hear it there.
// Then its automation: click to put a point, drag it, double click takes it away.
// The ruler: click to put the playhead, drag for the part to repeat. Ctrl + wheel: zoom.
inline constexpr char kTakeMime[] = "application/x-sectorrig-take";   // a take dragged from the list: its key

class TimelineView : public QAbstractScrollArea {
    Q_OBJECT
public:
    explicit TimelineView(rt::arrange::Arrange& a, QWidget* parent = nullptr);
    void refresh();                       // tracks or clips changed
    void showPlayhead();                  // called while it plays
    void setSnap(bool on) { m_snap = on; }
    void setFollow(bool on) { m_follow = on; }   // a clip moved or duplicated takes its automation with it
    void zoom(double by, int around = -1);
    void zoomToFit();
    int selectedClip() const { return m_clip; }
    int selectedTrack() const { return m_track; }
    void splitSelected();
    void duplicateSelected();
    void removeSelected();
    void setGain(double db);              // of the clip selected
    bool cycle(int64_t& from, int64_t& to) const { from = m_arrange.partFrom(); to = m_arrange.partTo(); return to > from; }
    static QString takeName(const rt::arrange::Take& t);
    void showCurve(int track, int fx, int param);    // the row of a knob that moves by itself
    static QString stripName(int knob);
    QString knobName(int track, int fx, int param) const;

signals:
    void edited();
    void cycleChanged();
    void renameWanted(int track);
    void removeWanted(int track);
    void pitchWanted(int track, int clip);
    void takeDropped(const QString& key, int track, qint64 at);      // TRACK 0: under the tracks
    void problem(const QString& text);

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
    void dragEnterEvent(QDragEnterEvent* e) override;
    void dragMoveEvent(QDragMoveEvent* e) override;
    void dropEvent(QDropEvent* e) override;

private:
    enum Part { Nothing, Ruler, Head, Mute, Solo, Takes, TakeRow, Auto, AutoRow, Body, Left, Right, FadeIn, FadeOut };
    struct Hit { Part part = Nothing; int track = 0, clip = 0, take = 0, row = 0; };
    Hit hit(QPointF p) const;
    double x(int64_t frame) const;
    int64_t frame(double x) const;
    int64_t snapped(int64_t frame, bool free) const;
    int laneAt(double y) const;           // its index, or -1
    double laneTop(int index) const;
    double laneHeight(int index) const;
    std::vector<const rt::arrange::Take*> takesOf(int track) const;
    void drawTakes(QPainter& p, const rt::arrange::Track& t, double top);
    QString clipName(const rt::arrange::Clip& c) const;
    void readPeaks(int track);            // of the takes shown, in the background
    void choose(int track, int take, int64_t from, int64_t to, int64_t shift = 0);
    // Automation.
    struct Row { int fx = 0, param = 0; };
    std::vector<Row> rowsOf(int track) const;        // those shown, of knobs that are still there
    double autoTop(int index) const;                 // of the rows, under the lane and the takes
    double toLane(int track, const Row& r, double value) const, fromLane(int track, const Row& r, double up) const;   // 0 to 1, as its knob turns
    QString valueText(int track, const Row& r, double value) const;
    void drawAutomation(QPainter& p, const rt::arrange::Track& t, double top);
    int pointAt(int track, const Row& r, double rowTop, QPointF p) const;
    void autoMenu(int track, QPoint at);
    void removePoint(const Hit& h, QPointF p);
    void movePoint(QPointF p, bool free);
    std::map<int, std::vector<Row>> m_rows;
    rt::arrange::Curve m_curve;                      // as it was when the drag began
    size_t m_point = 0;
    double m_rowTop = 0;
    std::set<int> m_open;                 // the tracks whose takes are shown
    int64_t m_pickFrom = 0, m_pickTo = 0; // dragged along a take
    const rt::arrange::Clip* clip(int id, int* track = nullptr) const;
    void layoutBars();

    rt::arrange::Arrange& m_arrange;
    double m_scale = 100.0 / rt::arrange::kRate;   // pixels a frame
    bool m_snap = true, m_follow = true;
    int m_clip = 0, m_track = 0;
    Hit m_drag;
    QPointF m_from;
    rt::arrange::Clip m_before;
    std::vector<rt::arrange::Curve> m_curvesBefore;      // of the track the clip comes from
    int m_curvesTrack = 0;
    const std::vector<rt::arrange::Curve>& curvesOf(int track) const;
    bool m_moved = false;
    double m_headX = -1;
};
