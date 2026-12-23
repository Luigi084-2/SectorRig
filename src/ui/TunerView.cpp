// SPDX-License-Identifier: GPL-3.0-or-later
#include "TunerView.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QEvent>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineF>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QSettings>
#include <cmath>

using rt::rig::Tuning;

namespace {
const QColor kGood(0x2e, 0xd0, 0x7a), kOff(0xff, 0x8a, 0x1f), kDim(0x8d, 0x95, 0xa3), kText(0xf0, 0xf1, 0xf4);
}

// The needle and the strings.
class TunerView::Dial : public QWidget {
public:
    explicit Dial(QWidget* parent) : QWidget(parent) {
        setMinimumSize(430, 150);
        setMouseTracking(true);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    }
    void setNotes(std::vector<int> n) { m_notes = std::move(n); m_locked = -1; m_quiet = 100; update(); }
    void hear(double midi) {   // 0: nothing clear
        if (midi <= 0) {
            if (++m_quiet == 12) update();         // the last note stays a moment, for the hand that turns the peg
            return;
        }
        const int s = m_locked >= 0 ? m_locked : rt::rig::nearestString(m_notes, midi);
        const double cents = s >= 0 ? (midi - m_notes[static_cast<size_t>(s)]) * 100 : (midi - std::lround(midi)) * 100;
        // Another string: at once; the same one: the needle calms down.
        m_cents = s != m_string || m_quiet >= 12 || std::fabs(cents - m_cents) > 40 ? cents : m_cents + .4 * (cents - m_cents);
        m_string = s;
        m_note = s >= 0 ? m_notes[static_cast<size_t>(s)] : static_cast<int>(std::lround(midi));
        m_quiet = 0;
        update();
    }
    bool playing() const { return m_quiet < 12; }
    double cents() const { return m_cents; }

private:
    QPointF place(int i) const {
        const double step = std::min(62.0, (width() - 40.0) / static_cast<double>(m_notes.size()));
        return {width() / 2.0 + (i - (static_cast<double>(m_notes.size()) - 1) / 2) * step, height() - 24.0};
    }
    int at(QPointF p) const {
        for (int i = 0; i < static_cast<int>(m_notes.size()); ++i) if (QLineF(p, place(i)).length() < 19) return i;
        return -1;
    }
    void mousePressEvent(QMouseEvent* e) override {
        const int i = at(e->position());
        if (i < 0) return;
        m_locked = m_locked == i ? -1 : i;
        m_quiet = 100;
        update();
    }
    void mouseMoveEvent(QMouseEvent* e) override { setCursor(at(e->position()) >= 0 ? Qt::PointingHandCursor : Qt::ArrowCursor); }
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(0x15, 0x17, 0x1c));
        p.drawRoundedRect(rect(), 9, 9);
        const bool on = playing(), good = on && std::fabs(m_cents) <= 3;
        // The scale: 50 cents on each side.
        const double left = 150, right = width() - 24.0, mid = (left + right) / 2, half = (right - left) / 2, y = 46;
        QFont f = font();
        f.setPixelSize(10);
        p.setFont(f);
        p.setBrush(QColor(0x2e, 0xd0, 0x7a, 40));
        p.drawRect(QRectF(mid - half * .06, y - 22, half * .12, 44));
        for (int c = -50; c <= 50; c += 5) {
            const double x = mid + half * c / 50.0;
            const bool big = c % 25 == 0;
            p.setPen(QPen(c == 0 ? kText : kDim, c == 0 ? 2 : 1));
            p.drawLine(QPointF(x, y - (big ? 15 : 8)), QPointF(x, y + (big ? 15 : 8)));
            if (big && c) p.drawText(QRectF(x - 20, y + 17, 40, 14), Qt::AlignCenter, (c > 0 ? QStringLiteral("+") : QString()) + QString::number(c));
        }
        if (on) {
            const double x = mid + half * std::clamp(m_cents, -50.0, 50.0) / 50;
            const QColor c = good ? kGood : kOff;
            p.setPen(QPen(c, 4, Qt::SolidLine, Qt::RoundCap));
            p.drawLine(QPointF(x, y - 20), QPointF(x, y + 20));
            f.setPixelSize(54);
            f.setBold(true);
            p.setFont(f);
            p.setPen(c);
            p.drawText(QRectF(8, 12, 128, 62), Qt::AlignCenter, noteName(m_note));
            f.setPixelSize(13);
            p.setFont(f);
            const int n = static_cast<int>(std::lround(m_cents));
            p.drawText(QRectF(4, 78, 136, 18), Qt::AlignCenter, good ? TunerView::tr("in tune") : n < 0 ? TunerView::tr("%1 cents: tighten").arg(n) : TunerView::tr("+%1 cents: loosen").arg(n));
        } else {
            f.setPixelSize(13);
            p.setFont(f);
            p.setPen(kDim);
            p.drawText(QRectF(8, 12, 132, 80), Qt::AlignCenter | Qt::TextWordWrap, m_locked >= 0 ? TunerView::tr("Play string %1").arg(static_cast<int>(m_notes.size()) - m_locked) : TunerView::tr("Play one string"));
        }
        for (int i = 0; i < static_cast<int>(m_notes.size()); ++i) {
            const QPointF c = place(i);
            const bool this1 = on && i == m_string;
            p.setPen(QPen(i == m_locked ? kText : this1 ? (good ? kGood : kOff) : QColor(0x4a, 0x50, 0x5c), i == m_locked ? 2.5 : 1.5));
            p.setBrush(this1 ? (good ? kGood : kOff) : QColor(0x26, 0x2a, 0x32));
            p.drawEllipse(c, 17, 17);
            f.setPixelSize(13);
            f.setBold(true);
            p.setFont(f);
            p.setPen(this1 ? QColor(0x14, 0x14, 0x14) : kText);
            p.drawText(QRectF(c.x() - 17, c.y() - 17, 34, 34), Qt::AlignCenter, noteName(m_notes[static_cast<size_t>(i)]));
        }
    }
    std::vector<int> m_notes;
    int m_locked = -1, m_string = -1, m_note = 0, m_quiet = 100;
    double m_cents = 0;
};

QString TunerView::noteName(int midi) {
    static const char* names[] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
    return QLatin1String(names[((midi % 12) + 12) % 12]);
}

QString TunerView::tuningName(const Tuning& t) {
    switch (t.kind) {
    case Tuning::Drop: return QStringLiteral("Drop %1").arg(noteName(t.notes.front()));
    case Tuning::Dadgad: return QStringLiteral("DADGAD");
    case Tuning::OpenG: return tr("Open %1").arg(QLatin1Char('G'));
    case Tuning::OpenD: return tr("Open %1").arg(QLatin1Char('D'));
    case Tuning::OpenE: return tr("Open %1").arg(QLatin1Char('E'));
    default: break;
    }
    return t.shift == 0 ? tr("Standard") : t.shift == -1 ? tr("Half a tone lower") : t.shift == -2 ? tr("One tone lower") : tr("One and a half tones lower");
}

QString TunerView::key(const char* name) const { return QStringLiteral("tuner/") + QLatin1String(name) + (m_bass ? QStringLiteral("-bass") : QString()); }

TunerView::TunerView(bool bass, QWidget* parent) : QWidget(parent), m_bass(bass) {
    auto* lay = new QHBoxLayout(this);
    lay->setContentsMargins(0, 0, 0, 0);
    auto* grid = new QGridLayout;
    m_stringsLabel = new QLabel;
    m_strings = new QComboBox;
    for (const int n : rt::rig::stringCounts(bass)) m_strings->addItem(QString::number(n), n);
    m_tuningLabel = new QLabel;
    m_tuning = new QComboBox;
    m_tuning->setMinimumWidth(190);
    m_tuning->setMaxVisibleItems(16);
    m_a4Label = new QLabel;
    m_a4 = new QDoubleSpinBox;
    m_a4->setRange(415, 466);
    m_a4->setDecimals(1);
    m_a4->setSuffix(QStringLiteral(" Hz"));
    m_mute = new QCheckBox;
    m_stringsLabel->setBuddy(m_strings);
    m_tuningLabel->setBuddy(m_tuning);
    m_a4Label->setBuddy(m_a4);
    grid->addWidget(m_stringsLabel, 0, 0);
    grid->addWidget(m_strings, 0, 1);
    grid->addWidget(m_tuningLabel, 1, 0);
    grid->addWidget(m_tuning, 1, 1);
    grid->addWidget(m_a4Label, 2, 0);
    grid->addWidget(m_a4, 2, 1);
    grid->addWidget(m_mute, 3, 0, 1, 2);
    lay->addLayout(grid);
    m_dial = new Dial(this);
    lay->addWidget(m_dial, 1);
    const QSettings s;
    m_strings->setCurrentIndex(std::max(0, m_strings->findData(s.value(key("strings")).toInt())));
    m_a4->setValue(s.value(QStringLiteral("tuner/a4"), 440.0).toDouble());
    m_mute->setChecked(s.value(QStringLiteral("tuner/mute"), true).toBool());
    retranslate();
    connect(m_strings, &QComboBox::activated, this, [this] { QSettings().setValue(key("strings"), m_strings->currentData()); fillTunings(); });
    connect(m_tuning, &QComboBox::activated, this, [this] { QSettings().setValue(key("tuning"), m_tuning->currentData()); chosen(); });
    connect(m_a4, &QDoubleSpinBox::valueChanged, this, [](double v) { QSettings().setValue(QStringLiteral("tuner/a4"), v); });
    connect(m_mute, &QCheckBox::toggled, this, [this](bool on) { QSettings().setValue(QStringLiteral("tuner/mute"), on); emit muteChanged(); });
}

double TunerView::reference() const { return m_a4->value(); }
bool TunerView::muted() const { return m_mute->isChecked(); }
void TunerView::hear(double hz) { m_dial->hear(hz > 0 ? 69 + 12 * std::log2(hz / m_a4->value()) : 0); }

void TunerView::changeEvent(QEvent* e) {
    if (e->type() == QEvent::LanguageChange) retranslate();
    QWidget::changeEvent(e);
}

void TunerView::retranslate() {
    m_stringsLabel->setText(tr("Strings:"));
    m_tuningLabel->setText(tr("Tuning:"));
    m_a4Label->setText(tr("Reference A:"));
    m_mute->setText(tr("Silent while tuning"));
    m_dial->setToolTip(tr("Click a string to tune only that one; click it again for whichever you play."));
    m_dial->setAccessibleName(tr("Tuner"));
    fillTunings();
}

void TunerView::fillTunings() {
    m_all = rt::rig::tunings(m_bass, m_strings->currentData().toInt());
    m_tuning->clear();
    for (const Tuning& t : m_all) {
        QStringList notes;
        for (const int n : t.notes) notes << noteName(n);
        m_tuning->addItem(tuningName(t) + QStringLiteral("  (") + notes.join(QLatin1Char(' ')) + QLatin1Char(')'), QString::fromStdString(t.id));
    }
    m_tuning->setCurrentIndex(std::max(0, m_tuning->findData(QSettings().value(key("tuning")))));   // standard when there is none
    chosen();
}

void TunerView::chosen() { if (const int i = m_tuning->currentIndex(); i >= 0) m_dial->setNotes(m_all[static_cast<size_t>(i)].notes); }
