// SPDX-License-Identifier: GPL-3.0-or-later
#include "TakesPanel.h"

#include <QAbstractItemView>
#include <QAction>
#include <QComboBox>
#include <QDesktopServices>
#include <QEvent>
#include <QFileInfo>
#include <QFont>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QHideEvent>
#include <QIcon>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QList>
#include <QMenu>
#include <QMimeData>
#include <QPixmap>
#include <QPoint>
#include <QProgressBar>
#include <QPushButton>
#include <QShowEvent>
#include <QSignalBlocker>
#include <QTreeWidget>
#include <QTreeWidgetItem>
#include <QUrl>
#include <QVBoxLayout>
#include <algorithm>

#include "Dialogs.h"
#include "HomeView.h"
#include "TimelineView.h"

using namespace rt::arrange;
using rt::audio::Engine;

namespace {

constexpr int kKey = Qt::UserRole;        // "id:12", or "file:/..." for a recording that is not in the project

class TakeList : public QTreeWidget {
protected:
    QMimeData* mimeData(const QList<QTreeWidgetItem*>& items) const override {
        const QString key = items.isEmpty() ? QString() : items.first()->data(0, kKey).toString();
        if (key.isEmpty()) return nullptr;
        auto* m = new QMimeData;
        m->setData(QLatin1String(kTakeMime), key.toUtf8());
        return m;
    }
};

QString length(int64_t frames) {
    const auto s = static_cast<int>((frames + kRate / 2) / kRate);
    return QStringLiteral("%1:%2").arg(s / 60).arg(s % 60, 2, 10, QLatin1Char('0'));
}

} // namespace

TakesPanel::TakesPanel(Engine* engine, QWidget* parent) : QWidget(parent), m_engine(engine) {
    auto* lay = new QVBoxLayout(this);
    lay->setContentsMargins(6, 0, 0, 0);
    lay->setSpacing(4);
    m_title = new QLabel;
    QFont bold = m_title->font();
    bold.setBold(true);
    m_title->setFont(bold);
    m_from = new QComboBox;
    m_from->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    auto* top = new QHBoxLayout;
    top->addWidget(m_title);
    top->addWidget(m_from, 1);
    lay->addLayout(top);
    m_list = new TakeList;
    m_list->setColumnCount(3);
    m_list->setHeaderHidden(true);
    m_list->setIndentation(12);
    m_list->setDragEnabled(true);
    m_list->setDragDropMode(QAbstractItemView::DragOnly);
    m_list->setContextMenuPolicy(Qt::CustomContextMenu);
    m_list->header()->setStretchLastSection(false);
    m_list->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_list->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    m_list->header()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    m_list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    lay->addWidget(m_list, 1);
    m_empty = new QLabel;
    m_empty->setWordWrap(true);
    lay->addWidget(m_empty);
    m_progress = new QProgressBar;
    m_progress->setRange(0, 1000);
    m_progress->setTextVisible(false);
    m_progress->setFixedHeight(5);
    lay->addWidget(m_progress);
    m_listen = new QPushButton;
    m_here = new QPushButton;
    m_back = new QPushButton;
    auto* row = new QHBoxLayout;
    row->addWidget(m_listen);
    row->addWidget(m_here);
    row->addWidget(m_back);
    lay->addLayout(row);
    m_loop = new QPushButton;
    m_keysLoop = new QPushButton;
    lay->addWidget(m_loop);
    lay->addWidget(m_keysLoop);

    connect(m_from, &QComboBox::activated, this, &TakesPanel::refresh);
    connect(m_list, &QTreeWidget::itemSelectionChanged, this, &TakesPanel::showButtons);
    connect(m_list, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem* i) { if (!i->data(0, kKey).toString().isEmpty()) place(m_back->isEnabled()); });
    connect(m_list, &QTreeWidget::customContextMenuRequested, this, &TakesPanel::menu);
    connect(m_listen, &QPushButton::clicked, this, &TakesPanel::listen);
    connect(m_here, &QPushButton::clicked, this, [this] { place(false); });
    connect(m_back, &QPushButton::clicked, this, [this] { place(true); });
    connect(m_loop, &QPushButton::clicked, this, &TakesPanel::sendLoop);
    connect(m_keysLoop, &QPushButton::clicked, this, &TakesPanel::keyboardLoopWanted);
    connect(m_engine, &Engine::arrangementChanged, this, &TakesPanel::refresh);
    m_timer.setInterval(60);
    connect(&m_timer, &QTimer::timeout, this, &TakesPanel::showButtons);
    retranslate();
}

void TakesPanel::changeEvent(QEvent* e) {
    if (e->type() == QEvent::LanguageChange) retranslate();
    QWidget::changeEvent(e);
}
void TakesPanel::showEvent(QShowEvent* e) {
    QWidget::showEvent(e);
    refresh();
    m_timer.start();
}
void TakesPanel::hideEvent(QHideEvent* e) {
    m_engine->stopListening();
    m_timer.stop();
    QWidget::hideEvent(e);
}

void TakesPanel::retranslate() {
    m_title->setText(tr("Takes"));
    const int i = std::max(0, m_from->currentIndex());
    m_from->clear();
    m_from->addItems({tr("This project"), tr("Earlier recordings")});
    m_from->setCurrentIndex(i);
    m_from->setToolTip(tr("Earlier recordings: those of the folder of SectorRig that this project does not use."));
    m_list->setAccessibleName(tr("Takes"));
    m_list->setToolTip(tr("Drag a take onto a track, or double-click it."));
    m_here->setText(tr("At the playhead"));
    m_here->setToolTip(tr("Puts the take on a track of its instrument, at the playhead."));
    m_back->setText(tr("In its place"));
    m_back->setToolTip(tr("Puts the take back where it was played, instead of what is there now."));
    m_loop->setText(tr("Loop of the instruments → tracks"));
    m_keysLoop->setText(tr("Loop of the keyboard → track"));
    refresh();
}

QTreeWidgetItem* TakesPanel::chosen() const {
    const auto all = m_list->selectedItems();
    return all.isEmpty() || all.first()->data(0, kKey).toString().isEmpty() ? nullptr : all.first();
}

void TakesPanel::refresh() {
    if (!isVisible()) return;
    const QString before = chosen() ? chosen()->data(0, kKey).toString() : QString();
    const bool disk = m_from->currentIndex() == 1;
    if (disk) m_others = m_engine->otherRecordings();
    else m_others.clear();
    const auto& takes = disk ? m_others : m_engine->arrange().takes();
    const QSignalBlocker quiet(m_list);
    m_list->clear();
    static const Source sources[] = {Source::Guitar, Source::Bass, Source::Voice, Source::Keys};
    for (const Source s : sources) {
        QTreeWidgetItem* group = nullptr;
        for (const Take& t : takes) {
            if (t.source != s) continue;
            if (!group) {
                group = new QTreeWidgetItem(m_list, {HomeView::placeName(static_cast<int>(s))});
                QPixmap dot(10, 10);
                dot.fill(sourceColor(s));
                group->setIcon(0, QIcon(dot));
                group->setFlags(Qt::ItemIsEnabled);
                QFont bold = group->font(0);
                bold.setBold(true);
                group->setFont(0, bold);
                group->setFirstColumnSpanned(true);
                group->setExpanded(true);
            }
            QString track;
            for (const Track& k : m_engine->arrange().tracks()) if (k.id == t.track) track = QString::fromStdString(k.name);
            auto* i = new QTreeWidgetItem(group, {(t.star ? QStringLiteral("★ ") : QString()) + TimelineView::takeName(t), track, length(t.frames)});
            const QString file = QString::fromStdString(t.file), key = disk ? QStringLiteral("file:") + file : QStringLiteral("id:%1").arg(t.id);
            i->setData(0, kKey, key);
            i->setToolTip(0, QFileInfo(file).completeBaseName());
            i->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsDragEnabled);
            if (key == before) i->setSelected(true);
        }
    }
    m_empty->setText(disk ? tr("No other recording in the folder of SectorRig.") : tr("What you record with each instrument comes here, even what the tracks do not use."));
    m_empty->setVisible(m_list->topLevelItemCount() == 0);
    showButtons();
}

void TakesPanel::showButtons() {
    const QTreeWidgetItem* i = chosen();
    const QString key = i ? i->data(0, kKey).toString() : QString();
    const Take* t = key.startsWith(QStringLiteral("id:")) ? m_engine->arrange().take(key.mid(3).toInt()) : nullptr;
    const double at = m_engine->listenedTo();
    const bool on = m_engine->listening();
    const QString text = on ? tr("■ Stop") : tr("▶ Listen");
    if (m_listen->text() != text) m_listen->setText(text);
    m_progress->setValue(static_cast<int>(at * 1000));
    m_listen->setEnabled(on || i);
    m_here->setEnabled(i);
    m_back->setEnabled(t && t->at != Take::kNowhere);
    auto& loop = m_engine->audioLoop();
    m_loop->setVisible(loop.length() > 0);
    m_loop->setEnabled(!loop.busy());
    m_keysLoop->setVisible(!m_engine->looper().layers().empty());
    m_keysLoop->setEnabled(!m_engine->rendering());
}

int TakesPanel::takeId(const QString& key) {
    if (key.startsWith(QStringLiteral("id:"))) return key.mid(3).toInt();
    for (Take t : m_others) if (QStringLiteral("file:") + QString::fromStdString(t.file) == key) {
        t.name.clear();                   // a number, like the others
        const int id = m_engine->addOtherRecording(t);
        emit changed();
        return id;
    }
    return 0;
}

void TakesPanel::drop(const QString& key, int track, qint64 at) {
    const int id = takeId(key);
    const Take* t = m_engine->arrange().take(id);
    if (!t) return;
    QString error;
    QGuiApplication::setOverrideCursor(Qt::WaitCursor);
    const bool ok = m_engine->putTake(id, track, at, HomeView::placeName(static_cast<int>(t->source)), error);
    QGuiApplication::restoreOverrideCursor();
    if (!ok) Dialogs::warning(window(), tr("Takes"), tr("This take cannot be read: %1").arg(error));
    refresh();
    emit changed();
}

void TakesPanel::place(bool back) {
    const QTreeWidgetItem* i = chosen();
    if (i) drop(i->data(0, kKey).toString(), 0, back ? Take::kNowhere : m_engine->arrange().position());
}

void TakesPanel::listen() {
    if (m_engine->listening()) { m_engine->stopListening(); return showButtons(); }
    const QTreeWidgetItem* i = chosen();
    if (!i) return;
    const QString key = i->data(0, kKey).toString();
    const bool disk = !key.startsWith(QStringLiteral("id:"));
    QString error;
    QGuiApplication::setOverrideCursor(Qt::WaitCursor);
    const bool ok = disk ? m_engine->listenToFile(key.mid(5), error) : m_engine->listen(key.mid(3).toInt(), error);
    QGuiApplication::restoreOverrideCursor();
    if (!ok) Dialogs::warning(window(), tr("Takes"), tr("This take cannot be read: %1").arg(error));
    showButtons();
}

void TakesPanel::menu(QPoint at) {
    const QTreeWidgetItem* i = m_list->itemAt(at);
    const QString key = i ? i->data(0, kKey).toString() : QString();
    if (key.isEmpty()) return;
    QMenu m(this);
    Arrange& a = m_engine->arrange();
    QString file = key.mid(5);
    if (key.startsWith(QStringLiteral("id:"))) {
        const int id = key.mid(3).toInt();
        const Take* t = a.take(id);
        if (!t) return;
        file = QString::fromStdString(t->file);
        m.addAction(t->star ? tr("No longer a favourite") : tr("Mark as a favourite"), this, [this, &a, id] {
            if (const Take* now = a.take(id)) { Take n = *now; n.star = !n.star; a.changeTake(n); emit m_engine->arrangementChanged(); }
        });
        m.addAction(tr("Rename the take..."), this, [this, &a, id] {
            const Take* now = a.take(id);
            if (!now) return;
            bool ok = false;
            const QString name = QInputDialog::getText(this, tr("Rename the take..."), tr("Name:"), QLineEdit::Normal, TimelineView::takeName(*now), &ok).trimmed();
            now = a.take(id);
            if (!ok || !now) return;
            Take n = *now;
            n.name = name.toStdString();
            a.changeTake(n);
            emit m_engine->arrangementChanged();
        });
        QAction* off = m.addAction(tr("Take it off the list"), this, [this, &a, id] { a.removeTake(id); emit m_engine->arrangementChanged(); });
        off->setToolTip(tr("Its file stays in the folder of SectorRig."));
        m.setToolTipsVisible(true);
        m.addSeparator();
    }
    m.addAction(tr("Show in folder"), this, [file] { QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(file).absolutePath())); });
    m.exec(m_list->viewport()->mapToGlobal(at));
}

void TakesPanel::sendLoop() {
    int turns = 4;
    if (!Dialogs::askNumber(this, tr("The loop in the arrangement"), tr("How many times in a row?"), turns, 1, 64)) return;
    QString error;
    QGuiApplication::setOverrideCursor(Qt::WaitCursor);
    const bool ok = m_engine->audioLoopToArrangement(turns, error);
    QGuiApplication::restoreOverrideCursor();
    if (!ok) return Dialogs::warning(window(), tr("The loop in the arrangement"), error);
    m_engine->audioLoop().stop();
    emit changed();
}
