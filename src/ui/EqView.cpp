// SPDX-License-Identifier: GPL-3.0-or-later
#include "EqView.h"

#include <QColor>
#include <QFont>
#include <QMouseEvent>
#include <QPaintEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QPointF>
#include <QRectF>
#include <QString>
#include <QWheelEvent>
#include <QWidget>
#include <algorithm>
#include <cmath>
#include <complex>

#include "MixHand.h"
#include "RigView.h"
#include "rig/Eq.h"

using namespace rt::arrange;
using K = rt::rig::EqKnobs;

const EqView::Handle EqView::kHandles[7] = {{K::LowCut, -1, -1}, {K::LowFreq, K::LowGain, -1}, {K::Freq1, K::Gain1, K::Q1}, {K::Freq2, K::Gain2, K::Q2},
                                            {K::Freq3, K::Gain3, K::Q3}, {K::HighFreq, K::HighGain, -1}, {K::HighCut, -1, -1}};
static const QColor kColors[7] = {QColor(0xb4, 0xba, 0xc4), QColor(0xff, 0x8a, 0x1f), QColor(0xff, 0xd1, 0x4d), QColor(0x5d, 0xd6, 0x7c),
                                  QColor(0x3d, 0xb8, 0xff), QColor(0xc0, 0x7c, 0xff), QColor(0xb4, 0xba, 0xc4)};

EqView::EqView(Arrange& a, MixHand* hand, int track, int fx, QWidget* parent) : QWidget(parent), m_arrange(a), m_hand(hand), m_track(track), m_fx(fx), m_sound(96, -120.0f) {
    for (const Track& t : a.tracks()) if (t.id == track) m_strip = t.strip;
    setMouseTracking(true);
    setMinimumHeight(200);
    setAccessibleName(tr("Curve of the equalizer"));
    setToolTip(tr("Drag a point: frequency and level. Wheel: its width. Double click: back to 0 dB."));
}
EqView::~EqView() { if (m_strip) m_strip->watched.store(false); }

std::vector<float> EqView::knobs() const {
    std::vector<float> k(K::Count);
    for (int i = 0; i < K::Count; ++i) k[static_cast<size_t>(i)] = m_arrange.knob(m_track, m_fx, i);
    if (k[K::LowFreq] <= 0) k.clear();            // the effect is gone
    return k;
}
double EqView::xOf(double hz) const { return std::log(hz / 20) / std::log(1000.0) * width(); }
double EqView::hzOf(double x) const { return 20 * std::pow(1000.0, std::clamp(x / width(), 0.0, 1.0)); }
double EqView::yOf(double db) const { return height() / 2.0 - db * (height() / 2.0 - 12) / 20; }
double EqView::dbOf(double y) const { return (height() / 2.0 - y) * 20 / (height() / 2.0 - 12); }
QPointF EqView::place(int h, const std::vector<float>& k) const {
    const Handle& d = kHandles[h];
    return {std::clamp(xOf(k[static_cast<size_t>(d.freq)]), 8.0, width() - 8.0), d.gain < 0 ? yOf(0) : yOf(k[static_cast<size_t>(d.gain)])};
}
int EqView::at(QPointF p) const {
    const auto k = knobs();
    if (k.empty()) return -1;
    int best = -1;
    double close = 16;
    for (const int h : {2, 3, 4, 1, 5, 0, 6}) { const QPointF q = place(h, k) - p; const double d = std::hypot(q.x(), q.y()); if (d < close) { close = d; best = h; } }
    return best;
}

void EqView::tick() {
    if (!m_strip || !isVisible()) return;
    m_strip->watched.store(true);
    constexpr unsigned N = Strip::kScope;
    std::vector<std::complex<float>> a(N);
    const unsigned end = m_strip->scopeAt.load(std::memory_order_acquire);
    for (unsigned i = 0; i < N; ++i) a[i] = m_strip->scope[(end + i) % N].load(std::memory_order_relaxed) * (.5f - .5f * std::cos(6.2831853f * static_cast<float>(i) / N));
    for (unsigned i = 1, j = 0; i < N; ++i) { unsigned bit = N >> 1; for (; j & bit; bit >>= 1) j ^= bit; j ^= bit; if (i < j) std::swap(a[i], a[j]); }
    for (unsigned len = 2; len <= N; len <<= 1) {
        const std::complex<float> w = std::polar(1.0f, -6.2831853f / static_cast<float>(len));
        for (unsigned i = 0; i < N; i += len) {
            std::complex<float> t(1, 0);
            for (unsigned k = 0; k < len / 2; ++k, t *= w) { const auto u = a[i + k], v = a[i + k + len / 2] * t; a[i + k] = u + v; a[i + k + len / 2] = u - v; }
        }
    }
    const bool playing = m_arrange.playing();
    for (size_t b = 0; b < m_sound.size(); ++b) {
        const double lo = 20 * std::pow(1000.0, static_cast<double>(b) / static_cast<double>(m_sound.size())), hi = 20 * std::pow(1000.0, static_cast<double>(b + 1) / static_cast<double>(m_sound.size()));
        const auto i0 = static_cast<unsigned>(lo * N / kRate), i1 = std::max(i0 + 1, static_cast<unsigned>(hi * N / kRate));
        float p = 0;
        for (unsigned i = i0; i < i1 && i < N / 2; ++i) p = std::max(p, std::abs(a[i]) * 4 / N);
        const float db = playing ? 20 * std::log10(p + 1e-6f) : -120;
        m_sound[b] = std::max(db, m_sound[b] - 2.2f);    // falls slowly
    }
    update();
}

void EqView::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.fillRect(rect(), QColor(0x14, 0x17, 0x1c));
    const double W = width(), H = height();
    QFont f = font();
    f.setPixelSize(10);
    p.setFont(f);
    for (const int hz : {30, 50, 100, 200, 500, 1000, 2000, 5000, 10000}) {
        p.setPen(QColor(255, 255, 255, 22));
        p.drawLine(QPointF(xOf(hz), 0), QPointF(xOf(hz), H));
        p.setPen(QColor(0x8d, 0x95, 0xa3));
        p.drawText(QPointF(xOf(hz) + 3, H - 4), hz < 1000 ? QString::number(hz) : QStringLiteral("%1k").arg(hz / 1000));
    }
    for (const int db : {-12, -6, 0, 6, 12}) {
        p.setPen(QColor(255, 255, 255, db ? 18 : 60));
        p.drawLine(QPointF(0, yOf(db)), QPointF(W, yOf(db)));
        p.setPen(QColor(0x8d, 0x95, 0xa3));
        p.drawText(QPointF(3, yOf(db) - 2), (db > 0 ? QStringLiteral("+%1") : QStringLiteral("%1")).arg(db));
    }
    QPainterPath sound;                            // -84 dB at the bottom, 0 at the top
    sound.moveTo(0, H);
    for (size_t i = 0; i < m_sound.size(); ++i) sound.lineTo((static_cast<double>(i) + .5) * W / static_cast<double>(m_sound.size()), H - H * std::clamp((m_sound[i] + 84.0) / 84, 0.0, 1.0));
    sound.lineTo(W, H);
    p.fillPath(sound, QColor(0x5a, 0xa9, 0xc9, 60));
    const auto k = knobs();
    if (k.empty()) return;
    const auto average = [&](const std::vector<float>& a, bool curve, const QPen& pen) {
        QPainterPath path;
        for (size_t i = 0; i < a.size(); ++i) {    // a third of an octave each, on the scale of the sound; a little higher, to be seen
            const double hz = 20 * std::pow(2, (static_cast<double>(i) + .5) / 3);
            const QPointF q(xOf(hz), H - H * std::clamp((a[i] + 84 + 6 + (curve ? rt::rig::eqResponse(k.data(), hz, kRate) : 0)) / 84, 0.0, 1.0));
            if (i) path.lineTo(q); else path.moveTo(q);
        }
        p.setBrush(Qt::NoBrush);
        p.setPen(pen);
        p.drawPath(path);
    };
    if (!m_reference.empty()) average(m_reference, false, QPen(QColor(0xff, 0xd1, 0x4d, 220), 1.6, Qt::DashLine));
    if (!m_song.empty()) average(m_song, true, QPen(QColor(0x7f, 0xdc, 0xff, 230), 1.6));
    if (!m_song.empty()) {
        p.setPen(QColor(0x7f, 0xdc, 0xff));
        const QString mine = tr("This song"), other = tr("Reference disc");
        p.drawText(QPointF(30, 14), mine);
        p.setPen(QColor(0xff, 0xd1, 0x4d));
        if (!m_reference.empty()) p.drawText(QPointF(44 + p.fontMetrics().horizontalAdvance(mine), 14), other);
    }
    QPainterPath line;
    for (int x = 0; x <= width(); x += 2) {
        const double y = std::clamp(yOf(rt::rig::eqResponse(k.data(), hzOf(x), kRate)), -20.0, H + 20);
        if (x) line.lineTo(x, y); else line.moveTo(x, y);
    }
    QPainterPath fill = line;
    fill.lineTo(W, yOf(0));
    fill.lineTo(0, yOf(0));
    p.fillPath(fill, QColor(0xff, 0x9a, 0x2e, 36));
    p.setPen(QPen(QColor(0xff, 0x9a, 0x2e), 2));
    p.drawPath(line);
    for (int h = 0; h < 7; ++h) {
        const QPointF c = place(h, k);
        const bool on = h == m_drag || h == m_over, off = kHandles[h].gain < 0 && (h == 0 ? k[K::LowCut] <= K::kNoLowCut + .5f : k[K::HighCut] >= K::kNoHighCut - 50);
        QColor ink = kColors[h];
        if (off) ink.setAlpha(110);
        p.setPen(QPen(on ? Qt::white : QColor(0, 0, 0, 180), 1.4));
        p.setBrush(ink);
        if (kHandles[h].gain < 0) p.drawRoundedRect(QRectF(c.x() - 5, c.y() - 9, 10, 18), 3, 3);
        else p.drawEllipse(c, on ? 8 : 7, on ? 8 : 7);
    }
    if (const int h = m_drag >= 0 ? m_drag : m_over; h >= 0) {
        const auto& params = rt::rig::findSpec("studio.eq")->params;
        const auto text = [&](int i) { return RigView::valueText(params[static_cast<size_t>(i)], k[static_cast<size_t>(i)]); };
        QString t = text(kHandles[h].freq);
        if (kHandles[h].gain >= 0) t += QStringLiteral("   ") + text(kHandles[h].gain);
        if (kHandles[h].q >= 0) t += QStringLiteral("   Q ") + text(kHandles[h].q);
        p.setPen(Qt::white);
        p.drawText(QRectF(0, 4, W - 8, 14), Qt::AlignRight | Qt::AlignVCenter, t);
    }
}

void EqView::mousePressEvent(QMouseEvent* e) {
    if (e->button() != Qt::LeftButton || (m_drag = at(e->position())) < 0) return;
    m_hand->grab(m_track, m_fx, kHandles[m_drag].freq);
    if (kHandles[m_drag].gain >= 0) m_hand->grab(m_track, m_fx, kHandles[m_drag].gain);
    update();
}
void EqView::mouseMoveEvent(QMouseEvent* e) {
    if (m_drag < 0) {
        const int o = at(e->position());
        if (o != m_over) { m_over = o; setCursor(o < 0 ? Qt::ArrowCursor : Qt::SizeAllCursor); update(); }
        return;
    }
    const Handle& h = kHandles[m_drag];
    m_hand->move(m_track, m_fx, h.freq, hzOf(e->position().x()));
    if (h.gain >= 0) m_hand->move(m_track, m_fx, h.gain, std::fabs(dbOf(e->position().y())) < .4 ? 0 : dbOf(e->position().y()));
    update();
}
void EqView::mouseReleaseEvent(QMouseEvent*) {
    if (m_drag >= 0) m_hand->let();
    m_drag = -1;
    update();
}
void EqView::mouseDoubleClickEvent(QMouseEvent* e) {
    const int h = at(e->position());
    if (h < 0) return;
    if (m_drag >= 0) { m_hand->let(); m_drag = -1; }
    if (kHandles[h].gain >= 0) m_hand->move(m_track, m_fx, kHandles[h].gain, 0);
    else m_hand->move(m_track, m_fx, kHandles[h].freq, h == 0 ? K::kNoLowCut : K::kNoHighCut);
    update();
}
void EqView::wheelEvent(QWheelEvent* e) {
    const int h = m_drag >= 0 ? m_drag : at(e->position());
    e->accept();
    if (h < 0 || kHandles[h].q < 0) return;
    m_hand->move(m_track, m_fx, kHandles[h].q, m_arrange.knob(m_track, m_fx, kHandles[h].q) * std::pow(1.12, e->angleDelta().y() / 120.0));
    update();
}
