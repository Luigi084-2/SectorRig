// SPDX-License-Identifier: GPL-3.0-or-later
#include "VinylView.h"

#include <QColor>
#include <QFont>
#include <QFontMetrics>
#include <QMouseEvent>
#include <QPainter>
#include <QPen>
#include <QPoint>
#include <QPointF>
#include <QRectF>
#include <QString>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>

using rt::arrange::kRate;
using rt::arrange::VinylTrack;
using rt::arrange::Wave;

namespace {
constexpr int64_t kNearest = 2 * kRate;                    // seen at the least
constexpr int64_t kLeast = kRate;                          // a song, at the least
double heightOf(float v) { return std::max(0.0, 1 + 20 * std::log10(std::max(1e-4, static_cast<double>(v))) / 60); }      // in dB: the noise of the silences is seen
}

VinylView::VinylView(rt::audio::VinylStudio& s, QWidget* parent) : QWidget(parent), m_studio(s) {
    setMinimumHeight(120);
    setMouseTracking(true);
    setCursor(Qt::PointingHandCursor);
}

int64_t VinylView::length() const { const auto* s = m_studio.side(m_studio.current()); return s && s->wave ? s->wave->frames : 0; }
double VinylView::xOf(int64_t f) const { return 6 + (width() - 12.0) * static_cast<double>(f - m_from) / static_cast<double>(std::max<int64_t>(1, m_span)); }
int64_t VinylView::frameAt(double x) const { return m_from + static_cast<int64_t>(std::clamp((x - 6) / std::max(1.0, width() - 12.0), 0.0, 1.0) * static_cast<double>(m_span)); }

void VinylView::hold() {
    const int64_t n = length();
    if (m_side != m_studio.current() || m_span <= 0) { m_side = m_studio.current(); m_from = 0; m_span = n; }
    m_span = std::clamp(m_span, std::min(kNearest, n), n);
    m_from = std::clamp<int64_t>(m_from, 0, n - m_span);
}
void VinylView::whole() { m_from = 0; m_span = length(); update(); emit moved(); }
void VinylView::setFrom(int64_t f) { m_from = f; hold(); update(); }
void VinylView::setSelected(int t) { if (t != m_selected) { m_selected = t; update(); } }
void VinylView::setPosition(int64_t f) {
    hold();
    if (m_studio.playing() && m_drag.track < 0 && m_span < length() && m_at >= m_from && m_at <= m_from + m_span && f > m_from + m_span) { m_from = f; hold(); update(); emit moved(); }     // the page turns
    if (static_cast<int>(xOf(f)) != static_cast<int>(xOf(m_at))) update();
    m_at = f;
}

void VinylView::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.fillRect(rect(), QColor(0x14, 0x17, 0x1c));
    QFont small = font();
    small.setPixelSize(11);
    const double H = height(), top = 20, mid = top + (H - top - 6) / 2, half = (H - top - 6) / 2;
    const QColor grey(0x8d, 0x95, 0xa3);
    if (m_live) {                                          // coming in: the last minutes, or everything
        const double W = width() - 12.0;
        const auto n = m_live->size(), room = std::max<size_t>(n, 20 * 60);
        p.setPen(QPen(QColor(0xff, 0x5b, 0x4d), 1));
        for (int x = 0; x < static_cast<int>(W); ++x) {
            const auto a = static_cast<size_t>(x / W * static_cast<double>(room)), b = std::max(a + 1, static_cast<size_t>((x + 1) / W * static_cast<double>(room)));
            if (a >= n) break;
            float v = 0;
            for (size_t k = a; k < std::min(b, n); ++k) v = std::max(v, (*m_live)[k]);
            const double h = std::max(.5, half * heightOf(v));
            p.drawLine(QPointF(6 + x + .5, mid - h), QPointF(6 + x + .5, mid + h));
        }
        return;
    }
    const auto* s = m_studio.side(m_studio.current());
    if (!s || !s->wave) {
        p.setPen(grey);
        p.drawText(rect().adjusted(12, 4, -12, -4), Qt::AlignCenter | Qt::TextWordWrap,
                   !s ? tr("No side yet. Put the record on, press Record, then lower the needle. At the end of the side, the songs are found by themselves.") : s->lost ? tr("The recording of this side is not there any more: %1").arg(s->file) : tr("Reading the side..."));
        return;
    }
    hold();
    p.setFont(small);
    const Wave& w = s->clean && m_studio.hearClean() ? *s->clean : *s->wave;
    const std::vector<VinylTrack>& tracks = m_drag.track >= 0 ? m_moving : s->tracks;
    // The song of each column: outside of them, grey.
    const auto inkOf = [](size_t i, bool on) { return on ? QColor(0xff, 0x9a, 0x2e) : i % 2 ? QColor(0x5a, 0xa9, 0xc9) : QColor(0x4d, 0x86, 0xc4); };
    for (size_t i = 0; i < tracks.size(); ++i) {
        const double a = std::max(6.0, xOf(tracks[i].start)), b = std::min(width() - 6.0, xOf(tracks[i].end));
        if (b <= a) continue;
        const QColor ink = inkOf(i, static_cast<int>(i) == m_selected);
        p.fillRect(QRectF(a, 2, b - a, H - 4), QColor(ink.red(), ink.green(), ink.blue(), static_cast<int>(i) == m_selected ? 46 : 26));
    }
    size_t t = 0;
    for (int x = 6; x < width() - 6; ++x) {
        const int64_t f0 = frameAt(x), f1 = std::max(f0 + 1, frameAt(x + 1));
        float v = 0;
        if (f1 - f0 > Wave::kPeak) {
            for (int64_t g = f0 / Wave::kPeak; g <= (f1 - 1) / Wave::kPeak && g < static_cast<int64_t>(w.peaks.size()); ++g) v = std::max(v, w.peaks[static_cast<size_t>(g)]);
        } else for (int64_t f = f0; f < std::min(f1, w.frames); ++f) v = std::max({v, std::fabs(w.at(f, 0)), std::fabs(w.at(f, 1))});
        while (t < tracks.size() && tracks[t].end <= f0) ++t;
        const bool in = t < tracks.size() && tracks[t].start <= f0;
        p.setPen(QPen(in ? inkOf(t, static_cast<int>(t) == m_selected) : QColor(0x4a, 0x50, 0x5b), 1));
        const double h = std::max(.5, half * heightOf(v));
        p.drawLine(QPointF(x + .5, mid - h), QPointF(x + .5, mid + h));
    }
    for (size_t i = 0; i < tracks.size(); ++i) {
        const double a = xOf(tracks[i].start), b = xOf(tracks[i].end);
        const bool on = static_cast<int>(i) == m_selected;
        p.setPen(QPen(QColor(255, 255, 255, on ? 220 : 120), on ? 2 : 1));
        for (const double x : {a, b}) if (x >= 5 && x <= width() - 5) p.drawLine(QPointF(x, 2), QPointF(x, H - 2));
        const double l = std::max(a, 6.0), r = std::min(b, width() - 6.0);
        if (r - l < 10) continue;
        p.setPen(on ? QColor(0xff, 0xc4, 0x88) : QColor(0xc6, 0xcc, 0xd6));
        const QString name = QStringLiteral("%1  %2").arg(m_first + static_cast<int>(i)).arg(QString::fromStdString(tracks[i].title));
        p.drawText(QPointF(l + 4, 15), p.fontMetrics().elidedText(r - l > 60 ? name : QString::number(m_first + static_cast<int>(i)), Qt::ElideRight, std::max(8, static_cast<int>(r - l) - 6)));
    }
    if (const double x = xOf(m_at); x >= 5 && x <= width() - 5) {
        p.setPen(QPen(Qt::white, 1.4));
        p.drawLine(QPointF(x, 0), QPointF(x, H));
    }
}

VinylView::Edge VinylView::edgeAt(double x) const {
    const auto* s = m_studio.side(m_studio.current());
    Edge best;
    double near1 = 6;
    if (s && s->wave && !m_live) for (int i = 0; i < static_cast<int>(s->tracks.size()); ++i) for (const bool end : {false, true}) {
        const auto& t = s->tracks[static_cast<size_t>(i)];
        const double at = xOf(end ? t.end : t.start), d = std::fabs(at - x);
        // Two edges at one place: the one of the side the pointer is on.
        if (d < near1 || (d == near1 && !end && x > at)) { near1 = d; best = {i, end}; }
    }
    return best;
}

void VinylView::mousePressEvent(QMouseEvent* e) {
    const auto* s = m_studio.side(m_studio.current());
    if (e->button() != Qt::LeftButton || m_live || !s || !s->wave) return;
    m_drag = edgeAt(e->position().x());
    if (m_drag.track >= 0) { m_moving = s->tracks; emit trackClicked(m_drag.track); return; }
    const int64_t f = frameAt(e->position().x());
    for (int i = 0; i < static_cast<int>(s->tracks.size()); ++i) if (f >= s->tracks[static_cast<size_t>(i)].start && f < s->tracks[static_cast<size_t>(i)].end) emit trackClicked(i);
    m_seeking = true;
    emit seekWanted(f);
}
void VinylView::mouseMoveEvent(QMouseEvent* e) {
    if (m_drag.track >= 0) {
        const auto i = static_cast<size_t>(m_drag.track);
        auto& t = m_moving[i];
        const int64_t f = frameAt(e->position().x());
        const auto* s = m_studio.side(m_studio.current());
        if (!s || s->tracks.size() != m_moving.size()) { m_drag = {}; return update(); }      // found again meanwhile
        // Not over the song beside it; two songs that touch each other stay so.
        if (m_drag.end) {
            const bool joined = i + 1 < m_moving.size() && s->tracks[i].end == s->tracks[i + 1].start;
            const int64_t most = i + 1 >= m_moving.size() ? length() : joined ? m_moving[i + 1].end - kLeast : m_moving[i + 1].start;
            t.end = std::max(t.start + kLeast, std::min(f, most));
            if (joined) m_moving[i + 1].start = t.end;
        } else {
            const bool joined = i > 0 && s->tracks[i].start == s->tracks[i - 1].end;
            const int64_t least = i == 0 ? 0 : joined ? m_moving[i - 1].start + kLeast : m_moving[i - 1].end;
            t.start = std::min(t.end - kLeast, std::max(f, least));
            if (joined) m_moving[i - 1].end = t.start;
        }
        update();
        return;
    }
    if (m_seeking && (e->buttons() & Qt::LeftButton)) { emit seekWanted(frameAt(e->position().x())); return; }
    setCursor(edgeAt(e->position().x()).track >= 0 ? Qt::SplitHCursor : Qt::PointingHandCursor);
}
void VinylView::mouseReleaseEvent(QMouseEvent*) {
    m_seeking = false;
    if (m_drag.track < 0) return;
    const Edge d = m_drag;
    m_drag = {};
    const auto* s = m_studio.side(m_studio.current());
    if (static_cast<size_t>(d.track) >= m_moving.size()) return;
    const auto& t = m_moving[static_cast<size_t>(d.track)];
    if (!s || s->tracks.size() != m_moving.size()) return update();
    const auto& was = s->tracks[static_cast<size_t>(d.track)];
    if (t.start == was.start && t.end == was.end) return update();
    const int64_t at = d.end ? t.end : t.start;
    m_studio.setTracks(m_studio.current(), m_moving);
    emit edgeMoved(at);
}
void VinylView::mouseDoubleClickEvent(QMouseEvent*) { whole(); }

void VinylView::wheelEvent(QWheelEvent* e) {
    if (length() == 0 || m_live) return;
    const QPoint d = e->angleDelta();
    const double n = (std::abs(d.y()) > std::abs(d.x()) ? d.y() : d.x()) / 120.0;
    hold();
    if ((e->modifiers() & Qt::ShiftModifier) || std::abs(d.x()) > std::abs(d.y())) m_from -= static_cast<int64_t>(n * static_cast<double>(m_span) / 8);
    else {
        const int64_t f = frameAt(e->position().x());
        const double k = std::pow(.8, n), part = static_cast<double>(f - m_from) / static_cast<double>(std::max<int64_t>(1, m_span));
        m_span = std::clamp(static_cast<int64_t>(static_cast<double>(m_span) * k), std::min(kNearest, length()), length());
        m_from = f - static_cast<int64_t>(part * static_cast<double>(m_span));
    }
    hold();
    update();
    e->accept();
    emit moved();
}
