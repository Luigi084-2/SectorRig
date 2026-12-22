// SPDX-License-Identifier: GPL-3.0-or-later
#include "RigPanel.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDateTime>
#include <QDir>
#include <QEvent>
#include <QFile>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QMenu>
#include <QProgressBar>
#include <QPushButton>
#include <QSaveFile>
#include <QScrollArea>
#include <QSettings>
#include <QSlider>
#include <QStandardPaths>
#include <QToolButton>
#include <cmath>

#include "Dialogs.h"
#include "RigView.h"
#include "rig/Tuner.h"

using rt::audio::Engine;
using rt::rig::Kind;
using rt::rig::Rig;

namespace {

// The presets shipped: blocks from the guitar to the output, "block knob=value ...", joined in order by "|".
// "before/one way~another/after": two ways side by side, joined again by a mixer.
struct Preset { const char* name; const char* chain; };
const Preset kPresets[] = {
    {QT_TR_NOOP("Clean with chorus"), "comp threshold=-32 ratio=3|amp.us-clean gain=3.5 treble=6|cab.2x12-open|chorus depth=3 mix=35|spring mix=20"},
    {QT_TR_NOOP("Edge of breakup"), "boost gain=4|amp.us-tweed gain=3|cab.1x12-open|spring mix=18"},
    {QT_TR_NOOP("British chime"), "amp.uk-chime gain=4.5 treble=6|cab.2x12-blue|delay time=330 mix=22|reverb mix=15 decay=3.5"},
    {QT_TR_NOOP("Classic rock"), "gate threshold=-62|amp.uk-68 gain=6 mid=6.5|cab.4x12-green room=2|reverb mix=10 decay=2.5"},
    {QT_TR_NOOP("Hard rock 80s"), "gate|drive.mid drive=1.5 level=7|amp.uk-82 gain=6 mid=7|cab.4x12-green|delay time=420 mix=14"},
    {QT_TR_NOOP("Singing lead"), "gate threshold=-60|amp.us-lead gain=6 mid=7 treble=5|cab.4x12-v|tape time=430 mix=28 feedback=38|reverb mix=20"},
    {QT_TR_NOOP("Modern metal"), "gate threshold=-48 release=40|drive.mid drive=.5 level=8 tone=6.5|amp.us-block gain=5 bass=4.5 mid=5 presence=5.5|cab.4x12-v position=5"},
    {QT_TR_NOOP("Fuzz and phaser"), "drive.fuzz drive=6 level=5|phaser rate=.35|amp.us-bassman gain=4|cab.4x10|tape time=300 mix=22"},
    {QT_TR_NOOP("Two amplifiers"), "gate threshold=-60/amp.us-clean gain=4|cab.2x12-open~drive.mid drive=2|amp.uk-82 gain=5.5|cab.4x12-green/reverb mix=14"},
    {QT_TR_NOOP("Ambient"), "comp|amp.jazz gain=4|cab.2x12-open|delay time=560 feedback=52 mix=38 pingpong=70|reverb decay=8 mix=48 size=8 predelay=40"},
    {QT_TR_NOOP("Round bass"), "comp threshold=-26 ratio=4 attack=20|amp.bass-tube gain=4|cab.8x10"},
    {QT_TR_NOOP("Slap bass"), "comp threshold=-24 ratio=5 attack=4|amp.bass-modern bass=6 mid=3.5 treble=6.5|cab.4x10-bass"},
};
constexpr int kFactory = static_cast<int>(std::size(kPresets));

} // namespace

RigPanel::RigPanel(Engine* engine, QWidget* parent) : QWidget(parent), m_engine(engine), m_tune(8192) {
    auto* lay = new QVBoxLayout(this);
    lay->setContentsMargins(8, 8, 8, 8);
    lay->setSpacing(6);

    auto* top = new QHBoxLayout;
    m_on = new QCheckBox;
    m_device = new QComboBox;
    m_device->setMinimumWidth(180);
    m_device->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    m_channel = new QComboBox;
    m_gainLabel = new QLabel;
    m_gain = new QSlider(Qt::Horizontal);
    m_gain->setRange(-20, 40);
    m_gain->setFixedWidth(120);
    m_level = new QProgressBar;
    m_level->setRange(0, 60);
    m_level->setTextVisible(false);
    m_level->setFixedSize(110, 14);
    m_note = new QLabel;
    m_note->setMinimumWidth(130);
    m_note->setAlignment(Qt::AlignCenter);
    QFont big = m_note->font();
    big.setBold(true);
    m_note->setFont(big);
    top->addWidget(m_on);
    top->addWidget(m_device, 1);
    top->addWidget(m_channel);
    top->addWidget(m_gainLabel);
    top->addWidget(m_gain);
    top->addWidget(m_level);
    top->addWidget(m_note);
    lay->addLayout(top);

    auto* bar = new QHBoxLayout;
    m_add = new QToolButton;
    m_add->setPopupMode(QToolButton::InstantPopup);
    m_add->setToolButtonStyle(Qt::ToolButtonTextOnly);
    m_addMenu = new QMenu(this);
    m_add->setMenu(m_addMenu);
    m_arrange = new QPushButton;
    m_presetLabel = new QLabel;
    m_presets = new QComboBox;
    m_presets->setMinimumWidth(190);
    m_presetLabel->setBuddy(m_presets);
    m_save = new QToolButton;
    m_save->setText(QStringLiteral("..."));
    m_save->setPopupMode(QToolButton::InstantPopup);
    auto* menu = new QMenu(this);
    m_saveAs = menu->addAction(QString(), this, &RigPanel::savePreset);
    m_delete = menu->addAction(QString(), this, &RigPanel::removePreset);
    m_save->setMenu(menu);
    m_record = new QPushButton;
    m_state = new QLabel;
    m_state->setTextInteractionFlags(Qt::TextSelectableByMouse);
    bar->addWidget(m_add);
    bar->addWidget(m_arrange);
    bar->addSpacing(12);
    bar->addWidget(m_presetLabel);
    bar->addWidget(m_presets);
    bar->addWidget(m_save);
    bar->addSpacing(12);
    bar->addWidget(m_record);
    bar->addWidget(m_state, 1);
    lay->addLayout(bar);

    m_view = new RigView(m_engine->rig());
    m_scroll = new QScrollArea;
    m_scroll->setWidget(m_view);
    m_scroll->setWidgetResizable(true);
    lay->addWidget(m_scroll, 1);

    // The input as it was left, not opened by itself the first time (a microphone must never be a surprise).
    QSettings s;
    s.beginGroup(QStringLiteral("rig"));
    Engine::InputChoice c;
    c.on = s.value(QStringLiteral("input"), false).toBool();
    c.deviceId = s.value(QStringLiteral("device")).toString().toStdString();
    c.channel = std::clamp(s.value(QStringLiteral("channel"), 0).toInt(), 0, 2);
    c.gainDb = static_cast<float>(std::clamp(s.value(QStringLiteral("gain"), 0).toInt(), -20, 40));
    m_engine->setInputChoice(c);
    m_on->setChecked(c.on);
    m_gain->setValue(static_cast<int>(c.gainDb));
    retranslate();
    m_channel->setCurrentIndex(c.channel);

    connect(m_on, &QCheckBox::toggled, this, &RigPanel::applyInput);
    connect(m_device, &QComboBox::activated, this, &RigPanel::applyInput);
    connect(m_channel, &QComboBox::activated, this, &RigPanel::applyInput);
    connect(m_gain, &QSlider::valueChanged, this, &RigPanel::applyInput);
    connect(m_arrange, &QPushButton::clicked, this, [this] { m_view->arrange(m_scroll->viewport()->width()); emit changed(); });
    connect(m_presets, &QComboBox::activated, this, &RigPanel::openPreset);
    connect(m_record, &QPushButton::clicked, this, &RigPanel::toggleRecording);
    connect(m_view, &RigView::changed, this, [this] { m_presets->setCurrentIndex(-1); emit changed(); });
    connect(m_engine, &Engine::rigLoaded, this, [this] {
        m_first = false;                       // laid out as it was saved
        m_presets->setCurrentIndex(-1);
        m_view->refresh();
    });
    connect(m_engine, &Engine::stateChanged, this, &RigPanel::showState);
    connect(m_engine, &Engine::rigRecordingStopped, this, [this](const QString& error) {
        m_message = error.isEmpty() ? tr("Recording stopped: the sound output changed.") : tr("Recording stopped: %1").arg(error);
        showState();
    });
    m_timer.setInterval(40);
    connect(&m_timer, &QTimer::timeout, this, &RigPanel::tick);
    m_timer.start();
    if (m_engine->rig().nodes().size() == 2) loadPreset(3);
}

void RigPanel::changeEvent(QEvent* e) {
    if (e->type() == QEvent::LanguageChange) retranslate();
    QWidget::changeEvent(e);
}

void RigPanel::resizeEvent(QResizeEvent* e) {
    QWidget::resizeEvent(e);
    if (m_first && isVisible()) {   // the size is known: the preset put at the start is laid out for it
        m_first = false;
        QTimer::singleShot(0, this, [this] { if (m_presets->currentIndex() >= 0) m_view->arrange(m_scroll->viewport()->width()); });
    }
}

void RigPanel::retranslate() {
    m_on->setText(tr("&Input"));
    m_on->setToolTip(tr("Opens the input of the sound card. With a microphone, use headphones: the loudspeakers would feed back."));
    m_device->setAccessibleName(tr("Input device"));
    const int channel = std::max(0, m_channel->currentIndex());
    m_channel->clear();
    m_channel->addItems({tr("Jack 1 (left)"), tr("Jack 2 (right)"), tr("Both together")});
    m_channel->setCurrentIndex(channel);
    m_gainLabel->setText(tr("Gain %1 dB").arg(m_gain->value()));
    m_gain->setAccessibleName(tr("Input gain"));
    m_gain->setToolTip(tr("First set the gain of the sound card so that it never lights red, then this one if the guitar is too quiet."));
    m_level->setToolTip(tr("Level of the input. Play hard: the bar must not reach the end."));
    m_note->setToolTip(tr("Tuner: play one string."));
    m_add->setText(tr("&Add") + QStringLiteral(" "));
    m_arrange->setText(tr("A&rrange"));
    m_arrange->setToolTip(tr("Puts the boxes in the order of the sound."));
    m_presetLabel->setText(tr("&Preset:"));
    m_saveAs->setText(tr("Save this rig as a preset..."));
    m_delete->setText(tr("Delete this preset"));
    fillInputs();
    fillPresets();
    fillAddMenu();
    showState();
    m_view->update();
}

void RigPanel::fillInputs() {
    m_device->clear();
    m_device->addItem(tr("Default input of the system"));
    const std::string wanted = m_engine->inputChoice().deviceId;
    for (const auto& d : rt::audio::AudioOutput::inputs()) {
        m_device->addItem(QString::fromStdString(d.name), QString::fromStdString(d.id));
        if (d.id == wanted) m_device->setCurrentIndex(m_device->count() - 1);
    }
}

void RigPanel::fillAddMenu() {
    m_addMenu->clear();
    const std::pair<QString, std::vector<Kind>> groups[] = {
        {tr("Amplifiers"), {Kind::Amp}}, {tr("Cabinets"), {Kind::Cab}}, {tr("Drive pedals"), {Kind::Drive}}, {tr("Dynamics and filters"), {Kind::Dynamics, Kind::Filter}},
        {tr("Modulation"), {Kind::Modulation}}, {tr("Echo and reverb"), {Kind::Time}}, {tr("Tools"), {Kind::Tool}}};
    for (const auto& [title, kinds] : groups) {
        QMenu* m = m_addMenu->addMenu(title);
        m->setToolTipsVisible(true);
        for (const auto& s : rt::rig::catalogue())
            if (std::find(kinds.begin(), kinds.end(), s.kind) != kinds.end()) {
                const QString id = QString::fromLatin1(s.id);
                QAction* a = m->addAction(RigView::text(s.name), this, [this, id] {
                    m_view->addBlock(id);
                    m_view->arrange(m_scroll->viewport()->width());
                    m_presets->setCurrentIndex(-1);
                    emit changed();
                });
                a->setToolTip(RigView::text(s.info));
            }
    }
}

QString RigPanel::presetsFolder() const { return QDir(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)).filePath(QStringLiteral("rigs")); }

void RigPanel::fillPresets() {
    const QString before = m_presets->currentData().toString();
    m_presets->clear();
    for (int i = 0; i < kFactory; ++i) m_presets->addItem(tr(kPresets[i].name), QStringLiteral("#%1").arg(i));
    const QStringList own = QDir(presetsFolder()).entryList({QStringLiteral("*.json")}, QDir::Files, QDir::Name | QDir::IgnoreCase);
    if (!own.isEmpty()) m_presets->insertSeparator(m_presets->count());
    for (const QString& f : own) m_presets->addItem(QFileInfo(f).completeBaseName(), f);
    m_presets->setCurrentIndex(before.isEmpty() ? -1 : m_presets->findData(before));
}

void RigPanel::loadPreset(int index) {
    if (index < 0 || index >= kFactory) return;
    Rig& rig = m_engine->rig();
    rig.beginChanges();
    rig.clear();
    const auto chain = [&rig](int last, const QString& blocks) {
        for (const QString& part : blocks.split(QLatin1Char('|'), Qt::SkipEmptyParts)) {
            const QStringList words = part.split(QLatin1Char(' '), Qt::SkipEmptyParts);
            const int id = rig.add(words[0].toStdString(), 0, 0);
            Q_ASSERT(id);
            if (!id) continue;
            for (int i = 1; i < words.size(); ++i) {
                const int k = rig.nodes().at(id).block->indexOf(words[i].section(QLatin1Char('='), 0, 0).toStdString());
                Q_ASSERT(k >= 0);
                if (k >= 0) rig.nodes().at(id).block->setValue(static_cast<size_t>(k), words[i].section(QLatin1Char('='), 1).toFloat());
            }
            rig.connect(last, id);
            last = id;
        }
        return last;
    };
    const QStringList parts = QString::fromLatin1(kPresets[index].chain).split(QLatin1Char('/'));
    int last = chain(Rig::kInput, parts[0]);
    if (parts.size() == 3) {
        const int a = chain(last, parts[1].section(QLatin1Char('~'), 0, 0)), b = chain(last, parts[1].section(QLatin1Char('~'), 1));
        const int mixer = rig.add("mixer", 0, 0);
        rig.connect(a, mixer, 0);
        rig.connect(b, mixer, 1);
        rig.nodes().at(mixer).block->setValue(1, -45);
        rig.nodes().at(mixer).block->setValue(3, 45);
        last = chain(mixer, parts[2]);
    }
    rig.connect(last, Rig::kOutput);
    rig.endChanges();
    m_view->arrange(std::max(900, m_scroll->viewport()->width()));
    m_presets->setCurrentIndex(m_presets->findData(QStringLiteral("#%1").arg(index)));
}

void RigPanel::openPreset(int index) {
    const QString d = m_presets->itemData(index).toString();
    if (d.startsWith(QLatin1Char('#'))) loadPreset(d.mid(1).toInt());
    else {
        QFile f(QDir(presetsFolder()).filePath(d));
        const QJsonObject o = f.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(f.readAll()).object() : QJsonObject();
        if (o.value(QStringLiteral("blocks")).toArray().isEmpty()) return Dialogs::warning(this, tr("Presets"), tr("%1 cannot be read.").arg(QDir::toNativeSeparators(f.fileName())));
        QStringList missing;
        m_engine->loadRig(o, &missing);
        m_presets->setCurrentIndex(index);
        if (!missing.isEmpty()) Dialogs::warning(this, tr("Presets"), tr("Not found: %1").arg(missing.join(QStringLiteral(", "))));
    }
    emit changed();
}

void RigPanel::savePreset() {
    bool ok = false;
    QString name = QInputDialog::getText(this, tr("Save this rig as a preset..."), tr("Name:"), QLineEdit::Normal, QString(), &ok).trimmed();
    for (const QChar c : QStringLiteral("/\\:*?\"<>|")) name.replace(c, QLatin1Char('-'));
    if (!ok || name.isEmpty() || name.startsWith(QLatin1Char('.'))) return;
    QDir().mkpath(presetsFolder());
    QSaveFile f(QDir(presetsFolder()).filePath(name + QStringLiteral(".json")));
    if (!f.open(QIODevice::WriteOnly) || f.write(QJsonDocument(m_engine->rigData()).toJson()) < 0 || !f.commit())
        return Dialogs::warning(this, tr("Presets"), f.errorString());
    fillPresets();
    m_presets->setCurrentIndex(m_presets->findData(name + QStringLiteral(".json")));
}

void RigPanel::removePreset() {
    const QString d = m_presets->currentData().toString();
    if (d.isEmpty() || d.startsWith(QLatin1Char('#'))) return Dialogs::information(this, tr("Presets"), tr("Choose one of your own presets first."));
    QFile::moveToTrash(QDir(presetsFolder()).filePath(d));
    m_presets->setCurrentIndex(-1);
    fillPresets();
}

void RigPanel::applyInput() {
    Engine::InputChoice c;
    c.on = m_on->isChecked();
    c.deviceId = m_device->currentData().toString().toStdString();
    c.channel = m_channel->currentIndex();
    c.gainDb = static_cast<float>(m_gain->value());
    m_gainLabel->setText(tr("Gain %1 dB").arg(m_gain->value()));
    QSettings s;
    s.setValue(QStringLiteral("rig/input"), c.on);
    s.setValue(QStringLiteral("rig/device"), QString::fromStdString(c.deviceId));
    s.setValue(QStringLiteral("rig/channel"), c.channel);
    s.setValue(QStringLiteral("rig/gain"), m_gain->value());
    m_engine->setInputChoice(c);
    m_message.clear();
    showState();
}

void RigPanel::showState() {
    m_record->setText(m_engine->rigRecording() ? tr("&Stop") : tr("Re&cord"));
    m_record->setEnabled(m_engine->inputOpen());
    QString t = m_message;
    if (m_engine->rigRecording()) {
        const int s = static_cast<int>(m_engine->rigSeconds());
        t = tr("Recording %1").arg(QStringLiteral("%1:%2").arg(s / 60).arg(s % 60, 2, 10, QLatin1Char('0')));
    } else if (t.isEmpty() && m_on->isChecked())
        t = m_engine->inputOpen() ? tr("%1, buffer %2 ms").arg(m_engine->inputName()).arg(m_engine->latencyMs(), 0, 'f', 1)
                                  : tr("The input is not open. %1").arg(m_engine->outputNotes());
    if (m_state->text() != t) m_state->setText(t);
}

void RigPanel::toggleRecording() {
    if (m_engine->rigRecording()) {
        const double s = m_engine->stopRigRecording();
        if (s > 0) m_message = tr("Recorded, %1 s, in %2").arg(s, 0, 'f', 1).arg(QDir::toNativeSeparators(QSettings().value(QStringLiteral("rig/lastFolder")).toString()));
        return showState();
    }
    QString music = QStandardPaths::writableLocation(QStandardPaths::MusicLocation);
    if (music.isEmpty()) music = QDir::homePath();
    const QString folder = QDir(music).filePath(QStringLiteral("SectorRig")), when = QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH-mm-ss"));
    QString error;
    m_message.clear();
    if (!m_engine->startRigRecording(QDir(folder).filePath(when + QStringLiteral(" rig.flac")), QDir(folder).filePath(when + QStringLiteral(" dry.flac")), error))
        return Dialogs::warning(this, tr("Recording"), tr("The recording cannot start: %1").arg(error));
    QSettings().setValue(QStringLiteral("rig/lastFolder"), folder);
    showState();
}

void RigPanel::tick() {
    if (!m_engine->inputOpen()) {
        m_level->setValue(0);
        if (!m_note->text().isEmpty()) m_note->clear();
        return;
    }
    const double db = 20 * std::log10(m_engine->takeInputPeak() + 1e-6);
    m_shownLevel = std::max(db, m_shownLevel - 1.5);
    m_level->setValue(static_cast<int>(std::clamp(m_shownLevel + 60, 0.0, 60.0)));
    float fresh[4096];
    while (const size_t n = m_engine->readInput(fresh, 4096)) {
        std::move(m_tune.begin() + static_cast<long>(n), m_tune.end(), m_tune.begin());
        std::copy_n(fresh, n, m_tune.end() - static_cast<long>(n));
    }
    if (++m_ticks % 3 == 0) {
        const double hz = isVisible() ? rt::rig::pitch(m_tune, m_engine->sampleRate()) : 0;
        QString t;
        if (hz > 0) {
            static const char* names[] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
            const double midi = 69 + 12 * std::log2(hz / 440);
            const int note = static_cast<int>(std::lround(midi)), cents = static_cast<int>(std::lround((midi - note) * 100));
            t = QStringLiteral("%1%2  %3%4").arg(QLatin1String(names[note % 12])).arg(note / 12 - 1).arg(cents > 0 ? QStringLiteral("+") : QString()).arg(cents);
            m_note->setStyleSheet(std::abs(cents) <= 4 ? QStringLiteral("color:#1f9d55") : QStringLiteral("color:#c2571a"));
        }
        m_note->setText(t);
        if (m_engine->rigRecording()) showState();
    }
}
