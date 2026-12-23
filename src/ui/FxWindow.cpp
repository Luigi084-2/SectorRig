// SPDX-License-Identifier: GPL-3.0-or-later
#include "FxWindow.h"

#include <QAction>
#include <QCheckBox>
#include <QColor>
#include <QComboBox>
#include <QEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QFont>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHideEvent>
#include <QKeyEvent>
#include <QLabel>
#include <QMenu>
#include <QPushButton>
#include <QRect>
#include <QScrollArea>
#include <QScrollBar>
#include <QSettings>
#include <QSignalBlocker>
#include <QString>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWidget>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>

#include "Dialogs.h"
#include "EqView.h"
#include "Knob.h"
#include "MixHand.h"
#include "RigView.h"
#include "TimelineView.h"

using namespace rt::arrange;
using rt::rig::Kind;

FxWindow::FxWindow(Arrange& a, MixHand* hand, QWidget* parent, bool part) : QWidget(parent, part ? Qt::Widget : Qt::Tool), m_arrange(a), m_hand(hand), m_part(part) {
    auto* lay = new QVBoxLayout(this);
    if (part) lay->setContentsMargins(0, 0, 0, 0);
    auto* top = new QHBoxLayout;
    m_title = new QLabel;
    m_add = new QPushButton;
    m_menu = new QMenu(this);
    m_add->setMenu(m_menu);
    top->addWidget(m_title, 1);
    top->addWidget(m_add);
    lay->addLayout(top);
    m_empty = new QLabel;
    m_empty->setWordWrap(true);
    lay->addWidget(m_empty);
    m_scroll = new QScrollArea;
    m_scroll->setWidgetResizable(true);
    m_scroll->setFrameShape(QFrame::NoFrame);
    lay->addWidget(m_scroll, 1);
    resize(640, 560);
    retranslate();
}

const Track* FxWindow::now() const { for (const Track& t : m_arrange.tracks()) if (t.id == m_track) return &t; return nullptr; }

void FxWindow::changeEvent(QEvent* e) {
    if (e->type() == QEvent::LanguageChange) retranslate();
    QWidget::changeEvent(e);
}
void FxWindow::hideEvent(QHideEvent* e) {
    if (const Track* t = now()) t->strip->watched.store(false);
    QWidget::hideEvent(e);
}

// Escape closes this window; without this it would leave the page under it.
bool FxWindow::event(QEvent* e) {
    if (!m_part && e->type() == QEvent::ShortcutOverride && static_cast<QKeyEvent*>(e)->key() == Qt::Key_Escape) { e->accept(); return true; }
    return QWidget::event(e);
}
void FxWindow::keyPressEvent(QKeyEvent* e) { if (!m_part && e->key() == Qt::Key_Escape) hide(); else QWidget::keyPressEvent(e); }

void FxWindow::retranslate() {
    m_add->setText(tr("Add an effect"));
    m_empty->setText(m_part ? tr("No effect on the album. The sound goes through them from top to bottom, then to the limiter.") : tr("No effect on this track yet. The sound goes through them from top to bottom, before the knobs of the desk."));
    fillMenu(m_menu);
    m_built.clear();
    refresh();
}

void FxWindow::fillMenu(QMenu* menu) {
    menu->clear();
    menu->setToolTipsVisible(true);
    const auto action = [this](QMenu* m, const rt::rig::Spec& s) {
        QAction* a = m->addAction(RigView::text(s.name), this, [this, id = std::string(s.id)] { add(id); });
        a->setToolTip(RigView::text(s.info));
    };
    // What a mix needs most, first; then everything, as on the pages of the instruments.
    if (m_part) for (const char* id : {"studio.bands", "studio.width"}) action(menu, *rt::rig::findSpec(id));
    for (const char* id : {"studio.eq", "comp", "voice.deesser", "gate", "reverb", "voice.plate", "delay", "chorus"}) if (const auto* s = rt::rig::findSpec(id)) action(menu, *s);
    menu->addSeparator();
    const std::pair<QString, std::vector<Kind>> groups[] = {
        {tr("Dynamics and filters"), {Kind::Dynamics, Kind::Filter}}, {tr("Modulation"), {Kind::Modulation}}, {tr("Echo and reverb"), {Kind::Time}},
        {tr("Drive"), {Kind::Drive}}, {tr("Amplifiers and preamps"), {Kind::Amp}}, {tr("Cabinets"), {Kind::Cab}}, {tr("Tools"), {Kind::Tool}}};
    for (const auto& [title, kinds] : groups) {
        QMenu* m = nullptr;
        for (const auto& s : rt::rig::catalogue()) {
            if (s.inputs != 1 || std::find(kinds.begin(), kinds.end(), s.kind) == kinds.end()) continue;
            if (!m) { m = menu->addMenu(title); m->setToolTipsVisible(true); }
            action(m, s);
        }
    }
}

void FxWindow::showTrack(int track) {
    if (const Track* t = now()) t->strip->watched.store(false);
    m_track = track;
    m_built.clear();
    refresh();
    if (!m_part && !m_placed && parentWidget()) {             // over the timeline, the desk stays in sight; then where it was put
        const QRect w(parentWidget()->window()->geometry());
        move(w.center().x() - width() / 2, w.top() + 70);
        m_placed = true;
    }
    show();
    if (!m_part) raise();
}

void FxWindow::setAverages(const std::vector<float>& song, const std::vector<float>& reference) {
    m_song = song;
    m_reference = reference;
    for (EqView* e : m_curves) e->setAverages(song, reference);
}

void FxWindow::add(const std::string& id) {
    m_arrange.remember();
    if (m_arrange.addFx(m_track, id)) emit edited();
    m_scroll->verticalScrollBar()->setValue(m_scroll->verticalScrollBar()->maximum());
}

void FxWindow::chooseFile(int fx) {
    const Track* t = now();
    if (!t) return;
    bool cab = false;
    for (const Fx& f : t->fx) if (f.id == fx) cab = f.block->spec().kind == Kind::Cab;
    QSettings s;
    const QString key = cab ? QStringLiteral("rig/irFolder") : QStringLiteral("rig/namFolder");
    const QString path = QFileDialog::getOpenFileName(this, cab ? tr("Impulse response of a cabinet") : tr("NAM capture"), s.value(key).toString(), cab ? tr("Impulse responses (*.wav)") : tr("NAM captures (*.nam)"));
    if (path.isEmpty()) return;
    s.setValue(key, QFileInfo(path).absolutePath());
    std::string error;
    m_arrange.remember();
    if (!m_arrange.loadFx(m_track, fx, path.toStdString(), error)) return Dialogs::warning(this, tr("Choose a file"), tr("%1 cannot be used: %2").arg(QFileInfo(path).fileName(), QString::fromStdString(error)));
    emit edited();
}

QWidget* FxWindow::box(const Fx& f, int index, int count) {
    const rt::rig::Spec& s = f.block->spec();
    const int id = f.id;
    auto* frame = new QFrame;
    frame->setFrameShape(QFrame::StyledPanel);
    auto* lay = new QVBoxLayout(frame);
    lay->setContentsMargins(8, 6, 8, 6);
    auto* head = new QHBoxLayout;
    auto* on = new QCheckBox(RigView::text(s.name));
    QFont bold = on->font();
    bold.setBold(true);
    on->setFont(bold);
    on->setToolTip(tr("On or off") + QStringLiteral(" - ") + RigView::text(s.info));
    connect(on, &QCheckBox::toggled, this, [this, block = f.block](bool v) { block->bypass.store(!v); emit m_hand->changed(); });
    head->addWidget(on);
    if (s.file) {
        auto* file = new QPushButton(f.block->file().empty() ? tr("Choose a file") : QFileInfo(QString::fromStdString(f.block->file())).completeBaseName());
        connect(file, &QPushButton::clicked, this, [this, id] { chooseFile(id); });
        head->addWidget(file);
    }
    head->addStretch(1);
    const auto tool = [&](const QString& sign, const QString& name, bool enabled, auto what) {
        auto* b = new QToolButton;
        b->setText(sign);
        b->setToolTip(name);
        b->setAccessibleName(name);
        b->setEnabled(enabled);
        connect(b, &QToolButton::clicked, this, [this, what] { m_arrange.remember(); what(); emit edited(); }, Qt::QueuedConnection);
        head->addWidget(b);
    };
    tool(QStringLiteral("▲"), tr("Move up"), index > 0, [this, id] { m_arrange.moveFx(m_track, id, -1); });
    tool(QStringLiteral("▼"), tr("Move down"), index + 1 < count, [this, id] { m_arrange.moveFx(m_track, id, 1); });
    tool(QStringLiteral("✕"), tr("Take the effect off"), true, [this, id] { m_arrange.removeFx(m_track, id); });
    lay->addLayout(head);
    if (std::strcmp(s.id, "studio.eq") == 0) {
        m_curves.push_back(new EqView(m_arrange, m_hand, m_track, id));
        m_curves.back()->setAverages(m_song, m_reference);
        lay->addWidget(m_curves.back());
    }
    auto* grid = new QGridLayout;
    grid->setHorizontalSpacing(8);
    const QColor color = QColor::fromRgb(s.color).lightness() < 110 ? QColor::fromRgb(s.color).lighter(170) : QColor::fromRgb(s.color);
    const int track = m_track;
    m_show.push_back([on, block = f.block] { const QSignalBlocker q(on); on->setChecked(!block->bypass.load()); });
    for (int i = 0; i < static_cast<int>(s.params.size()); ++i) {
        const auto& q = s.params[static_cast<size_t>(i)];
        QWidget* w = nullptr;
        if (q.labels) {
            auto* list = new QComboBox;
            for (int k = 0; k <= static_cast<int>(q.max); ++k) list->addItem(RigView::text(q.labels[k]));
            list->setAccessibleName(RigView::text(q.name));
            list->setToolTip(RigView::text(q.name));
            connect(list, &QComboBox::activated, this, [this, track, id, i](int v) { m_hand->move(track, id, i, v); });
            m_show.push_back([this, list, track, id, i] { list->setCurrentIndex(static_cast<int>(std::lround(m_arrange.knob(track, id, i)))); });
            w = list;
        } else {
            auto* knob = new Knob(q.min, q.max, q.def, QString::fromLatin1(q.unit));
            if (RigView::toTurn(q, (q.min + q.max) / 2) > .55) knob->setLogarithmic();
            knob->setColor(color);
            knob->setName(RigView::text(q.name), RigView::text(q.name));
            m_hand->bind(knob, track, id, i);
            m_show.push_back([this, knob, track, id, i] {
                if (!knob->turning()) knob->setValue(m_arrange.knob(track, id, i));
                const Track* t = now();
                knob->setAutomated(t && t->curve(id, i));
            });
            w = knob;
        }
        grid->addWidget(w, i / 9, i % 9, Qt::AlignCenter);
    }
    grid->setColumnStretch(9, 1);
    lay->addLayout(grid);
    return frame;
}

void FxWindow::refresh() {
    const Track* t = now();
    if (!t) { m_built.clear(); m_show.clear(); m_curves.clear(); delete m_scroll->takeWidget(); hide(); return; }
    setWindowTitle(tr("Effects - %1").arg(QString::fromStdString(t->name)));
    m_title->setVisible(!m_part);
    m_title->setText(QString::fromStdString(t->name));
    m_title->setStyleSheet(QStringLiteral("background:%1; color:#141414; border-radius:3px; padding:4px 8px; font-weight:bold;").arg(sourceColor(t->source).name()));
    QString is = QString::number(m_track);
    for (const Fx& f : t->fx) is += QStringLiteral(" %1:%2").arg(f.id).arg(reinterpret_cast<quintptr>(f.block.get()));
    if (is != m_built) {
        const int was = m_scroll->verticalScrollBar()->value();
        m_show.clear();
        m_curves.clear();
        auto* all = new QWidget;
        auto* lay = new QVBoxLayout(all);
        lay->setContentsMargins(0, 0, 0, 0);
        for (int i = 0; i < static_cast<int>(t->fx.size()); ++i) lay->addWidget(box(t->fx[static_cast<size_t>(i)], i, static_cast<int>(t->fx.size())));
        lay->addStretch(1);
        if (QWidget* old = m_scroll->takeWidget()) old->deleteLater();
        m_scroll->setWidget(all);
        m_scroll->verticalScrollBar()->setValue(was);
        m_built = is;
        m_empty->setVisible(t->fx.empty());
    }
    for (const auto& s : m_show) s();
}

void FxWindow::tick() {
    if (!isVisible()) return;
    const Track* t = now();
    if (t && !t->curves.empty() && m_arrange.playing()) for (const auto& s : m_show) s();
    for (EqView* e : m_curves) e->tick();
}
