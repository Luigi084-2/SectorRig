// SPDX-License-Identifier: GPL-3.0-or-later
#include "AlbumView.h"

#include <QBrush>
#include <QColor>
#include <QFont>
#include <QFontMetrics>
#include <QMouseEvent>
#include <QPainter>
#include <QPen>
#include <QPointF>
#include <QRectF>
#include <QString>
#include <algorithm>
#include <cmath>

#include "rig/Dsp.h"

using rt::arrange::Song;
using rt::arrange::Wave;

AlbumView::AlbumView(const rt::arrange::Album& a, QWidget* parent) : QWidget(parent), m_album(a) {
    setMinimumHeight(88);
    setCursor(Qt::PointingHandCursor);
}

double AlbumView::xOf(int64_t f) const { return 6 + (width() - 12.0) * static_cast<double>(f) / static_cast<double>(std::max<int64_t>(1, m_album.length())); }
int64_t AlbumView::frameAt(double x) const { return static_cast<int64_t>(std::clamp((x - 6) / std::max(1.0, width() - 12.0), 0.0, 1.0) * static_cast<double>(m_album.length())); }

void AlbumView::setPosition(int64_t f) {
    if (static_cast<int>(xOf(f)) != static_cast<int>(xOf(m_at))) update();
    m_at = f;
}

void AlbumView::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.fillRect(rect(), QColor(0x14, 0x17, 0x1c));
    const double H = height(), top = 20, mid = top + (H - top - 6) / 2, half = (H - top - 6) / 2;
    if (m_album.songs().empty()) {
        p.setPen(QColor(0x8d, 0x95, 0xa3));
        p.drawText(rect().adjusted(12, 4, -12, -4), Qt::AlignCenter | Qt::TextWordWrap, tr("The album is empty. Put the mix of a project in it, or add finished songs."));
        return;
    }
    QFont f = font();
    f.setPixelSize(11);
    p.setFont(f);
    const float ceiling = rt::rig::dbToGain(static_cast<float>(m_album.ceiling()));
    for (int i = 0; i < static_cast<int>(m_album.songs().size()); ++i) {
        const Song& s = m_album.songs()[static_cast<size_t>(i)];
        const double a = xOf(m_album.start(i)), b = std::max(a + 1, xOf(m_album.end(i)));
        const bool on = s.id == m_selected;
        const QColor ink = on ? QColor(0xff, 0x9a, 0x2e) : i % 2 ? QColor(0x5a, 0xa9, 0xc9) : QColor(0x4d, 0x86, 0xc4);
        p.fillRect(QRectF(a, 2, b - a, H - 4), QColor(ink.red(), ink.green(), ink.blue(), on ? 46 : 26));
        // As heard: with its gain, held at the ceiling. The chain itself is not drawn.
        const float g = rt::rig::dbToGain(static_cast<float>(rt::arrange::Album::kInto - s.lufs + m_album.gain(i)));
        const auto& peaks = s.wave->peaks;
        QColor wave = ink;
        wave.setAlpha(s.measured ? 220 : 110);
        p.setPen(QPen(wave, 1));
        for (int x = static_cast<int>(std::ceil(a)); x < b; ++x) {
            const auto from = static_cast<size_t>(std::max(0.0, (x - a) / (b - a) * static_cast<double>(peaks.size()))), to = std::min(peaks.size(), static_cast<size_t>((x + 1 - a) / (b - a) * static_cast<double>(peaks.size())) + 1);
            float v = 0;
            for (size_t k = from; k < to; ++k) v = std::max(v, peaks[k]);
            const double h = std::max(.5, half * static_cast<double>(std::min(ceiling, v * g)));
            p.drawLine(QPointF(x + .5, mid - h), QPointF(x + .5, mid + h));
        }
        p.setPen(on ? QColor(0xff, 0xc4, 0x88) : QColor(0xc6, 0xcc, 0xd6));
        const QString name = QStringLiteral("%1  %2").arg(i + 1).arg(QString::fromStdString(s.title));
        p.drawText(QPointF(a + 4, 15), p.fontMetrics().elidedText(b - a > 60 ? name : QString::number(i + 1), Qt::ElideRight, std::max(8, static_cast<int>(b - a) - 6)));
    }
    p.setPen(QPen(Qt::white, 1.4));
    p.drawLine(QPointF(xOf(std::min(m_at, m_album.length())), 0), QPointF(xOf(std::min(m_at, m_album.length())), H));
}

void AlbumView::mousePressEvent(QMouseEvent* e) {
    if (e->button() != Qt::LeftButton || m_album.songs().empty()) return;
    const int64_t f = frameAt(e->position().x());
    emit songClicked(m_album.songs()[static_cast<size_t>(m_album.at(f))].id);
    emit seekWanted(f);
}
void AlbumView::mouseMoveEvent(QMouseEvent* e) { if ((e->buttons() & Qt::LeftButton) && !m_album.songs().empty()) emit seekWanted(frameAt(e->position().x())); }
