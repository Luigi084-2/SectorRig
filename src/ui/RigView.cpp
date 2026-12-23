// SPDX-License-Identifier: GPL-3.0-or-later
#include "RigView.h"

#include <QContextMenuEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QMenu>
#include <QPainter>
#include <QPainterPath>
#include <QSettings>
#include <QToolTip>
#include <cmath>
#include <functional>

#include "Dialogs.h"

using rt::rig::Kind;
using rt::rig::Param;
using rt::rig::Rig;
using rt::rig::Spec;

namespace {

constexpr double kCell = 58, kKnobRow = 66, kTop = 36, kJack = 9;

// The order in which boxes are usually wired.
int rank(Kind k) {
    switch (k) {
    case Kind::Dynamics: return 0;
    case Kind::Filter: return 1;
    case Kind::Drive: return 2;
    case Kind::Amp: return 3;
    case Kind::Cab: return 4;
    case Kind::Modulation: return 5;
    case Kind::Time: return 6;
    default: return 7;
    }
}

QString valueText(const Param& p, float v) {
    if (p.labels) return RigView::text(p.labels[std::clamp(static_cast<int>(std::lround(v - p.min)), 0, static_cast<int>(p.max - p.min))]);
    const QString unit = QString::fromLatin1(p.unit);
    const int digits = unit == QLatin1String("Hz") || unit.isEmpty() || unit == QLatin1String("dB") ? 1 : 0;
    return QString::number(v, 'f', digits) + (unit.isEmpty() ? QString() : QLatin1Char(' ') + unit);
}

// Knobs in Hz and ms turn on a logarithmic scale, as the ear hears them.
bool logarithmic(const Param& p) { return p.min > 0 && p.max / p.min > 20; }
double toTurn(const Param& p, double v) { return logarithmic(p) ? std::log(v / p.min) / std::log(p.max / p.min) : (v - p.min) / (p.max - p.min); }
double fromTurn(const Param& p, double t) { t = std::clamp(t, 0.0, 1.0); return logarithmic(p) ? p.min * std::pow(p.max / p.min, t) : p.min + t * (p.max - p.min); }

} // namespace

double RigView::toTurn(const Param& p, double v) { return ::toTurn(p, v); }
double RigView::fromTurn(const Param& p, double t) { return ::fromTurn(p, t); }
QString RigView::valueText(const Param& p, double v) { return ::valueText(p, static_cast<float>(v)); }

RigView::RigView(Rig& rig, QWidget* parent) : QWidget(parent), m_rig(rig) {
    setMouseTracking(true);
    setFocusPolicy(Qt::ClickFocus);
    setAccessibleName(tr("Amplifiers and pedals"));
    m_zoom = std::clamp(QSettings().value(QStringLiteral("rig/zoom"), 1.0).toDouble(), .5, 2.0);
    resizeToContent();
}

QSize RigView::sizeHint() const { return minimumSize(); }

void RigView::refresh() {
    if (!m_rig.nodes().count(m_selected)) m_selected = 0;
    m_drag = Hit();
    resizeToContent();
    update();
}

void RigView::resizeToContent() {
    QRectF all(0, 0, 300, 180);
    for (const auto& [id, n] : m_rig.nodes()) all |= box(n);
    setMinimumSize((QSizeF(all.right() + 40, all.bottom() + 30) * m_zoom).toSize());
}

int RigView::columns(const Node& n) const {
    if (!n.block) return 1;
    const int count = static_cast<int>(n.block->spec().params.size());
    if (n.block->spec().kind == Kind::Amp) return std::max(count, 5);
    return count > 4 ? 3 : 2;
}

QRectF RigView::box(const Node& n) const {
    if (!n.block) return {n.x, n.y, 74, 92};
    const Spec& s = n.block->spec();
    const int cols = columns(n), rows = (static_cast<int>(s.params.size()) + cols - 1) / cols;
    const double bottom = s.kind == Kind::Amp ? 16 : 44;
    return {n.x, n.y, cols * kCell + 24, kTop + rows * kKnobRow + bottom + (s.file ? 26 : 0)};
}

QPointF RigView::knob(const Node& n, int i) const {
    const int cols = columns(n);
    const QRectF b = box(n);
    const int count = static_cast<int>(n.block->spec().params.size()), row = i / cols, inRow = std::min(cols, count - row * cols);
    const double left = b.left() + (b.width() - inRow * kCell) / 2;
    return {left + (i % cols + .5) * kCell, b.top() + kTop + row * kKnobRow + 22};
}
QPointF RigView::footswitch(const Node& n) const {
    const QRectF b = box(n);
    return n.block->spec().kind == Kind::Amp ? QPointF(b.right() - 20, b.top() + 17) : QPointF(b.center().x(), b.bottom() - 24);
}
QRectF RigView::fileLabel(const Node& n) const {
    const QRectF b = box(n);
    return {b.left() + 12, b.bottom() - (n.block->spec().kind == Kind::Amp ? 34 : 64), b.width() - 24, 22};
}
QPointF RigView::jackIn(const Node& n, int port) const {
    const QRectF b = box(n);
    const int ports = n.block ? n.block->spec().inputs : 1;
    return {b.left(), b.top() + b.height() * (port + 1) / (ports + 1)};
}
QPointF RigView::jackOut(const Node& n) const { const QRectF b = box(n); return {b.right(), b.center().y()}; }

QPainterPath RigView::wire(QPointF a, QPointF b) const {
    QPainterPath p(a);
    const double reach = std::clamp(std::hypot(b.x() - a.x(), b.y() - a.y()) * .45, 24.0, 160.0), sag = std::min(26.0, reach * .3);
    p.cubicTo(a + QPointF(reach, sag), b + QPointF(-reach, sag), b);
    return p;
}

// A cable to the row under goes between the two rows, not over the knobs.
QPainterPath RigView::wire(const Cable& c) const {
    const Node &from = m_rig.nodes().at(c.from), &to = m_rig.nodes().at(c.to);
    const QPointF a = jackOut(from), b = jackIn(to, c.port);
    const double under = box(from).bottom(), over = box(to).top();
    if (b.x() > a.x() || over < under + 6) return wire(a, b);
    const double y = std::max((under + over) / 2, over - 24), r = 18;
    QPainterPath p(a);
    p.cubicTo(a + QPointF(r * 1.6, 0), QPointF(a.x() + r * 1.4, y), QPointF(a.x() - r, y));
    p.lineTo(b.x() + r, y);
    p.cubicTo(QPointF(b.x() - r * 1.4, y), b + QPointF(-r * 1.6, 0), b);
    return p;
}

RigView::Hit RigView::hit(QPointF p) const {
    const auto near = [p](QPointF c, double r) { return std::hypot(p.x() - c.x(), p.y() - c.y()) <= r; };
    Hit h;
    for (auto it = m_rig.nodes().rbegin(); it != m_rig.nodes().rend(); ++it) {
        const Node& n = it->second;
        h.node = n.id;
        if (n.id != Rig::kOutput && near(jackOut(n), 14)) { h.what = Hit::Out; return h; }
        for (int i = 0; n.id != Rig::kInput && i < (n.block ? n.block->spec().inputs : 1); ++i)
            if (near(jackIn(n, i), 14)) { h.what = Hit::In; h.index = i; return h; }
        if (!box(n).contains(p)) continue;
        if (n.block) {
            for (int i = 0; i < static_cast<int>(n.block->spec().params.size()); ++i)
                if (near(knob(n, i), 21)) { h.what = Hit::Knob; h.index = i; return h; }
            if (near(footswitch(n), 15)) { h.what = Hit::Switch; return h; }
            if (n.block->spec().file && fileLabel(n).contains(p)) { h.what = Hit::File; return h; }
        }
        h.what = Hit::Body;
        return h;
    }
    h.node = 0;
    QPainterPathStroker wide;
    wide.setWidth(14);
    for (const Cable& c : m_rig.cables())
        if (wide.createStroke(wire(c)).contains(p)) {
            h.what = Hit::Wire;
            h.cable = c;
            return h;
        }
    return h;
}

void RigView::drawNode(QPainter& p, const Node& n) const {
    const QRectF b = box(n);
    const bool off = n.block && n.block->bypass.load();
    QColor base = n.block ? QColor(QRgb(n.block->spec().color)) : QColor(0x3b, 0x43, 0x4d);
    if (off) base = QColor::fromHsvF(std::max(0.0f, static_cast<float>(base.hsvHueF())), base.hsvSaturationF() * .45f, base.valueF() * .62f);
    const QColor ink = base.lightnessF() > .55f ? QColor(0x16, 0x18, 0x1c) : QColor(0xf2, 0xf2, 0xee);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(0, 0, 0, 70));
    p.drawRoundedRect(b.translated(0, 4), 9, 9);
    QLinearGradient g(b.topLeft(), b.bottomLeft());
    g.setColorAt(0, base.lighter(114));
    g.setColorAt(1, base.darker(114));
    p.setBrush(g);
    p.setPen(QPen(n.id == m_selected ? QColor(0xff, 0xc1, 0x4d) : base.darker(170), n.id == m_selected ? 2.2 : 1.2));
    p.drawRoundedRect(b, 9, 9);
    QFont f = font();
    f.setPixelSize(13);
    f.setBold(true);
    p.setFont(f);
    p.setPen(ink);
    if (!n.block) {
        p.drawText(b.adjusted(4, 10, -4, 0), Qt::AlignHCenter | Qt::AlignTop, n.id == Rig::kInput ? tr("Input") : tr("Output"));
        p.setPen(QPen(ink, 2.4, Qt::SolidLine, Qt::RoundCap));
        const QPointF c = b.center() + QPointF(0, 12);
        for (int i = -2; i <= 2; ++i) p.drawLine(c + QPointF(i * 8, -12.0 / (1 + std::abs(i) * .8)), c + QPointF(i * 8, 12.0 / (1 + std::abs(i) * .8)));
    } else {
        const Spec& s = n.block->spec();
        const bool amp = s.kind == Kind::Amp;
        if (!amp && p.fontMetrics().horizontalAdvance(text(s.name)) > b.width() - 20) {
            f.setPixelSize(11);
            p.setFont(f);
        }
        p.drawText(QRectF(b.left() + 10, b.top() + 5, b.width() - (amp ? 48 : 20), 24), Qt::AlignVCenter | (amp ? Qt::AlignLeft : Qt::AlignHCenter),
                   p.fontMetrics().elidedText(text(s.name), Qt::ElideRight, static_cast<int>(b.width() - (amp ? 48 : 20))));
        if (s.kind == Kind::Cab) {   // the grille cloth
            const QRectF grille(b.left() + 8, b.top() + 30, b.width() - 16, b.height() - 76 - (s.file ? 26 : 0));
            p.setPen(QPen(QColor(0, 0, 0, 60), 1));
            for (double x = grille.left(); x < grille.right(); x += 5) p.drawLine(QPointF(x, grille.top()), QPointF(x, grille.bottom()));
        } else if (amp) {            // the control plate
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(0, 0, 0, 46));
            p.drawRoundedRect(QRectF(b.left() + 8, b.top() + 31, b.width() - 16, kKnobRow + 6), 5, 5);
        }
        f.setBold(false);
        f.setPixelSize(10);
        p.setFont(f);
        for (int i = 0; i < static_cast<int>(s.params.size()); ++i) {
            const Param& q = s.params[static_cast<size_t>(i)];
            const QPointF c = knob(n, i);
            const double turn = toTurn(q, n.block->value(static_cast<size_t>(i)));
            const QRectF ring(c.x() - 18, c.y() - 18, 36, 36);
            p.setBrush(Qt::NoBrush);
            p.setPen(QPen(QColor(ink.red(), ink.green(), ink.blue(), 60), 3, Qt::SolidLine, Qt::FlatCap));
            p.drawArc(ring, -45 * 16, 270 * 16);
            p.setPen(QPen(off ? ink : QColor(0xff, 0xb0, 0x3a), 3, Qt::SolidLine, Qt::FlatCap));
            const double zero = q.min < 0 && q.max > 0 ? toTurn(q, 0) : 0;
            p.drawArc(ring, static_cast<int>((225 - 270 * zero) * 16), static_cast<int>(-270 * (turn - zero) * 16));
            QRadialGradient k(c - QPointF(4, 5), 20);
            k.setColorAt(0, QColor(0x5a, 0x5e, 0x66));
            k.setColorAt(1, QColor(0x17, 0x19, 0x1d));
            p.setPen(QPen(QColor(0, 0, 0, 160), 1));
            p.setBrush(k);
            p.drawEllipse(c, 14, 14);
            const double a = (225 - 270 * turn) * 3.14159265 / 180;
            p.setPen(QPen(QColor(0xf6, 0xf6, 0xf0), 2.4, Qt::SolidLine, Qt::RoundCap));
            p.drawLine(c + QPointF(std::cos(a) * 5, -std::sin(a) * 5), c + QPointF(std::cos(a) * 12, -std::sin(a) * 12));
            p.setPen(ink);
            const bool turning = m_drag.what == Hit::Knob && m_drag.node == n.id && m_drag.index == i;
            const QString label = turning || q.labels ? valueText(q, n.block->value(static_cast<size_t>(i))) : text(q.name);
            const QFont usual = p.font();
            if (q.labels)      // a choice has to be read: smaller rather than cut
                for (QFont f = usual; f.pixelSize() > 7 && p.fontMetrics().horizontalAdvance(label) > kCell - 2;) { f.setPixelSize(f.pixelSize() - 1); p.setFont(f); }
            p.drawText(QRectF(c.x() - kCell / 2, c.y() + 19, kCell, 15), Qt::AlignCenter, p.fontMetrics().elidedText(label, Qt::ElideRight, static_cast<int>(kCell) - 2));
            p.setFont(usual);
        }
        if (s.file) {
            const QRectF r = fileLabel(n);
            p.setPen(QPen(QColor(ink.red(), ink.green(), ink.blue(), 110), 1, n.block->file().empty() ? Qt::DashLine : Qt::SolidLine));
            p.setBrush(QColor(0, 0, 0, 60));
            p.drawRoundedRect(r, 4, 4);
            p.setPen(QColor(0xf2, 0xf2, 0xee));
            f.setPixelSize(11);
            p.setFont(f);
            const QString name = n.block->file().empty() ? tr("Choose a file...") : QFileInfo(QString::fromStdString(n.block->file())).completeBaseName();
            p.drawText(r.adjusted(6, 0, -6, 0), Qt::AlignCenter, p.fontMetrics().elidedText(name, Qt::ElideMiddle, static_cast<int>(r.width()) - 12));
        }
        const QPointF c = footswitch(n);
        if (!amp) {
            p.setPen(QPen(QColor(0, 0, 0, 150), 1));
            QRadialGradient m(c - QPointF(3, 4), 14);
            m.setColorAt(0, QColor(0xf0, 0xf1, 0xf3));
            m.setColorAt(1, QColor(0x84, 0x8a, 0x92));
            p.setBrush(m);
            p.drawEllipse(c, 11, 11);
        }
        const QPointF led = amp ? c : c + QPointF(24, 0);
        p.setPen(QPen(QColor(0, 0, 0, 170), 1));
        p.setBrush(off ? QColor(0x4a, 0x1e, 0x1e) : QColor(0xff, 0x4a, 0x3c));
        p.drawEllipse(led, amp ? 6 : 4, amp ? 6 : 4);
    }
    const auto jack = [&](QPointF c) {
        p.setPen(QPen(QColor(0x9a, 0xa0, 0xa8), 3));
        p.setBrush(QColor(0x10, 0x11, 0x13));
        p.drawEllipse(c, kJack - 2, kJack - 2);
    };
    if (n.id != Rig::kOutput) jack(jackOut(n));
    for (int i = 0; n.id != Rig::kInput && i < (n.block ? n.block->spec().inputs : 1); ++i) {
        jack(jackIn(n, i));
        if (n.block && n.block->spec().inputs > 1) {
            p.setPen(ink);
            p.drawText(QRectF(jackIn(n, i) + QPointF(9, -8), QSizeF(14, 16)), Qt::AlignCenter, i ? QStringLiteral("B") : QStringLiteral("A"));
        }
    }
}

void RigView::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.fillRect(rect(), QColor(0x23, 0x26, 0x2b));
    p.scale(m_zoom, m_zoom);
    p.setPen(QPen(QColor(255, 255, 255, 14), 1.6));
    for (double y = 12; y < height() / m_zoom; y += 24)
        for (double x = 12; x < width() / m_zoom; x += 24) p.drawPoint(QPointF(x, y));
    static const QColor colors[] = {QColor(0xe8, 0x8a, 0x3c), QColor(0x4f, 0xb0, 0x9c), QColor(0xd8, 0x5b, 0x72), QColor(0x6d, 0x97, 0xe0), QColor(0xd9, 0xb8, 0x45)};
    const auto cable = [&](const QPainterPath& path, QColor c) {
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(QColor(0, 0, 0, 110), 7, Qt::SolidLine, Qt::RoundCap));
        p.drawPath(path.translated(0, 3));
        p.setPen(QPen(c.darker(150), 6, Qt::SolidLine, Qt::RoundCap));
        p.drawPath(path);
        p.setPen(QPen(c, 3.4, Qt::SolidLine, Qt::RoundCap));
        p.drawPath(path);
    };
    const auto plugs = [&](const QPainterPath& path) {
        for (const QPointF& e : {path.pointAtPercent(0), path.pointAtPercent(1)}) { p.setPen(QPen(QColor(0x20, 0x20, 0x22), 1)); p.setBrush(QColor(0xc9, 0xcd, 0xd2)); p.drawEllipse(e, 5, 5); }
    };
    for (const Cable& c : m_rig.cables()) cable(wire(c), colors[(c.from + c.port) % 5]);
    // The boxes stand on the cables: the knobs stay readable.
    for (const auto& [id, n] : m_rig.nodes()) drawNode(p, n);
    for (const Cable& c : m_rig.cables()) plugs(wire(c));
    if (m_drag.what == Hit::Out) cable(wire(jackOut(m_rig.nodes().at(m_drag.node)), m_mouse), QColor(0xff, 0xc1, 0x4d));
    if (m_drag.what == Hit::In) cable(wire(m_mouse, jackIn(m_rig.nodes().at(m_drag.node), m_drag.index)), QColor(0xff, 0xc1, 0x4d));
    if (!m_rig.reachesOutput()) {
        QFont f = font();
        f.setPixelSize(13);
        p.setFont(f);
        p.setPen(QColor(0xff, 0xc1, 0x4d));
        p.drawText(QPointF(14, height() / m_zoom - 12), tr("Nothing is heard: no cable goes from the input to the output."));
    }
}

void RigView::setKnob(const Hit& h, float value) {
    rt::rig::Block& b = *m_rig.nodes().at(h.node).block;
    if (b.spec().params[static_cast<size_t>(h.index)].labels) value = std::round(value);   // a choice
    b.setValue(static_cast<size_t>(h.index), value);
    update();
    emit changed();
}

void RigView::chooseFile(int node) {
    const rt::rig::Block& b = *m_rig.nodes().at(node).block;
    const bool cab = b.spec().kind == Kind::Cab;
    QSettings s;
    const QString key = cab ? QStringLiteral("rig/irFolder") : QStringLiteral("rig/namFolder");
    const QString path = QFileDialog::getOpenFileName(this, cab ? tr("Impulse response of a cabinet") : tr("NAM capture"), s.value(key).toString(),
                                                      cab ? tr("Impulse responses (*.wav)") : tr("NAM captures (*.nam)"));
    if (path.isEmpty()) return;
    s.setValue(key, QFileInfo(path).absolutePath());
    std::string error;
    if (!m_rig.loadFile(node, path.toStdString(), error))
        Dialogs::warning(this, tr("Choose a file"), tr("%1 cannot be used: %2").arg(QFileInfo(path).fileName(), QString::fromStdString(error)));
    update();
    emit changed();
}

void RigView::mousePressEvent(QMouseEvent* e) {
    if (e->button() != Qt::LeftButton) return;
    m_from = m_mouse = at(e->position());
    m_moved = false;
    m_drag = hit(m_from);
    m_selected = m_drag.node;
    if (m_drag.what == Hit::Knob) m_fromValue = static_cast<float>(toTurn(m_rig.nodes().at(m_drag.node).block->spec().params[static_cast<size_t>(m_drag.index)], m_rig.nodes().at(m_drag.node).block->value(static_cast<size_t>(m_drag.index))));
    else if (m_drag.what == Hit::Body) m_from -= box(m_rig.nodes().at(m_drag.node)).topLeft();
    else if (m_drag.what == Hit::Switch) {
        auto& off = m_rig.nodes().at(m_drag.node).block->bypass;
        off.store(!off.load());
        emit changed();
    } else if (m_drag.what == Hit::File) { const int node = m_drag.node; m_drag = Hit(); chooseFile(node); }
    else if (m_drag.what == Hit::In) {
        // A plug already there is pulled out, its other end stays in the hand.
        for (const Cable& c : m_rig.cables()) if (c.to == m_drag.node && c.port == m_drag.index) {
            const Cable taken = c;
            m_rig.disconnect(taken);
            m_drag = Hit{Hit::Out, taken.from, 0, {}};
            emit changed();
            break;
        }
    }
    update();
}

void RigView::mouseMoveEvent(QMouseEvent* e) {
    m_mouse = at(e->position());
    if (!(e->buttons() & Qt::LeftButton)) {
        const Hit h = hit(m_mouse);
        setCursor(h.what == Hit::Nothing ? Qt::ArrowCursor : h.what == Hit::Knob ? Qt::SizeVerCursor : h.what == Hit::Body ? Qt::OpenHandCursor : Qt::PointingHandCursor);
        return;
    }
    if (m_drag.what == Hit::Knob) {
        const double fine = e->modifiers() & Qt::ShiftModifier ? 900 : 180;
        const Param& q = m_rig.nodes().at(m_drag.node).block->spec().params[static_cast<size_t>(m_drag.index)];
        setKnob(m_drag, static_cast<float>(fromTurn(q, m_fromValue + (m_from.y() - m_mouse.y()) / fine)));
    } else if (m_drag.what == Hit::Body) {
        const QPointF to = m_mouse - m_from;
        m_rig.move(m_drag.node, static_cast<float>(std::max(12.0, to.x())), static_cast<float>(std::max(8.0, to.y())));
        m_moved = true;
        resizeToContent();
    }
    update();
}

void RigView::mouseReleaseEvent(QMouseEvent* e) {
    if (e->button() != Qt::LeftButton) return;
    const Hit from = m_drag;
    m_drag = Hit();
    const Hit to = hit(at(e->position()));
    if (from.what == Hit::Out && (to.what == Hit::In || to.what == Hit::Body)) m_rig.connect(from.node, to.node, to.what == Hit::In ? to.index : 0);
    else if (from.what == Hit::In && (to.what == Hit::Out || to.what == Hit::Body)) m_rig.connect(to.node, from.node, from.index);
    else if (from.what == Hit::Body && m_moved) {
        // A box with no cable dropped on one: put in the middle of it.
        bool wired = false;
        for (const Cable& c : m_rig.cables()) wired = wired || c.from == from.node || c.to == from.node;
        if (!wired && from.node > Rig::kOutput) {
            const QRectF b = box(m_rig.nodes().at(from.node));
            for (const Cable& c : m_rig.cables())
                if (wire(c).intersects(b)) { const Cable target = c; m_rig.insertOn(target, from.node); break; }
        }
    }
    if (from.what != Hit::Nothing) emit changed();
    update();
}

void RigView::mouseDoubleClickEvent(QMouseEvent* e) {
    const Hit h = hit(at(e->position()));
    if (h.what == Hit::Knob) setKnob(h, m_rig.nodes().at(h.node).block->spec().params[static_cast<size_t>(h.index)].def);
    else mousePressEvent(e);
}

void RigView::wheelEvent(QWheelEvent* e) {
    if (e->modifiers() & Qt::ControlModifier) {
        m_zoom = std::clamp(m_zoom * (e->angleDelta().y() > 0 ? 1.1 : 1 / 1.1), .5, 2.0);
        QSettings().setValue(QStringLiteral("rig/zoom"), m_zoom);
        resizeToContent();
        update();
        return e->accept();
    }
    const Hit h = hit(at(e->position()));
    if (h.what != Hit::Knob) return e->ignore();   // the scroll area
    const auto& block = *m_rig.nodes().at(h.node).block;
    const Param& q = block.spec().params[static_cast<size_t>(h.index)];
    if (q.labels) {
        setKnob(h, block.value(static_cast<size_t>(h.index)) + (e->angleDelta().y() > 0 ? 1.0f : -1.0f));
        return e->accept();
    }
    setKnob(h, static_cast<float>(fromTurn(q, toTurn(q, block.value(static_cast<size_t>(h.index))) + (e->angleDelta().y() > 0 ? .02 : -.02))));
    e->accept();
}

void RigView::contextMenuEvent(QContextMenuEvent* e) {
    const Hit h = hit(at(e->pos()));
    QMenu m(this);
    if (h.what == Hit::Wire) {
        if (m.exec({new QAction(tr("Unplug this cable"), &m)}, e->globalPos())) m_rig.disconnect(h.cable);
    } else if (h.node > Rig::kOutput) {
        const rt::rig::Block& b = *m_rig.nodes().at(h.node).block;
        QAction* out = m.addAction(tr("Take out (the cables are joined)"));
        QAction* del = m.addAction(tr("Remove with its cables"));
        QAction* reset = m.addAction(tr("Knobs as at first"));
        QMenu* other = m.addMenu(tr("Replace with"));
        for (const Spec& s : rt::rig::catalogue())
            if (s.kind == b.spec().kind && &s != &b.spec()) other->addAction(text(s.name))->setData(QString::fromLatin1(s.id));
        if (other->isEmpty()) other->setEnabled(false);
        QAction* a = m.exec(e->globalPos());
        if (!a) return;
        if (a == out) m_rig.removeAndJoin(h.node);
        else if (a == del) m_rig.remove(h.node);
        else if (a == reset) for (size_t i = 0; i < b.spec().params.size(); ++i) m_rig.nodes().at(h.node).block->setValue(i, b.spec().params[i].def);
        else m_rig.replace(h.node, a->data().toString().toStdString());
    } else return;
    refresh();
    emit changed();
}

void RigView::keyPressEvent(QKeyEvent* e) {
    if ((e->key() == Qt::Key_Delete || e->key() == Qt::Key_Backspace) && m_selected > Rig::kOutput) {
        m_rig.removeAndJoin(m_selected);
        refresh();
        emit changed();
    } else QWidget::keyPressEvent(e);
}

bool RigView::event(QEvent* e) {
    if (e->type() == QEvent::ToolTip) {
        auto* h = static_cast<QHelpEvent*>(e);
        const Hit w = hit(at(h->pos()));
        QString t;
        if (w.node > Rig::kOutput) {
            const rt::rig::Block& b = *m_rig.nodes().at(w.node).block;
            if (w.what == Hit::Knob) t = text(b.spec().params[static_cast<size_t>(w.index)].name) + QStringLiteral(": ") + valueText(b.spec().params[static_cast<size_t>(w.index)], b.value(static_cast<size_t>(w.index)));
            else t = text(b.spec().info);
        }
        if (t.isEmpty()) QToolTip::hideText(); else QToolTip::showText(h->globalPos(), t, this);
        return true;
    }
    return QWidget::event(e);
}

int RigView::addBlock(const QString& specId) {
    const Spec* s = rt::rig::findSpec(specId.toStdString());
    if (!s) return 0;
    const int id = m_rig.add(s->id, 0, 0);
    // The way of the sound, following the first cable each time: the block goes before the first one that usually
    // comes after it. A second amplifier or cabinet stays unplugged: where it goes is the player's choice.
    std::vector<Cable> way;
    bool same = false;
    for (int at = Rig::kInput; at != Rig::kOutput;) {
        const Cable* next = nullptr;
        for (const Cable& c : m_rig.cables()) if (c.from == at && (c.to == Rig::kOutput || !next)) next = &c;
        if (!next) { way.clear(); break; }
        way.push_back(*next);
        at = next->to;
        if (at != Rig::kOutput) same = same || (m_rig.nodes().at(at).block->spec().kind == s->kind && (s->kind == Kind::Amp || s->kind == Kind::Cab));
    }
    if (s->kind != Kind::Tool && !same)
        for (const Cable& c : way)
            if (c.to == Rig::kOutput || rank(m_rig.nodes().at(c.to).block->spec().kind) > rank(s->kind)) { const Cable target = c; m_rig.insertOn(target, id); break; }
    m_selected = id;
    return id;
}

void RigView::arrange(int width) {
    // Columns by distance to the output, so that amplifiers side by side line up; the boxes with no cable at the end.
    std::map<int, int> depth;
    const std::function<void(int, int)> walk = [&](int id, int d) {
        if (depth.count(id) && depth[id] >= d) return;
        depth[id] = d;
        for (const Cable& c : m_rig.cables()) if (c.to == id) walk(c.from, d + 1);
    };
    walk(Rig::kOutput, 0);
    int last = 0;
    for (const auto& [id, d] : depth) last = std::max(last, d);
    depth[Rig::kInput] = std::max(1, last);
    last = depth[Rig::kInput];
    for (auto& [id, d] : depth) d = last - d;
    std::map<int, std::vector<int>> cols;
    std::vector<int> loose;
    for (const auto& [id, n] : m_rig.nodes()) if (depth.count(id)) cols[depth[id]].push_back(id); else loose.push_back(id);
    constexpr double gap = 38;
    // Ways side by side stay on one line, smaller if need be; a single way continues on the next row.
    bool parallel = false;
    double total = 26;
    for (const auto& [d, ids] : cols) {
        double w = 0;
        for (int id : ids) w = std::max(w, box(m_rig.nodes().at(id)).width());
        total += w + gap;
        parallel = parallel || ids.size() > 1;
    }
    m_zoom = parallel ? std::clamp(width / (total + 24), .6, 1.0) : std::clamp(QSettings().value(QStringLiteral("rig/zoom"), 1.0).toDouble(), .5, 2.0);
    width = parallel ? 100000 : static_cast<int>(width / m_zoom);
    int next = last;
    for (int id : loose) cols[++next].push_back(id);
    double x = 26, y = 18, rowHeight = 0;
    std::vector<std::pair<int, QPointF>> row;   // put in the middle of its height once complete
    const auto flush = [&] {
        std::map<double, double> heights;
        for (const auto& [id, pos] : row) heights[pos.x()] += box(m_rig.nodes().at(id)).height() + 20;
        for (const auto& [id, pos] : row) m_rig.move(id, static_cast<float>(pos.x()), static_cast<float>(pos.y() + (rowHeight - heights[pos.x()]) / 2));
        row.clear();
    };
    for (const auto& [d, ids] : cols) {
        double w = 0, h = 0;
        for (int id : ids) { const QRectF b = box(m_rig.nodes().at(id)); w = std::max(w, b.width()); h += b.height() + 20; }
        if (x > 26 && x + w + 44 > width) { flush(); x = 26; y += rowHeight + 34; rowHeight = 0; }
        rowHeight = std::max(rowHeight, h);
        double at = y;
        for (int id : ids) { row.push_back({id, {x, at}}); at += box(m_rig.nodes().at(id)).height() + 20; }
        x += w + gap;
    }
    flush();
    refresh();
}

// The texts of the rig (src/rig, which knows nothing of Qt), marked here for the translations.
QString RigView::text(const char* english) {
    [[maybe_unused]] static const char* const all[] = {
        QT_TR_NOOP("Three-band compressor"), QT_TR_NOOP("The low, the middle and the high, each with its compressor"), QT_TR_NOOP("Low split"), QT_TR_NOOP("High split"), QT_TR_NOOP("Low thr."), QT_TR_NOOP("Low ratio"), QT_TR_NOOP("Low gain"), QT_TR_NOOP("Mid thr."), QT_TR_NOOP("Mid ratio"), QT_TR_NOOP("Mid gain"), QT_TR_NOOP("High thr."), QT_TR_NOOP("High ratio"), QT_TR_NOOP("High gain"), QT_TR_NOOP("Stereo width"), QT_TR_NOOP("Wider or narrower, the bass kept in the middle"), QT_TR_NOOP("Mono under"),
        QT_TR_NOOP("Precise EQ"), QT_TR_NOOP("Cuts, shelves and three bells, set on the curve"), QT_TR_NOOP("Low"), QT_TR_NOOP("High"), QT_TR_NOOP("Low freq"), QT_TR_NOOP("Freq 1"), QT_TR_NOOP("Gain 1"), QT_TR_NOOP("Q 1"), QT_TR_NOOP("Freq 2"), QT_TR_NOOP("Gain 2"), QT_TR_NOOP("Q 2"), QT_TR_NOOP("Freq 3"), QT_TR_NOOP("Gain 3"), QT_TR_NOOP("Q 3"), QT_TR_NOOP("High freq"),
        QT_TR_NOOP("Amount"), QT_TR_NOOP("Autotune: from discreet help to the robot voice"), QT_TR_NOOP("Chromatic"), QT_TR_NOOP("Harm. minor"), QT_TR_NOOP("High voice"), QT_TR_NOOP("Key"), QT_TR_NOOP("Low voice"), QT_TR_NOOP("Major"), QT_TR_NOOP("Medium voice"), QT_TR_NOOP("Minor"), QT_TR_NOOP("Pent. major"), QT_TR_NOOP("Pent. minor"), QT_TR_NOOP("Pitch correction"), QT_TR_NOOP("Scale"), QT_TR_NOOP("Speed"), QT_TR_NOOP("Timbre"), QT_TR_NOOP("Transpose"), QT_TR_NOOP("Voice"), 
        QT_TR_NOOP("1.6 kHz"), QT_TR_NOOP("100 Hz"), QT_TR_NOOP("1x12 bass combo"), QT_TR_NOOP("200 Hz"), 
        QT_TR_NOOP("2x10 bass"), QT_TR_NOOP("3.2 kHz"), QT_TR_NOOP("400 Hz"), QT_TR_NOOP("6.4 kHz"), 
        QT_TR_NOOP("800 Hz"), QT_TR_NOOP("Air"), QT_TR_NOOP("As if sung twice, one on each side"), QT_TR_NOOP("Bass UK 200 W"), 
        QT_TR_NOOP("Bass combo 60s 30 W"), QT_TR_NOOP("Bass drive"), QT_TR_NOOP("Bass high gain 400 W"), QT_TR_NOOP("Bass preamp"), 
        QT_TR_NOOP("Blend"), QT_TR_NOOP("Body"), QT_TR_NOOP("British head: mids that cut, saturates like a guitar"), QT_TR_NOOP("Clean mic preamp"), 
        QT_TR_NOOP("Compact and warm"), QT_TR_NOOP("Console preamp"), QT_TR_NOOP("De-esser"), QT_TR_NOOP("Dense and bright, made for the voice"), 
        QT_TR_NOOP("Detune"), QT_TR_NOOP("Doubler"), QT_TR_NOOP("Four bands and punch, straight into the desk"), QT_TR_NOOP("Frequency"), 
        QT_TR_NOOP("Grinding and saturated, for the pick"), QT_TR_NOOP("Grit"), QT_TR_NOOP("High cut"), QT_TR_NOOP("High mids"), 
        QT_TR_NOOP("Keep under"), QT_TR_NOOP("Low cut"), QT_TR_NOOP("Low mid freq"), QT_TR_NOOP("Low mids"), 
        QT_TR_NOOP("Plate reverb"), QT_TR_NOOP("Punch"), QT_TR_NOOP("Quick, forward mids"), QT_TR_NOOP("Radio"), 
        QT_TR_NOOP("Range"), QT_TR_NOOP("Saturates the top, keeps the low end"), QT_TR_NOOP("Softens the S sounds"), QT_TR_NOOP("Telephone, megaphone, old wireless"), 
        QT_TR_NOOP("The studio combo of the 1960s: warm, short, fits in any mix"), QT_TR_NOOP("The transformers of an old mixing desk: dense and forward"), QT_TR_NOOP("The voice as it is"), QT_TR_NOOP("Tube mic preamp"), 
        QT_TR_NOOP("Warm and close, a little silk"), QT_TR_NOOP("Warmth"), QT_TR_NOOP("Width"), QT_TR_NOOP("Clean US 65"),
        QT_TR_NOOP("Two channels of American clean: scooped, sparkling, loads of headroom"),
        QT_TR_NOOP("Tweed 5 W"),
        QT_TR_NOOP("A tiny single-ended combo: breaks up early, warm and compressed"),
        QT_TR_NOOP("Tweed 4x10 45 W"),
        QT_TR_NOOP("The end of the 1950s: round, punchy, growls when pushed"),
        QT_TR_NOOP("Chime UK 30 W"),
        QT_TR_NOOP("British chime: bright, jangling, compresses softly"),
        QT_TR_NOOP("Crunch UK 68"),
        QT_TR_NOOP("British rock at full volume: open crunch that follows the picking"),
        QT_TR_NOOP("Lead UK 82"),
        QT_TR_NOOP("One more cascaded stage: the hard rock of the 1980s, biting mids"),
        QT_TR_NOOP("Rock UK 100 W"),
        QT_TR_NOOP("A hotter British head, thick low mids"),
        QT_TR_NOOP("Lead California 85"),
        QT_TR_NOOP("Tone stack before the gain: singing sustain, liquid leads"),
        QT_TR_NOOP("High gain US 92"),
        QT_TR_NOOP("Huge low end and saturated wall of sound"),
        QT_TR_NOOP("High gain US 91"),
        QT_TR_NOOP("Tight, aggressive, very saturated: metal rhythm"),
        QT_TR_NOOP("High gain DE 97"),
        QT_TR_NOOP("German precision: dry, tight, clear under heavy saturation"),
        QT_TR_NOOP("Boutique 50 W"),
        QT_TR_NOOP("Between clean and lead, very sensitive to the guitar's volume"),
        QT_TR_NOOP("Clean transistor 120 W"),
        QT_TR_NOOP("No tube at all: perfectly clean at any level"),
        QT_TR_NOOP("Bass tubes 300 W"),
        QT_TR_NOOP("The big bass head: round, deep, growls with gain"),
        QT_TR_NOOP("Bass modern 500 W"),
        QT_TR_NOOP("Clean, fast and tight, for slap and fingers"),
        QT_TR_NOOP("1x8 small combo"),
        QT_TR_NOOP("Boxy and mid-forward"),
        QT_TR_NOOP("1x12 open back"),
        QT_TR_NOOP("American combo, airy"),
        QT_TR_NOOP("2x12 open back"),
        QT_TR_NOOP("Wide and clear clean sounds"),
        QT_TR_NOOP("2x12 British chime"),
        QT_TR_NOOP("Bell-like upper mids"),
        QT_TR_NOOP("4x10 tweed"),
        QT_TR_NOOP("Fast, punchy, bright"),
        QT_TR_NOOP("4x12 vintage 25 W"),
        QT_TR_NOOP("The British stack: warm, rounded top"),
        QT_TR_NOOP("4x12 modern 60 W"),
        QT_TR_NOOP("Forward upper mids, made for high gain"),
        QT_TR_NOOP("4x12 oversized"),
        QT_TR_NOOP("Deep and scooped, heavy rhythm"),
        QT_TR_NOOP("1x15 bass"),
        QT_TR_NOOP("Old school, round bass"),
        QT_TR_NOOP("4x10 bass with tweeter"),
        QT_TR_NOOP("Tight and detailed bass"),
        QT_TR_NOOP("8x10 bass"),
        QT_TR_NOOP("The bass fridge: punch in the low mids"),
        QT_TR_NOOP("NAM capture"),
        QT_TR_NOOP("A real amplifier or pedal, captured with Neural Amp Modeler (.nam file)"),
        QT_TR_NOOP("Impulse response"),
        QT_TR_NOOP("A real cabinet, from its impulse response (.wav file)"),
        QT_TR_NOOP("Gain"),
        QT_TR_NOOP("Bass"),
        QT_TR_NOOP("Middle"),
        QT_TR_NOOP("Treble"),
        QT_TR_NOOP("Presence"),
        QT_TR_NOOP("Resonance"),
        QT_TR_NOOP("Master"),
        QT_TR_NOOP("Sag"),
        QT_TR_NOOP("Level"),
        QT_TR_NOOP("Input"),
        QT_TR_NOOP("Mic position"),
        QT_TR_NOOP("Distance"),
        QT_TR_NOOP("Room"),
        QT_TR_NOOP("Noise gate"),
        QT_TR_NOOP("Silence between the notes"),
        QT_TR_NOOP("Compressor"),
        QT_TR_NOOP("Evens out the playing, longer notes"),
        QT_TR_NOOP("Boost"),
        QT_TR_NOOP("Pushes the amplifier; tightens the bass on demand"),
        QT_TR_NOOP("Graphic EQ"),
        QT_TR_NOOP("Seven bands"),
        QT_TR_NOOP("Wah"),
        QT_TR_NOOP("By hand, automatic, or following the picking"),
        QT_TR_NOOP("Octaver"),
        QT_TR_NOOP("One and two octaves below, one note at a time"),
        QT_TR_NOOP("Chorus"),
        QT_TR_NOOP("Wide and shimmering"),
        QT_TR_NOOP("Flanger"),
        QT_TR_NOOP("The jet plane"),
        QT_TR_NOOP("Phaser"),
        QT_TR_NOOP("Six stages, slow or bubbling"),
        QT_TR_NOOP("Vibrato"),
        QT_TR_NOOP("The pitch wavers"),
        QT_TR_NOOP("Tremolo"),
        QT_TR_NOOP("The volume wavers, across both sides on demand"),
        QT_TR_NOOP("Digital delay"),
        QT_TR_NOOP("Clean echoes, ping-pong on demand"),
        QT_TR_NOOP("Tape echo"),
        QT_TR_NOOP("Echoes that darken, saturate and drift"),
        QT_TR_NOOP("Spring reverb"),
        QT_TR_NOOP("The springs of old combos"),
        QT_TR_NOOP("Reverb"),
        QT_TR_NOOP("From the small room to the cathedral"),
        QT_TR_NOOP("Mixer"),
        QT_TR_NOOP("Joins two paths: two amplifiers, a clean and a dirty sound..."),
        QT_TR_NOOP("Soft drive"),
        QT_TR_NOOP("Transparent, close to the guitar"),
        QT_TR_NOOP("Mid drive"),
        QT_TR_NOOP("Mids forward, tightens a pushed amplifier"),
        QT_TR_NOOP("Distortion"),
        QT_TR_NOOP("The hard-edged rock distortion"),
        QT_TR_NOOP("Metal distortion"),
        QT_TR_NOOP("Two stages, very saturated"),
        QT_TR_NOOP("Fuzz"),
        QT_TR_NOOP("Woolly and unruly, cleans up with the guitar's volume"),
        QT_TR_NOOP("Octave fuzz"),
        QT_TR_NOOP("Fuzz with the octave above"),
        QT_TR_NOOP("Drive"),
        QT_TR_NOOP("Tone"),
        QT_TR_NOOP("Threshold"),
        QT_TR_NOOP("Release"),
        QT_TR_NOOP("Ratio"),
        QT_TR_NOOP("Attack"),
        QT_TR_NOOP("Mix"),
        QT_TR_NOOP("Tight"),
        QT_TR_NOOP("Position"),
        QT_TR_NOOP("Touch"),
        QT_TR_NOOP("Wave"),
        QT_TR_NOOP("Rate"),
        QT_TR_NOOP("Peak"),
        QT_TR_NOOP("Dry"),
        QT_TR_NOOP("Octave 1"),
        QT_TR_NOOP("Octave 2"),
        QT_TR_NOOP("Depth"),
        QT_TR_NOOP("Feedback"),
        QT_TR_NOOP("Shape"),
        QT_TR_NOOP("Stereo"),
        QT_TR_NOOP("Time"),
        QT_TR_NOOP("Ping-pong"),
        QT_TR_NOOP("Decay"),
        QT_TR_NOOP("Drip"),
        QT_TR_NOOP("Size"),
        QT_TR_NOOP("Pre-delay"),
        QT_TR_NOOP("Level A"),
        QT_TR_NOOP("Pan A"),
        QT_TR_NOOP("Level B"),
        QT_TR_NOOP("Pan B"),
    };
    return tr(english);
}
