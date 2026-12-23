// SPDX-License-Identifier: GPL-3.0-or-later
#include "TimelineView.h"

#include <QContextMenuEvent>
#include <QFileInfo>
#include <QMenu>
#include <QPainter>
#include <QPainterPath>
#include <QScrollBar>
#include <cmath>

using namespace rt::arrange;

namespace { constexpr int kHead = 150, kRuler = 30, kLane = 72; }

QColor sourceColor(Source s) {
    switch (s) {
    case Source::Guitar: return QColor(0xff, 0x8a, 0x1f);
    case Source::Bass: return QColor(0x3d, 0x8b, 0xff);
    case Source::Voice: return QColor(0xf0, 0x4f, 0x8b);
    case Source::Keys: return QColor(0x22, 0xc3, 0x8e);
    default: return QColor(0x9a, 0xa4, 0xb2);
    }
}

TimelineView::TimelineView(Arrange& a, QWidget* parent) : QAbstractScrollArea(parent), m_arrange(a) {
    setAccessibleName(tr("Tracks"));
    setFocusPolicy(Qt::StrongFocus);
    viewport()->setMouseTracking(true);
    setMinimumHeight(kRuler + kLane + 20);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOn);
}

double TimelineView::x(int64_t f) const { return kHead + static_cast<double>(f) * m_scale - horizontalScrollBar()->value(); }
int64_t TimelineView::frame(double px) const { return std::max<int64_t>(0, std::llround((px - kHead + horizontalScrollBar()->value()) / m_scale)); }
double TimelineView::laneTop(int i) const { return kRuler + i * kLane - verticalScrollBar()->value(); }
int TimelineView::laneAt(double y) const {
    if (y < kRuler) return -1;
    const int i = static_cast<int>((y - kRuler + verticalScrollBar()->value()) / kLane);
    return i < static_cast<int>(m_arrange.tracks().size()) ? i : -1;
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
    verticalScrollBar()->setRange(0, std::max(0, static_cast<int>(m_arrange.tracks().size()) * kLane + 8 - h));
    verticalScrollBar()->setPageStep(h);
    verticalScrollBar()->setSingleStep(kLane / 2);
}

void TimelineView::refresh() {
    if (!clip(m_clip)) m_clip = 0;
    layoutBars();
    viewport()->update();
}
void TimelineView::resizeEvent(QResizeEvent*) { layoutBars(); }

void TimelineView::showPlayhead() {
    const double now = x(m_arrange.position());
    if (now == m_headX) return;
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
    if (p.x() < kHead) {
        h.part = Head;
        if (p.y() > top + 38 && p.y() < top + 62) { if (p.x() > 14 && p.x() < 42) h.part = Mute; else if (p.x() > 46 && p.x() < 74) h.part = Solo; }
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
    if (m_cycleTo > m_cycleFrom) p.fillRect(QRectF(x(m_cycleFrom), 0, x(m_cycleTo) - x(m_cycleFrom), H), QColor(0xff, 0xb0, 0x3a, 26));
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
    if (m_cycleTo > m_cycleFrom) p.fillRect(QRectF(x(m_cycleFrom), kRuler - 6, x(m_cycleTo) - x(m_cycleFrom), 5), QColor(0xff, 0xb0, 0x3a));
    p.setClipRect(0, kRuler, W, H - kRuler);
    for (int i = 0; i < static_cast<int>(tracks.size()); ++i) {
        const Track& t = tracks[static_cast<size_t>(i)];
        const double top = laneTop(i);
        if (top > H || top + kLane < kRuler) continue;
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
                           p.fontMetrics().elidedText(QFileInfo(QString::fromStdString(k.wave->path)).completeBaseName(), Qt::ElideRight, static_cast<int>(r.width()) - 28));
            }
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
        p.drawText(QRectF(14, top + 8, kHead - 22, 20), Qt::AlignVCenter | Qt::AlignLeft, p.fontMetrics().elidedText(QString::fromStdString(t.name), Qt::ElideRight, kHead - 24));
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
    } else if (h.part == Ruler) m_arrange.seek(snapped(frame(e->position().x()), e->modifiers() & Qt::AltModifier));
    else if (h.part == Nothing && e->position().x() >= kHead) m_arrange.seek(snapped(frame(e->position().x()), e->modifiers() & Qt::AltModifier));
    else if (const Clip* c = clip(h.clip)) m_before = *c;
}

void TimelineView::mouseMoveEvent(QMouseEvent* e) {
    const QPointF p = e->position();
    if (!(e->buttons() & Qt::LeftButton)) {
        const Part part = hit(p).part;
        viewport()->setCursor(part == Left || part == Right ? Qt::SizeHorCursor : part == FadeIn || part == FadeOut ? Qt::PointingHandCursor
                              : part == Body ? Qt::OpenHandCursor : part == Mute || part == Solo ? Qt::PointingHandCursor : Qt::ArrowCursor);
        return;
    }
    if (m_drag.part == Nothing || m_drag.part == Head || (!m_moved && (p - m_from).manhattanLength() < 5)) return;
    const bool free = e->modifiers() & Qt::AltModifier;
    if (m_drag.part == Ruler) {
        const int64_t a = snapped(frame(m_from.x()), free), b = snapped(frame(p.x()), free);
        m_cycleFrom = std::min(a, b);
        m_cycleTo = std::max(a, b);
        m_moved = true;
        emit cycleChanged();
        viewport()->update();
        return;
    }
    if (!m_moved) { m_arrange.remember(); m_moved = true; }
    int track = 0;
    if (!clip(m_drag.clip, &track)) return;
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
    layoutBars();
    viewport()->update();
}

void TimelineView::mouseReleaseEvent(QMouseEvent*) {
    if (m_drag.part == Ruler && !m_moved && m_cycleTo > m_cycleFrom && (m_arrange.position() < m_cycleFrom || m_arrange.position() > m_cycleTo)) {
        m_cycleFrom = m_cycleTo = 0;   // a click outside: no part to repeat any more
        emit cycleChanged();
    } else if (m_moved && m_drag.part != Ruler) emit edited();
    m_drag = Hit();
    viewport()->update();
}

void TimelineView::mouseDoubleClickEvent(QMouseEvent* e) {
    const Hit h = hit(e->position());
    if (h.part == Head) emit renameWanted(h.track);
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
        m.addAction(tr("Correct the pitch..."), this, [this, t = h.track, k = h.clip] { emit pitchWanted(t, k); });
        m.addAction(tr("Remove the clip"), this, &TimelineView::removeSelected);
        m.addSeparator();
    }
    const int t = h.track;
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
        m_arrange.remember();
        m_arrange.setClip(track, n);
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
    m_arrange.remember();
    m_clip = m_arrange.duplicateClip(track, m_clip);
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
