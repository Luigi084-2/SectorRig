// SPDX-License-Identifier: GPL-3.0-or-later
#include "TimelineView.h"
#include "RigView.h"

#include <QAbstractScrollArea>
#include <QAction>
#include <QColor>
#include <QContextMenuEvent>
#include <QCoreApplication>
#include <QDragEnterEvent>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QFileInfo>
#include <QFont>
#include <QFontMetrics>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QMenu>
#include <QMetaObject>
#include <QMimeData>
#include <QMouseEvent>
#include <QPaintEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QPoint>
#include <QPointF>
#include <QPointer>
#include <QPolygonF>
#include <QRectF>
#include <QResizeEvent>
#include <QScrollBar>
#include <QString>
#include <QStringList>
#include <QThreadPool>
#include <QWheelEvent>
#include <QWidget>
#include <algorithm>
#include <cmath>

using namespace rt::arrange;

namespace { constexpr int kHead = 150, kRuler = 30, kLane = 72, kTake = 34, kAuto = 56; }

QColor sourceColor(Source s) {
    switch (s) {
    case Source::Guitar: return QColor(0xff, 0x8a, 0x1f);
    case Source::Bass: return QColor(0x3d, 0x8b, 0xff);
    case Source::Voice: return QColor(0xf0, 0x4f, 0x8b);
    case Source::Keys: return QColor(0x22, 0xc3, 0x8e);
    case Source::Group: return QColor(0xb4, 0x8c, 0xff);
    default: return QColor(0x9a, 0xa4, 0xb2);
    }
}

TimelineView::TimelineView(Arrange& a, QWidget* parent) : QAbstractScrollArea(parent), m_arrange(a) {
    setAccessibleName(tr("Tracks"));
    setFocusPolicy(Qt::StrongFocus);
    viewport()->setMouseTracking(true);
    setAcceptDrops(true);
    viewport()->setAcceptDrops(true);
    setMinimumHeight(kRuler + kLane + 20);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOn);
}

double TimelineView::x(int64_t f) const { return kHead + static_cast<double>(f) * m_scale - horizontalScrollBar()->value(); }
int64_t TimelineView::frame(double px) const { return std::max<int64_t>(0, std::llround((px - kHead + horizontalScrollBar()->value()) / m_scale)); }
QString TimelineView::takeName(const Take& t) { return t.name.empty() ? tr("Take %1").arg(t.number) : QString::fromStdString(t.name); }

std::vector<const Take*> TimelineView::takesOf(int track) const {
    std::vector<const Take*> all;
    for (const Take& t : m_arrange.takes()) if (t.track == track && t.at != Take::kNowhere) all.push_back(&t);
    return all;
}
double TimelineView::laneHeight(int i) const {
    const int id = m_arrange.tracks()[static_cast<size_t>(i)].id;
    return kLane + (m_open.contains(id) ? kTake * static_cast<double>(takesOf(id).size()) : 0.0) + kAuto * static_cast<double>(rowsOf(id).size());
}
double TimelineView::laneTop(int i) const {
    double y = kRuler - verticalScrollBar()->value();
    for (int k = 0; k < i; ++k) y += laneHeight(k);
    return y;
}
int TimelineView::laneAt(double y) const {
    if (y < kRuler) return -1;
    double top = laneTop(0);
    for (int i = 0; i < static_cast<int>(m_arrange.tracks().size()); ++i) if (y < (top += laneHeight(i))) return i;
    return -1;
}

// ---------------------------------------------------------------- automation

QString TimelineView::stripName(int k) {
    switch (k) {
    case Strip::Volume: return tr("Volume");
    case Strip::Pan: return tr("Pan");
    case Strip::Low: return tr("Low");
    case Strip::Mid: return tr("Mid");
    case Strip::High: return tr("High");
    case Strip::Comp: return tr("Compressor");
    case Strip::Reverb: return tr("Reverb");
    default: return tr("Echo");
    }
}
QString TimelineView::knobName(int track, int fx, int param) const {
    if (fx == 0) return stripName(param);
    for (const Track& t : m_arrange.tracks()) if (t.id == track) for (const Fx& f : t.fx) if (f.id == fx)
        return RigView::text(f.block->spec().name) + QStringLiteral(" · ") + RigView::text(f.block->spec().params[static_cast<size_t>(param)].name);
    return {};
}
std::vector<TimelineView::Row> TimelineView::rowsOf(int track) const {
    std::vector<Row> all;
    const auto i = m_rows.find(track);
    float a, b;
    if (i != m_rows.end()) for (const Row& r : i->second) if (m_arrange.range(track, r.fx, r.param, a, b)) all.push_back(r);
    return all;
}
double TimelineView::autoTop(int i) const {
    const int id = m_arrange.tracks()[static_cast<size_t>(i)].id;
    return laneTop(i) + laneHeight(i) - kAuto * static_cast<double>(rowsOf(id).size());
}
void TimelineView::showCurve(int track, int fx, int param) {
    auto& rows = m_rows[track];
    if (std::none_of(rows.begin(), rows.end(), [&](const Row& r) { return r.fx == fx && r.param == param; })) rows.push_back({fx, param});
    refresh();
}

// A volume as on its fader: finer near 0 dB. An effect as its knob turns.
double TimelineView::toLane(int track, const Row& r, double v) const {
    float min = 0, max = 1;
    if (!m_arrange.range(track, r.fx, r.param, min, max)) return 0;
    if (r.fx == 0 && r.param == Strip::Volume) return v >= -20 ? (400 + (v + 20) * 18.75) / 1000 : .4 * (v + 60) / 40;
    if (r.fx) for (const Track& t : m_arrange.tracks()) if (t.id == track) for (const Fx& f : t.fx) if (f.id == r.fx) return RigView::toTurn(f.block->spec().params[static_cast<size_t>(r.param)], v);
    return (v - min) / (max - min);
}
double TimelineView::fromLane(int track, const Row& r, double up) const {
    float min = 0, max = 1;
    up = std::clamp(up, 0.0, 1.0);
    if (!m_arrange.range(track, r.fx, r.param, min, max)) return 0;
    if (r.fx == 0 && r.param == Strip::Volume) return up >= .4 ? -20 + (up * 1000 - 400) / 18.75 : up / .4 * 40 - 60;
    if (r.fx) for (const Track& t : m_arrange.tracks()) if (t.id == track) for (const Fx& f : t.fx) if (f.id == r.fx) return RigView::fromTurn(f.block->spec().params[static_cast<size_t>(r.param)], up);
    return min + up * (max - min);
}
QString TimelineView::valueText(int track, const Row& r, double v) const {
    if (r.fx == 0) {
        if (r.param == Strip::Volume) return v <= -60 ? QStringLiteral("-∞ dB") : QStringLiteral("%1 dB").arg(v, 0, 'f', 1);
        return QString::number(v, 'f', r.param == Strip::Pan || r.param == Strip::Reverb || r.param == Strip::Delay ? 0 : 1);
    }
    for (const Track& t : m_arrange.tracks()) if (t.id == track) for (const Fx& f : t.fx) if (f.id == r.fx) return RigView::valueText(f.block->spec().params[static_cast<size_t>(r.param)], v);
    return {};
}

static double rowY(double top, double up) { return top + 6 + (kAuto - 13) * (1 - up); }

int TimelineView::pointAt(int track, const Row& r, double top, QPointF p) const {
    for (const Track& t : m_arrange.tracks()) if (t.id == track) if (const Curve* c = t.curve(r.fx, r.param))
        for (size_t i = 0; i < c->points.size(); ++i)
            if (std::hypot(x(c->points[i].at) - p.x(), rowY(top, toLane(track, r, c->points[i].value)) - p.y()) < 8) return static_cast<int>(i);
    return -1;
}

void TimelineView::drawAutomation(QPainter& p, const Track& t, double top) {
    const int W = viewport()->width(), H = viewport()->height();
    const QColor c = sourceColor(t.source);
    for (const Row& r : rowsOf(t.id)) {
        const double y = top;
        top += kAuto;
        if (top < kRuler || y > H) continue;
        const Curve* k = t.curve(r.fx, r.param);
        p.setClipRect(0, kRuler, W, H - kRuler);
        p.fillRect(QRectF(0, y, W, kAuto - 1), QColor(0x17, 0x1a, 0x20));
        p.fillRect(QRectF(0, y, kHead - 2, kAuto - 1), QColor(0x20, 0x24, 0x2b));
        p.fillRect(QRectF(0, y, 5, kAuto - 1), c.darker(170));
        const double now = k && m_arrange.playing() ? k->value(m_arrange.position()) : m_arrange.knob(t.id, r.fx, r.param);
        p.setPen(QColor(0xe6, 0xe8, 0xec));
        p.drawText(QRectF(14, y + 8, kHead - 20, 16), Qt::AlignVCenter | Qt::AlignLeft, p.fontMetrics().elidedText(knobName(t.id, r.fx, r.param), Qt::ElideMiddle, kHead - 20));
        p.setPen(QColor(0x8d, 0x95, 0xa3));
        p.drawText(QRectF(14, y + 26, kHead - 20, 16), Qt::AlignVCenter | Qt::AlignLeft, valueText(t.id, r, now));
        p.setClipRect(kHead, kRuler, W - kHead, H - kRuler);
        if (!k) {                                            // not written: where the knob is
            p.setPen(QPen(QColor(c.red(), c.green(), c.blue(), 130), 1.2, Qt::DashLine));
            p.drawLine(QPointF(kHead, rowY(y, toLane(t.id, r, now))), QPointF(W, rowY(y, toLane(t.id, r, now))));
            continue;
        }
        QPainterPath line;
        const double from = std::max<double>(kHead, x(0));
        bool first = true;
        for (double px = from; px <= W + 3; px += 3) {       // a straight line of dB is not one on a fader
            const QPointF q(px, rowY(y, toLane(t.id, r, k->value(frame(px)))));
            if (first) line.moveTo(q); else line.lineTo(q);
            first = false;
        }
        QPainterPath fill = line;
        fill.lineTo(W + 3, y + kAuto - 1);
        fill.lineTo(from, y + kAuto - 1);
        p.fillPath(fill, QColor(c.red(), c.green(), c.blue(), 34));
        p.setPen(QPen(c, 1.8));
        p.setBrush(Qt::NoBrush);
        p.drawPath(line);
        for (size_t i = 0; i < k->points.size(); ++i) {
            const QPointF q(x(k->points[i].at), rowY(y, toLane(t.id, r, k->points[i].value)));
            if (q.x() < kHead - 6 || q.x() > W + 6) continue;
            const bool held = m_drag.part == AutoRow && m_drag.track == t.id && m_curve.fx == r.fx && m_curve.param == r.param && i == m_point;
            p.setPen(QPen(QColor(0x14, 0x17, 0x1c), 1.2));
            p.setBrush(held ? QColor(Qt::white) : c.lighter(140));
            p.drawEllipse(q, held ? 5.5 : 4.2, held ? 5.5 : 4.2);
            if (held) { p.setPen(Qt::white); p.drawText(QPointF(std::min(q.x() + 9, W - 70.0), std::clamp(q.y() + 4, y + 13, y + kAuto - 8)), valueText(t.id, r, k->points[i].value)); }
        }
    }
}

void TimelineView::movePoint(QPointF p, bool free) {
    Curve c = m_curve;
    const Row r{c.fx, c.param};
    // Between its neighbours: points do not pass one another.
    const int64_t low = m_point ? c.points[m_point - 1].at : 0, high = m_point + 1 < c.points.size() ? c.points[m_point + 1].at : INT64_MAX;
    c.points[m_point].at = std::clamp(snapped(frame(std::max<double>(kHead, p.x())), free), low, high);
    c.points[m_point].value = static_cast<float>(fromLane(m_drag.track, r, 1 - (p.y() - m_rowTop - 6) / (kAuto - 13)));
    m_arrange.setCurve(m_drag.track, c);
    viewport()->update();
}

void TimelineView::autoMenu(int track, QPoint at) {
    QMenu m(this);
    const Track* t = nullptr;
    for (const Track& k : m_arrange.tracks()) if (k.id == track) t = &k;
    if (!t) return;
    const auto entry = [&](QMenu* menu, int fx, int param, const QString& name) {
        const auto rows = rowsOf(track);
        const bool shown = std::any_of(rows.begin(), rows.end(), [&](const Row& r) { return r.fx == fx && r.param == param; });
        QAction* a = menu->addAction((t->curve(fx, param) ? QStringLiteral("● ") : QString()) + name);
        a->setCheckable(true);
        a->setChecked(shown);
        connect(a, &QAction::triggered, this, [this, track, fx, param](bool on) {
            if (on) return showCurve(track, fx, param);
            std::erase_if(m_rows[track], [&](const Row& r) { return r.fx == fx && r.param == param; });
            refresh();
        });
    };
    m.addSection(tr("Automation"));
    for (int k = 0; k < Strip::KnobCount; ++k) entry(&m, 0, k, stripName(k));
    for (const Fx& f : t->fx) {
        QMenu* sub = m.addMenu(RigView::text(f.block->spec().name));
        for (size_t k = 0; k < f.block->spec().params.size(); ++k) entry(sub, f.id, static_cast<int>(k), RigView::text(f.block->spec().params[k].name));
    }
    m.exec(at);
}

QString TimelineView::clipName(const Clip& c) const {
    const Take* t = m_arrange.takeOf(c);
    return t ? takeName(*t) : QFileInfo(QString::fromStdString(c.wave->path)).completeBaseName();
}

void TimelineView::readPeaks(int track) {
    for (const Take* t : takesOf(track)) {
        if (t->peaks) continue;
        QThreadPool::globalInstance()->start([me = QPointer<TimelineView>(this), id = t->id, file = t->file] {
            std::string error;
            const auto w = Wave::load(file, error);
            if (!w) return;
            auto peaks = std::make_shared<const std::vector<float>>(w->peaks);
            QMetaObject::invokeMethod(qApp, [me, id, file, peaks, n = w->frames] {
                const Take* k = me ? me->m_arrange.take(id) : nullptr;
                if (!k || k->file != file) return;
                Take read = *k;
                read.peaks = peaks;
                read.frames = n;
                me->m_arrange.changeTake(read);
                me->viewport()->update();
            }, Qt::QueuedConnection);
        });
    }
}

void TimelineView::choose(int track, int take, int64_t from, int64_t to, int64_t shift) {
    std::string error;
    m_arrange.remember();
    QGuiApplication::setOverrideCursor(Qt::WaitCursor);
    const bool ok = m_arrange.useTake(track, take, from, to, error, shift);
    QGuiApplication::restoreOverrideCursor();
    if (!ok) { m_arrange.undo(); emit problem(QString::fromStdString(error)); return; }
    for (const Track& t : m_arrange.tracks()) if (t.id == track) for (const Clip& c : t.clips) if (c.start <= from && from < c.end()) m_clip = c.id;
    emit edited();
}
int64_t TimelineView::snapped(int64_t f, bool free) const {
    if (!m_snap || free) return f;
    const double beat = m_arrange.frame(1);
    return std::llround(std::llround(static_cast<double>(f) / beat) * beat);
}

const Clip* TimelineView::clip(int id, int* track) const {
    for (const Track& t : m_arrange.tracks()) for (const Clip& c : t.clips) if (c.id == id) { if (track) *track = t.id; return &c; }
    return nullptr;
}

void TimelineView::layoutBars() {
    const double end = static_cast<double>(m_arrange.length() + kRate * 20) * m_scale;
    const int w = viewport()->width() - kHead, h = viewport()->height() - kRuler;
    horizontalScrollBar()->setRange(0, std::max(0, static_cast<int>(end) - w));
    horizontalScrollBar()->setPageStep(w);
    horizontalScrollBar()->setSingleStep(40);
    verticalScrollBar()->setRange(0, std::max(0, static_cast<int>(laneTop(static_cast<int>(m_arrange.tracks().size())) - kRuler + verticalScrollBar()->value()) + 8 - h));
    verticalScrollBar()->setPageStep(h);
    verticalScrollBar()->setSingleStep(kLane / 2);
}

void TimelineView::refresh() {
    if (!clip(m_clip)) m_clip = 0;
    for (const int t : m_open) readPeaks(t);
    layoutBars();
    viewport()->update();
}
void TimelineView::resizeEvent(QResizeEvent*) { layoutBars(); }

void TimelineView::showPlayhead() {
    const double now = x(m_arrange.position());
    if (now == m_headX) return;
    if (!m_rows.empty() && m_arrange.playing()) viewport()->update(0, kRuler, kHead, viewport()->height());   // the values of the lines
    if (m_arrange.playing() && m_drag.part == Nothing && (now > viewport()->width() - 20 || now < kHead)) {   // turns the page
        horizontalScrollBar()->setValue(static_cast<int>(static_cast<double>(m_arrange.position()) * m_scale) - 40);
        viewport()->update();
    } else {
        viewport()->update(QRectF(m_headX - 7, 0, 14, viewport()->height()).toRect());
        viewport()->update(QRectF(now - 7, 0, 14, viewport()->height()).toRect());
    }
    m_headX = x(m_arrange.position());
}

void TimelineView::zoom(double by, int around) {
    if (around < 0) around = std::clamp(static_cast<int>(x(m_arrange.position())), kHead, viewport()->width());
    const int64_t f = frame(around);
    m_scale = std::clamp(m_scale * by, 4.0 / kRate, 4000.0 / kRate);
    layoutBars();
    horizontalScrollBar()->setValue(static_cast<int>(static_cast<double>(f) * m_scale) - (around - kHead));
    viewport()->update();
}

void TimelineView::zoomToFit() {
    const int64_t n = std::max<int64_t>(m_arrange.length(), kRate * 8);
    m_scale = std::clamp((viewport()->width() - kHead - 30) / static_cast<double>(n), 4.0 / kRate, 4000.0 / kRate);
    layoutBars();
    horizontalScrollBar()->setValue(0);
    viewport()->update();
}

TimelineView::Hit TimelineView::hit(QPointF p) const {
    Hit h;
    if (p.y() < kRuler) { h.part = p.x() >= kHead ? Ruler : Nothing; return h; }
    const int lane = laneAt(p.y());
    if (lane < 0) return h;
    const Track& t = m_arrange.tracks()[static_cast<size_t>(lane)];
    h.track = t.id;
    const double top = laneTop(lane);
    if (const double under = autoTop(lane); p.y() >= under) {
        h.part = AutoRow;
        h.row = static_cast<int>((p.y() - under) / kAuto);
        return h;
    }
    if (p.y() > top + kLane) {
        const auto all = takesOf(t.id);
        const auto i = static_cast<size_t>((p.y() - top - kLane) / kTake);
        if (i < all.size()) { h.part = TakeRow; h.take = all[i]->id; }
        return h;
    }
    if (p.x() < kHead) {
        h.part = Head;
        if (p.y() > top + 7 && p.y() < top + 29 && p.x() > 118) { h.part = Auto; return h; }
        if (p.y() > top + 38 && p.y() < top + 62 && p.x() > 79 && p.x() < 144 && !takesOf(t.id).empty()) h.part = Takes;
        else if (p.y() > top + 38 && p.y() < top + 62) { if (p.x() > 14 && p.x() < 42) h.part = Mute; else if (p.x() > 46 && p.x() < 74) h.part = Solo; }
        return h;
    }
    for (auto it = t.clips.rbegin(); it != t.clips.rend(); ++it) {
        const double a = x(it->start), b = x(it->end());
        if (p.x() < a - 3 || p.x() > b + 3) continue;
        h.clip = it->id;
        h.part = Body;
        const double fi = a + static_cast<double>(it->fadeIn) * m_scale, fo = b - static_cast<double>(it->fadeOut) * m_scale;
        if (p.y() < top + 20 && std::fabs(p.x() - std::max(fi, a + 6)) < 7) h.part = FadeIn;
        else if (p.y() < top + 20 && std::fabs(p.x() - std::min(fo, b - 6)) < 7) h.part = FadeOut;
        else if (p.x() < a + 6 && b - a > 20) h.part = Left;
        else if (p.x() > b - 6 && b - a > 20) h.part = Right;
        return h;
    }
    return h;
}

void TimelineView::paintEvent(QPaintEvent* e) {
    QPainter p(viewport());
    p.setRenderHint(QPainter::Antialiasing);
    const int W = viewport()->width(), H = viewport()->height();
    const QColor back(0x1b, 0x1e, 0x24), text(0xe6, 0xe8, 0xec), dim(0x8d, 0x95, 0xa3);
    p.fillRect(e->rect(), back);
    QFont f = font();
    f.setPixelSize(11);
    p.setFont(f);
    const auto& tracks = m_arrange.tracks();
    // Bars and beats.
    const double beat = m_arrange.frame(1) * m_scale;
    const int perBar = m_arrange.beats();
    int step = 1;
    while (beat * perBar * step < 46) step *= 2;
    p.setClipRect(kHead, 0, W - kHead, H);
    const int64_t partFrom = m_arrange.partFrom(), partTo = m_arrange.partTo();
    if (partTo > partFrom) p.fillRect(QRectF(x(partFrom), 0, x(partTo) - x(partFrom), H), QColor(0xff, 0xb0, 0x3a, 26));
    const int64_t first = static_cast<int64_t>(horizontalScrollBar()->value() / beat);
    for (int64_t b = first; x(0) + static_cast<double>(b) * beat < W; ++b) {
        const double at = x(0) + static_cast<double>(b) * beat;
        const bool bar = b % perBar == 0;
        if (!bar && beat < 9) continue;
        if (bar && b / perBar % step && beat * perBar < 9) continue;
        p.setPen(QPen(QColor(255, 255, 255, bar ? 38 : 14), 1));
        p.drawLine(QPointF(at, bar ? 16 : kRuler), QPointF(at, H));
        if (bar && b / perBar % step == 0) { p.setPen(dim); p.drawText(QPointF(at + 4, 13), QString::number(b / perBar + 1)); }
    }
    if (partTo > partFrom) p.fillRect(QRectF(x(partFrom), kRuler - 6, x(partTo) - x(partFrom), 5), QColor(0xff, 0xb0, 0x3a));
    p.setClipRect(0, kRuler, W, H - kRuler);
    for (int i = 0; i < static_cast<int>(tracks.size()); ++i) {
        const Track& t = tracks[static_cast<size_t>(i)];
        const double top = laneTop(i);
        if (top > H || top + laneHeight(i) < kRuler) continue;
        const QColor c = sourceColor(t.source);
        const bool muted = t.strip->mute.load(), solo = t.strip->solo.load();
        p.setClipRect(kHead, kRuler, W - kHead, H - kRuler);
        p.setPen(QPen(QColor(0, 0, 0, 120), 1));
        p.drawLine(QPointF(kHead, top + kLane), QPointF(W, top + kLane));
        for (const Clip& k : t.clips) {
            const double a = x(k.start), b = x(k.end());
            if (b < kHead || a > W) continue;
            const QRectF r(a, top + 3, std::max(3.0, b - a), kLane - 6);
            const bool sel = k.id == m_clip;
            QColor fill = c;
            fill.setAlpha(muted ? 40 : 84);
            p.setPen(QPen(sel ? QColor(255, 255, 255) : c, sel ? 2 : 1));
            p.setBrush(fill);
            p.drawRoundedRect(r, 5, 5);
            // The sound: one line a pixel, with its fades.
            QColor wave = c.lighter(155);
            wave.setAlpha(muted ? 90 : 235);
            p.setPen(QPen(wave, 1));
            p.setRenderHint(QPainter::Antialiasing, false);
            const double mid = r.center().y() + 5, half = r.height() / 2 - 8, gain = std::pow(10.0, k.gainDb / 20);
            const double perPixel = 1 / m_scale;
            const int from = std::max({kHead, static_cast<int>(a) + 1, e->rect().left() - 1}), to = std::min({W, static_cast<int>(b), e->rect().right() + 2});
            for (int px = from; px < to; ++px) {
                const auto t0 = static_cast<int64_t>((px - a) * perPixel);
                const auto p0 = static_cast<size_t>((k.from + t0) / Wave::kPeak), p1 = static_cast<size_t>((k.from + t0 + static_cast<int64_t>(perPixel)) / Wave::kPeak);
                float v = 0;
                for (size_t q = p0; q <= p1 && q < k.wave->peaks.size(); ++q) v = std::max(v, k.wave->peaks[q]);
                double g = gain;
                if (t0 < k.fadeIn) g *= static_cast<double>(t0) / static_cast<double>(k.fadeIn);
                if (k.length - t0 < k.fadeOut) g *= static_cast<double>(k.length - t0) / static_cast<double>(k.fadeOut);
                const int h = static_cast<int>(half * std::min(1.0, std::sqrt(v * g)));   // a root: quiet passages can be seen
                p.drawLine(px, static_cast<int>(mid) - h, px, static_cast<int>(mid) + h);
            }
            p.setRenderHint(QPainter::Antialiasing);
            const double fi = a + static_cast<double>(k.fadeIn) * m_scale, fo = b - static_cast<double>(k.fadeOut) * m_scale;
            p.setPen(QPen(QColor(255, 255, 255, 190), 1.4));
            if (k.fadeIn) p.drawLine(QPointF(a, r.bottom()), QPointF(fi, r.top()));
            if (k.fadeOut) p.drawLine(QPointF(fo, r.top()), QPointF(b, r.bottom()));
            if (sel && b - a > 26) {
                p.setPen(Qt::NoPen);
                p.setBrush(Qt::white);
                p.drawEllipse(QPointF(std::max(fi, a + 6), r.top() + 6), 3.6, 3.6);
                p.drawEllipse(QPointF(std::min(fo, b - 6), r.top() + 6), 3.6, 3.6);
            }
            if (r.width() > 60) {
                p.setPen(QColor(255, 255, 255, 215));
                p.drawText(QRectF(std::max(a, double(kHead)) + 14, r.top() + 1, r.right() - std::max(a, double(kHead)) - 28, 14), Qt::AlignVCenter | Qt::AlignLeft,
                           p.fontMetrics().elidedText(clipName(k), Qt::ElideRight, static_cast<int>(r.width()) - 28));
            }
        }
        if (m_open.contains(t.id)) drawTakes(p, t, top + kLane);
        drawAutomation(p, t, autoTop(i));
        if (t.source == Source::Group) {                      // what goes through it
            QStringList in;
            for (const Track& o : tracks) if (o.into == t.id) in << QString::fromStdString(o.name);
            p.setClipRect(kHead, kRuler, W - kHead, H - kRuler);
            p.setPen(dim);
            p.drawText(QRectF(kHead + 14, top, W - kHead - 28, kLane), Qt::AlignVCenter | Qt::AlignLeft,
                       in.isEmpty() ? tr("Group: send tracks into it from the mixing desk.") : tr("Group: %1").arg(in.join(QStringLiteral(", "))));
        }
        // The head of the track.
        p.setClipRect(0, kRuler, W, H - kRuler);
        p.setPen(Qt::NoPen);
        p.setBrush(t.id == m_track ? QColor(0x37, 0x3d, 0x48) : QColor(0x29, 0x2d, 0x35));
        p.drawRect(QRectF(0, top, kHead - 2, kLane - 1));
        p.setBrush(c);
        p.drawRect(QRectF(0, top, 5, kLane - 1));
        QFont bold = f;
        bold.setBold(true);
        bold.setPixelSize(12);
        p.setFont(bold);
        p.setPen(text);
        p.drawText(QRectF(14, top + 8, kHead - 48, 20), Qt::AlignVCenter | Qt::AlignLeft, p.fontMetrics().elidedText(QString::fromStdString(t.name), Qt::ElideRight, kHead - 48));
        {   // Its automation: a little curve, lit when it has some.
            const QRectF r(119, top + 8, 25, 20);
            p.setPen(QPen(QColor(0, 0, 0, 140), 1));
            p.setBrush(!rowsOf(t.id).empty() ? c : QColor(0x44, 0x4b, 0x57));
            p.drawRoundedRect(r, 4, 4);
            QPainterPath w(QPointF(r.left() + 5, r.bottom() - 6));
            w.lineTo(r.left() + 10, r.top() + 6);
            w.lineTo(r.left() + 15, r.bottom() - 8);
            w.lineTo(r.right() - 5, r.top() + 5);
            p.setBrush(Qt::NoBrush);
            p.setPen(QPen(!rowsOf(t.id).empty() ? QColor(0x14, 0x14, 0x14) : t.curves.empty() ? QColor(0xc4, 0xca, 0xd4) : QColor(0xff, 0x6b, 0x57), 1.6));
            p.drawPath(w);
            p.setPen(text);
        }
        const auto button = [&](double left, const QString& s, bool on, const QColor& lit) {
            const QRectF r(left, top + 39, 26, 21);
            p.setPen(QPen(QColor(0, 0, 0, 140), 1));
            p.setBrush(on ? lit : QColor(0x44, 0x4b, 0x57));
            p.drawRoundedRect(r, 4, 4);
            p.setPen(on ? QColor(0x14, 0x14, 0x14) : text);
            p.drawText(r, Qt::AlignCenter, s);
        };
        button(15, QStringLiteral("M"), muted, QColor(0xff, 0x6b, 0x57));
        button(47, QStringLiteral("S"), solo, QColor(0xff, 0xd1, 0x4d));
        if (const size_t n = takesOf(t.id).size()) {          // its takes: shown or not
            const bool open = m_open.contains(t.id);
            const QRectF r(79, top + 39, 65, 21);
            p.setPen(QPen(QColor(0, 0, 0, 140), 1));
            p.setBrush(open ? c : QColor(0x44, 0x4b, 0x57));
            p.drawRoundedRect(r, 4, 4);
            p.setPen(open ? QColor(0x14, 0x14, 0x14) : text);
            p.drawText(r, Qt::AlignCenter, p.fontMetrics().elidedText((open ? QStringLiteral("▾ ") : QStringLiteral("▸ ")) + tr("Takes %1").arg(n), Qt::ElideRight, 62));
        }
        p.setFont(f);
    }
    p.setClipping(false);
    p.fillRect(0, 0, kHead - 2, kRuler, QColor(0x23, 0x27, 0x2e));
    p.setPen(QColor(0, 0, 0, 160));
    p.drawLine(0, kRuler, W, kRuler);
    if (tracks.empty()) {
        p.setPen(dim);
        QFont big = f;
        big.setPixelSize(14);
        p.setFont(big);
        p.drawText(QRectF(40, kRuler, W - 80, H - kRuler), Qt::AlignCenter | Qt::TextWordWrap,
                   tr("Nothing here yet. What you record with an instrument comes here by itself, on its own track; you can also drop sound files here."));
    }
    const double head = x(m_arrange.position());
    if (head >= kHead - 1) {
        p.setPen(QPen(QColor(0xff, 0x4d, 0x3d), 1.6));
        p.drawLine(QPointF(head, 14), QPointF(head, H));
        QPainterPath tip;
        tip.addPolygon(QPolygonF({{head - 6, 6}, {head + 6, 6}, {head, 16}}));
        p.fillPath(tip, QColor(0xff, 0x4d, 0x3d));
    }
    m_headX = head;
}

// The takes of a track, one under the other; what the track plays of each is lit.
void TimelineView::drawTakes(QPainter& p, const Track& t, double top) {
    const int W = viewport()->width(), H = viewport()->height();
    const QColor c = sourceColor(t.source);
    double y = top;
    for (const Take* k : takesOf(t.id)) {
        const QRectF row(0, y, W, kTake);
        y += kTake;
        if (row.bottom() < kRuler || row.top() > H) continue;
        p.setClipRect(0, kRuler, W, H - kRuler);
        p.fillRect(row, QColor(0x15, 0x18, 0x1d));
        p.fillRect(QRectF(0, row.top(), kHead - 2, kTake - 1), QColor(0x20, 0x24, 0x2b));
        p.fillRect(QRectF(0, row.top(), 5, kTake - 1), c.darker(170));
        p.setPen(QColor(0xc4, 0xca, 0xd4));
        p.drawText(QRectF(18, row.top(), kHead - 26, kTake - 1), Qt::AlignVCenter | Qt::AlignLeft, p.fontMetrics().elidedText((k->star ? QStringLiteral("★ ") : QString()) + takeName(*k), Qt::ElideRight, kHead - 28));
        p.setClipRect(kHead, kRuler, W - kHead, H - kRuler);
        const double a = x(k->at), b = x(k->at + k->frames);
        const QRectF r(a, row.top() + 2, std::max(3.0, b - a), kTake - 5);
        p.setPen(QPen(c.darker(190), 1));
        p.setBrush(QColor(0x1e, 0x22, 0x29));
        p.drawRoundedRect(r, 3, 3);
        std::vector<std::pair<double, double>> used;
        for (const Clip& u : t.clips) if (u.wave->path == k->file && u.start - u.from == k->at) used.push_back({x(u.start), x(u.end())});
        for (const auto& [from, to] : used) { QColor lit = c; lit.setAlpha(90); p.fillRect(QRectF(from, r.top(), to - from, r.height()), lit); }
        if (k->peaks) {
            p.setRenderHint(QPainter::Antialiasing, false);
            const double perPixel = 1 / m_scale, mid = r.center().y(), half = r.height() / 2 - 2;
            QColor on = c.lighter(155), off = c;
            off.setAlpha(120);
            for (int px = std::max(kHead, static_cast<int>(a) + 1), to = std::min(W, static_cast<int>(b)); px < to; ++px) {
                const auto p0 = static_cast<size_t>((px - a) * perPixel / Wave::kPeak), p1 = static_cast<size_t>((px - a + 1) * perPixel / Wave::kPeak);
                float v = 0;
                for (size_t q = p0; q <= p1 && q < k->peaks->size(); ++q) v = std::max(v, (*k->peaks)[q]);
                const int h = static_cast<int>(half * std::sqrt(static_cast<double>(std::min(1.0f, v))));
                p.setPen(std::any_of(used.begin(), used.end(), [px](const auto& u) { return px >= u.first && px < u.second; }) ? on : off);
                p.drawLine(QPointF(px, mid - h), QPointF(px, mid + h));
            }
            p.setRenderHint(QPainter::Antialiasing);
        }
        if (m_drag.part == TakeRow && m_drag.take == k->id && m_moved) {
            p.setPen(QPen(Qt::white, 1.5));
            p.setBrush(QColor(255, 255, 255, 50));
            p.drawRect(QRectF(x(m_pickFrom), r.top(), x(m_pickTo) - x(m_pickFrom), r.height()));
        }
    }
}

const std::vector<Curve>& TimelineView::curvesOf(int track) const {
    static const std::vector<Curve> none;
    for (const Track& t : m_arrange.tracks()) if (t.id == track) return t.curves;
    return none;
}

void TimelineView::mousePressEvent(QMouseEvent* e) {
    if (e->button() != Qt::LeftButton && e->button() != Qt::RightButton) return;
    const Hit h = hit(e->position());
    m_clip = h.clip;
    if (h.track) m_track = h.track;
    viewport()->update();
    if (e->button() == Qt::RightButton) return;
    m_drag = h;
    m_from = e->position();
    m_moved = false;
    if (h.part == Mute || h.part == Solo) {
        for (const Track& t : m_arrange.tracks()) if (t.id == h.track) { auto& b = h.part == Mute ? t.strip->mute : t.strip->solo; b.store(!b.load()); }
        m_drag = Hit();
        emit edited();
    } else if (h.part == Takes) {
        if (!m_open.erase(h.track)) { m_open.insert(h.track); readPeaks(h.track); }
        m_drag = Hit();
        layoutBars();
    } else if (h.part == Auto) {
        m_drag = Hit();
        autoMenu(h.track, viewport()->mapToGlobal(e->position().toPoint()));
    } else if (h.part == AutoRow) {
        const auto rows = rowsOf(h.track);
        const int lane = laneAt(e->position().y());
        if (e->position().x() < kHead || h.row >= static_cast<int>(rows.size()) || lane < 0) { m_drag = Hit(); return; }
        const Row r = rows[static_cast<size_t>(h.row)];
        m_rowTop = autoTop(lane) + h.row * kAuto;
        m_curve = Curve();
        m_curve.fx = r.fx;
        m_curve.param = r.param;
        for (const Track& t : m_arrange.tracks()) if (t.id == h.track) if (const Curve* c = t.curve(r.fx, r.param)) m_curve = *c;
        m_arrange.remember();
        const int on = pointAt(h.track, r, m_rowTop, e->position());
        if (on >= 0) m_point = static_cast<size_t>(on);
        else {                                              // a new one, held at once
            const int64_t at = std::max<int64_t>(0, snapped(frame(e->position().x()), e->modifiers() & Qt::AltModifier));
            const auto i = std::upper_bound(m_curve.points.begin(), m_curve.points.end(), at, [](int64_t f, const Point& q) { return f < q.at; });
            m_point = static_cast<size_t>(i - m_curve.points.begin());
            m_curve.points.insert(i, {at, 0});
            movePoint(e->position(), e->modifiers() & Qt::AltModifier);
        }
    } else if (h.part == TakeRow) {
        m_pickFrom = m_pickTo = frame(e->position().x());
        if (e->position().x() < kHead) m_drag = Hit();
    } else if (h.part == Ruler) m_arrange.seek(snapped(frame(e->position().x()), e->modifiers() & Qt::AltModifier));
    else if (h.part == Nothing && e->position().x() >= kHead) m_arrange.seek(snapped(frame(e->position().x()), e->modifiers() & Qt::AltModifier));
    else if (const Clip* c = clip(h.clip)) m_before = *c;
}

void TimelineView::mouseMoveEvent(QMouseEvent* e) {
    const QPointF p = e->position();
    if (!(e->buttons() & Qt::LeftButton)) {
        const Part part = hit(p).part;
        viewport()->setCursor(part == Left || part == Right ? Qt::SizeHorCursor : part == FadeIn || part == FadeOut ? Qt::PointingHandCursor
                              : part == Body ? Qt::OpenHandCursor : part == Mute || part == Solo || part == Takes || part == Auto ? Qt::PointingHandCursor : part == AutoRow && p.x() >= kHead ? Qt::CrossCursor : part == TakeRow && p.x() >= kHead ? Qt::IBeamCursor : Qt::ArrowCursor);
        return;
    }
    if (m_drag.part == AutoRow) {
        if (m_moved || (p - m_from).manhattanLength() > 2) { m_moved = true; movePoint(p, e->modifiers() & Qt::AltModifier); }
        return;
    }
    if (m_drag.part == Nothing || m_drag.part == Head || (!m_moved && (p - m_from).manhattanLength() < 5)) return;
    const bool free = e->modifiers() & Qt::AltModifier;
    if (m_drag.part == Ruler) {
        const int64_t a = snapped(frame(m_from.x()), free), b = snapped(frame(p.x()), free);
        m_arrange.setPart(std::min(a, b), std::max(a, b));
        m_moved = true;
        emit cycleChanged();
        viewport()->update();
        return;
    }
    if (m_drag.part == TakeRow) {
        const int64_t a = snapped(frame(std::max<double>(kHead, m_from.x())), free), b = snapped(frame(std::max<double>(kHead, p.x())), free);
        m_pickFrom = std::min(a, b);
        m_pickTo = std::max(a, b);
        m_moved = true;
        viewport()->update();
        return;
    }
    int track = 0;
    if (!clip(m_drag.clip, &track)) return;
    if (!m_moved) {
        m_arrange.remember();
        m_moved = true;
        m_curvesTrack = track;
        m_curvesBefore = curvesOf(track);
    }
    const auto by = static_cast<int64_t>((p.x() - m_from.x()) / m_scale);
    Clip c = m_before;
    const int64_t least = kRate / 50;
    switch (m_drag.part) {
    case Body: {
        c.start = std::max<int64_t>(0, snapped(m_before.start + by, free));
        const int lane = laneAt(p.y());
        if (lane >= 0) {
            const int to = m_arrange.tracks()[static_cast<size_t>(lane)].id;
            if (to != track && m_arrange.moveClipTo(track, c.id, to)) m_track = track = to;
        }
        break;
    }
    case Left: {
        const int64_t at = std::clamp(snapped(m_before.start + by, free), std::max<int64_t>(0, m_before.start - m_before.from), m_before.end() - least);
        c.from += at - c.start;
        c.length -= at - c.start;
        c.start = at;
        break;
    }
    case Right: c.length = std::clamp(snapped(m_before.end() + by, free) - c.start, least, c.wave->frames - c.from); break;
    case FadeIn: c.fadeIn = std::clamp<int64_t>(m_before.fadeIn + by, 0, c.length - c.fadeOut); break;
    case FadeOut: c.fadeOut = std::clamp<int64_t>(m_before.fadeOut - by, 0, c.length - c.fadeIn); break;
    default: break;
    }
    m_arrange.setClip(track, c);
    // On another track, its effects are not there to follow: the automation stays where it was.
    if (m_drag.part == Body && m_follow) m_arrange.moveCurves(m_curvesTrack, m_curvesBefore, m_before.start, m_before.end(), track == m_curvesTrack ? c.start - m_before.start : 0);
    layoutBars();
    viewport()->update();
}

void TimelineView::mouseReleaseEvent(QMouseEvent*) {
    if (m_drag.part == AutoRow) {
        m_drag = Hit();
        emit edited();
        viewport()->update();
        return;
    }
    if (m_drag.part == TakeRow) {
        const Hit d = m_drag;
        const bool dragged = m_moved && m_pickTo > m_pickFrom, clicked = !m_moved;
        m_drag = Hit();
        if (dragged) choose(d.track, d.take, m_pickFrom, m_pickTo);
        else if (clicked) {      // a click: the piece of the track above it, or the whole take where there is none
            int64_t from = 0, to = INT64_MAX;
            for (const Track& t : m_arrange.tracks()) if (t.id == d.track) for (const Clip& c : t.clips) if (c.start <= m_pickFrom && m_pickFrom < c.end()) { from = c.start; to = c.end(); }
            choose(d.track, d.take, from, to);
        }
        viewport()->update();
        return;
    }
    if (m_drag.part == Ruler && !m_moved && m_arrange.hasPart() && (m_arrange.position() < m_arrange.partFrom() || m_arrange.position() > m_arrange.partTo())) {
        m_arrange.setPart(0, 0);       // a click outside: no part to repeat any more
        emit cycleChanged();
    } else if (m_moved && m_drag.part != Ruler) emit edited();
    m_drag = Hit();
    viewport()->update();
}

void TimelineView::mouseDoubleClickEvent(QMouseEvent* e) {
    const Hit h = hit(e->position());
    if (h.part == Head) emit renameWanted(h.track);
    if (h.part == AutoRow) removePoint(h, e->position());
}

void TimelineView::removePoint(const Hit& h, QPointF p) {
    const auto rows = rowsOf(h.track);
    const int lane = laneAt(p.y());
    if (lane < 0 || h.row >= static_cast<int>(rows.size())) return;
    const Row r = rows[static_cast<size_t>(h.row)];
    const int i = pointAt(h.track, r, autoTop(lane) + h.row * kAuto, p);
    if (i < 0) return;
    for (const Track& t : m_arrange.tracks()) if (t.id == h.track) if (const Curve* c = t.curve(r.fx, r.param)) {
        Curve n = *c;
        n.points.erase(n.points.begin() + i);
        m_arrange.remember();
        m_arrange.setCurve(h.track, n);
        break;
    }
    m_drag = Hit();
    emit edited();
}

void TimelineView::wheelEvent(QWheelEvent* e) {
    const int d = e->angleDelta().y() ? e->angleDelta().y() : e->angleDelta().x();
    if (e->modifiers() & Qt::ControlModifier) zoom(std::pow(1.2, d / 120.0), std::max(kHead, static_cast<int>(e->position().x())));
    else if (e->modifiers() & Qt::ShiftModifier || !e->angleDelta().y() || verticalScrollBar()->maximum() == 0) horizontalScrollBar()->setValue(horizontalScrollBar()->value() - d);
    else verticalScrollBar()->setValue(verticalScrollBar()->value() - d);
    viewport()->update();
    e->accept();
}

void TimelineView::contextMenuEvent(QContextMenuEvent* e) {
    const Hit h = hit(e->pos());
    if (!h.track) return;
    QMenu m(this);
    if (const Clip* c = clip(h.clip)) {
        m.addAction(tr("Split at the playhead"), this, &TimelineView::splitSelected);
        m.addAction(tr("Duplicate"), this, &TimelineView::duplicateSelected);
        QMenu* g = m.addMenu(tr("Volume of the clip: %1 dB").arg(c->gainDb, 0, 'f', 1));
        for (const int db : {12, 9, 6, 3, 0, -3, -6, -9, -12}) g->addAction((db > 0 ? QStringLiteral("+%1 dB") : QStringLiteral("%1 dB")).arg(db), this, [this, db] { setGain(db); });
        // The other takes of the same passage, where this clip is now.
        const Take* now = m_arrange.takeOf(*c);
        QMenu* others = nullptr;
        if (now && now->at != Take::kNowhere)
            for (const Take& t : m_arrange.takes()) {
                const int64_t shift = c->start - c->from - now->at;
                if (t.source != now->source || t.at == Take::kNowhere || t.at + shift >= c->end() || t.at + shift + t.frames <= c->start) continue;
                if (!others) others = m.addMenu(tr("Take"));
                QAction* a = others->addAction((t.star ? QStringLiteral("★ ") : QString()) + takeName(t), this, [this, track = h.track, id = t.id, from = c->start, to = c->end(), shift] { choose(track, id, from, to, shift); });
                a->setCheckable(true);
                a->setChecked(&t == now);
            }
        m.addAction(tr("Correct the pitch..."), this, [this, t = h.track, k = h.clip] { emit pitchWanted(t, k); });
        m.addAction(tr("Remove the clip"), this, &TimelineView::removeSelected);
        m.addSeparator();
    }
    const int t = h.track;
    if (h.part == TakeRow) if (const Take* k = m_arrange.take(h.take)) {
        m.addAction(k->star ? tr("No longer a favourite") : tr("Mark as a favourite"), this, [this, id = h.take] {
            if (const Take* now = m_arrange.take(id)) { Take n = *now; n.star = !n.star; m_arrange.changeTake(n); emit edited(); }
        });
        m.addSeparator();
    }
    if (h.part == AutoRow) {
        const auto rows = rowsOf(t);
        const int lane = laneAt(e->pos().y());
        if (lane >= 0 && h.row < static_cast<int>(rows.size())) {
            const Row r = rows[static_cast<size_t>(h.row)];
            if (pointAt(t, r, autoTop(lane) + h.row * kAuto, e->pos()) >= 0) m.addAction(tr("Remove the point"), this, [this, h, p = QPointF(e->pos())] { removePoint(h, p); });
            QAction* clear = m.addAction(tr("Clear this automation"), this, [this, t, r] { m_arrange.remember(); Curve c; c.fx = r.fx; c.param = r.param; m_arrange.setCurve(t, c); emit edited(); });
            for (const Track& k : m_arrange.tracks()) if (k.id == t) clear->setEnabled(k.curve(r.fx, r.param) != nullptr);
            m.addAction(tr("Hide this line"), this, [this, t, r] { std::erase_if(m_rows[t], [&](const Row& o) { return o.fx == r.fx && o.param == r.param; }); refresh(); });
            m.addSeparator();
        }
    }
    m.addAction(tr("Rename the track..."), this, [this, t] { emit renameWanted(t); });
    m.addAction(tr("Move the track up"), this, [this, t] { m_arrange.remember(); m_arrange.moveTrack(t, -1); emit edited(); });
    m.addAction(tr("Move the track down"), this, [this, t] { m_arrange.remember(); m_arrange.moveTrack(t, 1); emit edited(); });
    m.addAction(tr("Remove the track"), this, [this, t] { emit removeWanted(t); });
    m.exec(e->globalPos());
}

void TimelineView::keyPressEvent(QKeyEvent* e) {
    int track = 0;
    const Clip* c = clip(m_clip, &track);
    if (c && (e->key() == Qt::Key_Left || e->key() == Qt::Key_Right)) {
        const auto by = static_cast<int64_t>(m_snap ? m_arrange.frame(1) : kRate / 100.0);
        Clip n = *c;
        n.start = std::max<int64_t>(0, n.start + (e->key() == Qt::Key_Left ? -by : by));
        const Clip was = *c;
        const std::vector<Curve> curves = curvesOf(track);
        m_arrange.remember();
        m_arrange.setClip(track, n);
        if (m_follow) m_arrange.moveCurves(track, curves, was.start, was.end(), n.start - was.start);
        emit edited();
    } else if (e->key() == Qt::Key_Plus) zoom(1.25);
    else if (e->key() == Qt::Key_Minus) zoom(.8);
    else QAbstractScrollArea::keyPressEvent(e);
}

void TimelineView::splitSelected() {
    m_arrange.remember();
    const int64_t at = m_arrange.position();
    int track = 0;
    if (m_clip && clip(m_clip, &track)) m_arrange.splitClip(track, m_clip, at);
    else {   // nothing selected: every clip under the playhead
        std::vector<std::pair<int, int>> all;
        for (const Track& t : m_arrange.tracks()) for (const Clip& c : t.clips) all.push_back({t.id, c.id});
        for (const auto& [t, c] : all) m_arrange.splitClip(t, c, at);
    }
    emit edited();
}
void TimelineView::duplicateSelected() {
    int track = 0;
    if (!m_clip || !clip(m_clip, &track)) return;
    const Clip was = *clip(m_clip);
    const std::vector<Curve> curves = curvesOf(track);
    m_arrange.remember();
    m_clip = m_arrange.duplicateClip(track, m_clip);
    if (m_follow) m_arrange.moveCurves(track, curves, was.start, was.end(), was.length, true);
    emit edited();
}
void TimelineView::removeSelected() {
    int track = 0;
    if (!m_clip || !clip(m_clip, &track)) return;
    m_arrange.remember();
    m_arrange.removeClip(track, m_clip);
    m_clip = 0;
    emit edited();
}
void TimelineView::setGain(double db) {
    int track = 0;
    const Clip* c = clip(m_clip, &track);
    if (!c) return;
    Clip n = *c;
    n.gainDb = static_cast<float>(db);
    m_arrange.remember();
    m_arrange.setClip(track, n);
    emit edited();
}

void TimelineView::dragEnterEvent(QDragEnterEvent* e) { if (e->mimeData()->hasFormat(QLatin1String(kTakeMime))) e->acceptProposedAction(); else e->ignore(); }
void TimelineView::dragMoveEvent(QDragMoveEvent* e) { if (e->mimeData()->hasFormat(QLatin1String(kTakeMime))) e->acceptProposedAction(); else e->ignore(); }
void TimelineView::dropEvent(QDropEvent* e) {
    if (!e->mimeData()->hasFormat(QLatin1String(kTakeMime))) return e->ignore();
    int lane = laneAt(e->position().y());
    if (lane >= 0 && m_arrange.tracks()[static_cast<size_t>(lane)].source == Source::Group) lane = -1;
    e->acceptProposedAction();
    emit takeDropped(QString::fromUtf8(e->mimeData()->data(QLatin1String(kTakeMime))), lane < 0 ? 0 : m_arrange.tracks()[static_cast<size_t>(lane)].id,
                     snapped(frame(std::max<double>(kHead, e->position().x())), e->modifiers() & Qt::AltModifier));
}
