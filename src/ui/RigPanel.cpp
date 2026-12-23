// SPDX-License-Identifier: GPL-3.0-or-later
#include "RigPanel.h"
#include "TunerView.h"
#include "AudioLoopPanel.h"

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
const std::vector<Preset> kGuitar = {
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
    {QT_TR_NOOP("Surf"), "amp.us-clean gain=4 treble=6.5|cab.2x12-open|tremolo rate=5.5 depth=4|spring mix=42 drip=8"},
    {QT_TR_NOOP("Funk"), "wah touch=7 position=4|comp threshold=-30 ratio=5 attack=3|amp.us-clean gain=3.5 bass=4|cab.2x12-open|phaser rate=.4 depth=5"},
};
const std::vector<Preset> kBass = {
    {QT_TR_NOOP("Round bass"), "comp threshold=-26 ratio=4 attack=20|amp.bass-tube gain=4|cab.8x10"},
    {QT_TR_NOOP("Slap bass"), "comp threshold=-24 ratio=5 attack=4|amp.bass-modern bass=6 mid=3.5 treble=6.5|cab.4x10-bass"},
    {QT_TR_NOOP("Motown"), "bass.pre bass=4 high=-4 treble=-8 punch=5|amp.bass-combo gain=3.5 treble=4|cab.1x15"},
    {QT_TR_NOOP("Picked rock"), "comp threshold=-26 ratio=4|bass.drive drive=4 blend=50|amp.bass-uk gain=5 mid=6|cab.4x10-bass"},
    {QT_TR_NOOP("Dirty metal"), "gate|bass.drive drive=7 blend=70 keep=140|amp.bass-metal gain=5|cab.8x10"},
    {QT_TR_NOOP("Fretless"), "comp threshold=-28 ratio=3|bass.pre mid=3 midfreq=700 treble=-3|amp.bass-combo gain=3|cab.1x12-bass|chorus depth=4 mix=35|reverb mix=12"},
    {QT_TR_NOOP("Direct, two ways"), "comp threshold=-26 ratio=4/bass.pre bass=3 treble=2~amp.bass-tube gain=6|cab.8x10/eq"},
    {QT_TR_NOOP("Synth bass"), "octaver dry=4 oct1=8|drive.fuzz drive=4|wah touch=8 position=2 peak=7|amp.bass-modern|cab.2x10-bass"},
};
const std::vector<Preset> kVoice = {
    {QT_TR_NOOP("Natural voice"), "voice.clean gain=6|voice.deesser|comp threshold=-28 ratio=3 attack=8 release=120|voice.plate mix=14"},
    {QT_TR_NOOP("Warm lead"), "gate threshold=-60 release=150|voice.tube gain=8 warmth=5 air=4|voice.deesser|comp threshold=-30 ratio=4 attack=5 release=110|delay time=280 mix=10 feedback=20|voice.plate mix=20"},
    {QT_TR_NOOP("Discreet correction"), "voice.tune speed=3|voice.clean gain=6|voice.deesser|comp threshold=-28 ratio=3|voice.plate mix=16"},
    {QT_TR_NOOP("Autotune"), "voice.tune speed=10|voice.console gain=8 air=5|voice.deesser|comp threshold=-32 ratio=5 attack=3|delay time=375 mix=12|voice.plate mix=20"},
    {QT_TR_NOOP("Pop, wide"), "voice.console gain=8 air=5|voice.deesser|comp threshold=-32 ratio=5 attack=3 release=90|voice.double mix=40|delay time=375 mix=14 pingpong=80|voice.plate mix=20"},
    {QT_TR_NOOP("Rock voice"), "gate threshold=-55|voice.console gain=12 warmth=8 body=2|comp threshold=-34 ratio=8 attack=2 release=80|voice.deesser|tape time=120 mix=18 feedback=15"},
    {QT_TR_NOOP("Ballad"), "voice.tube gain=7 warmth=3 air=4|voice.deesser|comp threshold=-28 ratio=3|reverb decay=6.5 size=7 mix=30 predelay=45"},
    {QT_TR_NOOP("Rap"), "gate threshold=-52|voice.console gain=9 lowcut=110 air=4|comp threshold=-34 ratio=6 attack=2 release=60|voice.deesser|voice.double mix=22 width=60"},
    {QT_TR_NOOP("Choir effect"), "voice.clean gain=6|comp|voice.double mix=70 detune=8 time=34|chorus mix=30|reverb decay=7.5 size=9 mix=42"},
    {QT_TR_NOOP("Telephone"), "voice.radio grit=5|comp threshold=-30 ratio=6|voice.plate mix=8"},
    {QT_TR_NOOP("Spoken voice"), "gate threshold=-55 release=200|voice.clean gain=8 lowcut=90 air=3|voice.deesser|comp threshold=-30 ratio=4 release=200"},
};
const std::vector<Preset>& presets(rt::rig::Instrument i) {
    return i == rt::rig::Instrument::Bass ? kBass : i == rt::rig::Instrument::Voice ? kVoice : kGuitar;
}

} // namespace

QString RigPanel::instrumentName(rt::rig::Instrument i) {
    return i == rt::rig::Instrument::Bass ? tr("Bass", "the instrument") : i == rt::rig::Instrument::Voice ? tr("Vocals") : tr("Guitar");
}
int RigPanel::factoryPresets(rt::rig::Instrument i) { return static_cast<int>(presets(i).size()); }
QString RigPanel::key(const char* name) const {
    static const char* who[] = {"", "-bass", "-voice"};
    return QStringLiteral("rig/") + QLatin1String(name) + QLatin1String(who[static_cast<int>(m_instrument)]);
}

RigPanel::RigPanel(Engine* engine, rt::rig::Instrument instrument, QWidget* parent) : QWidget(parent), m_engine(engine), m_instrument(instrument), m_tune(8192) {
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
    if (m_instrument != rt::rig::Instrument::Voice) {
        m_tunerButton = new QPushButton;
        m_tunerButton->setCheckable(true);
        top->addWidget(m_tunerButton);
        m_tuner = new TunerView(m_instrument == rt::rig::Instrument::Bass);
        m_tuner->hide();
        lay->addWidget(m_tuner);
        connect(m_tunerButton, &QPushButton::toggled, this, &RigPanel::showTuner);
        connect(m_tuner, &TunerView::muteChanged, this, &RigPanel::route);
    }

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
    m_along = new QCheckBox;
    m_along->setChecked(QSettings().value(QStringLiteral("rig/along"), true).toBool());
    connect(m_along, &QCheckBox::toggled, this, [](bool on) { QSettings().setValue(QStringLiteral("rig/along"), on); });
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
    bar->addWidget(m_along);
    bar->addWidget(m_state, 1);
    lay->addLayout(bar);

    m_view = new RigView(m_engine->rig(m_instrument));
    m_scroll = new QScrollArea;
    m_scroll->setWidget(m_view);
    m_scroll->setWidgetResizable(true);
    lay->addWidget(m_scroll, 1);
    m_loop = new AudioLoopPanel(m_engine, this);
    lay->addWidget(m_loop);
    connect(m_loop, &AudioLoopPanel::changed, this, &RigPanel::changed);
    connect(m_loop, &AudioLoopPanel::sent, this, &RigPanel::loopSent);
    connect(m_loop, &AudioLoopPanel::aboutToRecord, this, [this] { if (m_tunerButton) m_tunerButton->setChecked(false); });   // heard again

    retranslate();
    connect(m_on, &QCheckBox::toggled, this, &RigPanel::applyInput);
    connect(m_device, &QComboBox::activated, this, &RigPanel::applyInput);
    connect(m_channel, &QComboBox::activated, this, &RigPanel::applyInput);
    connect(m_gain, &QSlider::valueChanged, this, &RigPanel::applyInput);
    connect(m_arrange, &QPushButton::clicked, this, [this] { m_view->arrange(m_scroll->viewport()->width()); emit changed(); });
    connect(m_presets, &QComboBox::activated, this, &RigPanel::openPreset);
    connect(m_record, &QPushButton::clicked, this, &RigPanel::toggleRecording);
    connect(m_view, &RigView::changed, this, [this] { m_presets->setCurrentIndex(-1); emit changed(); });
    connect(m_engine, &Engine::rigLoaded, this, [this](int who) {
        if (who != static_cast<int>(m_instrument)) return;
        m_first = false;                       // laid out as it was saved
        m_presets->setCurrentIndex(-1);
        m_view->refresh();
    });
    connect(m_engine, &Engine::stateChanged, this, [this] {
        if (m_engine->asio() != m_asioInputs) {   // another kind of output: other inputs
            m_filling = true;
            fillInputs();
            m_filling = false;
        }
        showState();
    });
    connect(m_engine, &Engine::rigRecordingStopped, this, [this](const QString& error) {
        if (!m_mine) return;
        m_mine = false;
        m_message = error.isEmpty() ? tr("Recording stopped: the sound output changed.") : tr("Recording stopped: %1").arg(error);
        showState();
    });
    m_timer.setInterval(40);
    connect(&m_timer, &QTimer::timeout, this, &RigPanel::tick);
    m_timer.start();
    if (m_engine->rig(m_instrument).nodes().size() == 2) loadPreset(m_instrument == rt::rig::Instrument::Guitar ? 3 : 0);
}

// The input as it was left, not opened by itself the first time (a microphone must never be a surprise). On or off,
// and the device, are shared by the instruments; the jack and the gain belong to each.
void RigPanel::activate() {
    const QSettings s;
    m_filling = true;
    m_on->setChecked(s.value(QStringLiteral("rig/input"), false).toBool());
    m_channel->setCurrentIndex(std::clamp(s.value(key("channel"), 0).toInt(), 0, 2));
    m_gain->setValue(std::clamp(s.value(key("gain"), 0).toInt(), -20, 40));
    fillInputs();
    m_filling = false;
    applyInput();
    route();
}

void RigPanel::route() { m_engine->playRig(m_tuner && m_tunerButton->isChecked() && m_tuner->muted() ? -1 : static_cast<int>(m_instrument)); }

void RigPanel::showTuner(bool on) {
    m_tuner->setVisible(on);
    m_note->setVisible(!on);
    m_tuner->hear(0);
    if (on && !m_engine->inputOpen()) m_message = tr("Turn the input on to tune.");
    else m_message.clear();
    route();
    showState();
}

void RigPanel::stopRecording() { if (recording()) toggleRecording(); }

void RigPanel::changeEvent(QEvent* e) {
    if (e->type() == QEvent::LanguageChange) retranslate();
    QWidget::changeEvent(e);
}

void RigPanel::showEvent(QShowEvent* e) {
    QWidget::showEvent(e);
    if (!m_first) return;       // the size is known: the preset put at the start is laid out for it
    m_first = false;
    QTimer::singleShot(0, this, [this] { if (m_presets->currentIndex() >= 0) m_view->arrange(m_scroll->viewport()->width()); });
}

void RigPanel::retranslate() {
    m_loop->setInstrument(instrumentName(m_instrument));
    m_on->setText(tr("&Input"));
    m_on->setToolTip(tr("Opens the input of the sound card. With a microphone, use headphones: the loudspeakers would feed back."));
    m_device->setAccessibleName(tr("Input device"));
    const int channel = std::max(0, m_channel->currentIndex());
    m_channel->clear();
    m_channel->addItems({tr("Jack 1 (left)"), tr("Jack 2 (right)"), tr("Both together")});
    m_channel->setCurrentIndex(channel);
    m_gainLabel->setText(tr("Gain %1 dB").arg(m_gain->value()));
    m_gain->setAccessibleName(tr("Input gain"));
    m_gain->setToolTip(tr("First set the gain of the sound card so that it never lights red, then this one if the instrument is too quiet."));
    if (m_tunerButton) {
        m_tunerButton->setText(tr("&Tuner"));
        m_tunerButton->setToolTip(tr("Number of strings, standard or lower tunings, drop tunings."));
    }
    m_level->setToolTip(tr("Level of the input. Play hard: the bar must not reach the end."));
    m_note->setToolTip(m_instrument == rt::rig::Instrument::Voice ? tr("The note you sing.") : tr("Tuner: play one string."));
    m_add->setText(tr("&Add") + QStringLiteral(" "));
    m_arrange->setText(tr("A&rrange"));
    m_arrange->setToolTip(tr("Puts the boxes in the order of the sound."));
    m_along->setText(tr("&With the arrangement"));
    m_along->setToolTip(tr("The tracks already recorded (and the metronome, if it is on) play while you record. The recording always goes to its own track, at the playhead."));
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
    m_asioInputs = m_engine->asio();
    if (m_asioInputs) {         // an ASIO card brings its own inputs
        const std::string wanted = QSettings().value(QStringLiteral("rig/asioInput"), QStringLiteral("asio:0")).toString().toStdString();
        for (const auto& d : m_engine->asioInputs()) {
            m_device->addItem(QStringLiteral("ASIO ") + QString::fromStdString(d.name), QString::fromStdString(d.id));
            if (d.id == wanted) m_device->setCurrentIndex(m_device->count() - 1);
        }
        return;
    }
    m_device->addItem(tr("Default input of the system"));
    const std::string wanted = QSettings().value(QStringLiteral("rig/device")).toString().toStdString();
    for (const auto& d : rt::audio::AudioOutput::inputs()) {
        m_device->addItem(QString::fromStdString(d.name), QString::fromStdString(d.id));
        if (d.id == wanted) m_device->setCurrentIndex(m_device->count() - 1);
    }
}

void RigPanel::fillAddMenu() {
    m_addMenu->clear();
    const std::pair<QString, std::vector<Kind>> groups[] = {
        {m_instrument == rt::rig::Instrument::Voice ? tr("Microphone preamps") : tr("Amplifiers"), {Kind::Amp}}, {tr("Cabinets"), {Kind::Cab}}, {tr("Drive pedals"), {Kind::Drive}}, {tr("Dynamics and filters"), {Kind::Dynamics, Kind::Filter}},
        {tr("Modulation"), {Kind::Modulation}}, {tr("Echo and reverb"), {Kind::Time}}, {tr("Tools"), {Kind::Tool}}};
    const auto mine = [this](const rt::rig::Spec& s) { return rt::rig::fits(s, m_instrument); };
    for (const auto& [title, kinds] : groups) {
        if (std::none_of(rt::rig::catalogue().begin(), rt::rig::catalogue().end(), [&](const auto& s) { return mine(s) && std::find(kinds.begin(), kinds.end(), s.kind) != kinds.end(); })) continue;
        QMenu* m = m_addMenu->addMenu(title);
        m->setToolTipsVisible(true);
        for (const auto& s : rt::rig::catalogue())
            if (mine(s) && std::find(kinds.begin(), kinds.end(), s.kind) != kinds.end()) {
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

QString RigPanel::presetsFolder() const { return QDir(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)).filePath(m_instrument == rt::rig::Instrument::Bass ? QStringLiteral("rigs/bass") : m_instrument == rt::rig::Instrument::Voice ? QStringLiteral("rigs/voice") : QStringLiteral("rigs")); }

void RigPanel::fillPresets() {
    const QString before = m_presets->currentData().toString();
    m_presets->clear();
    for (int i = 0; i < factoryPresets(m_instrument); ++i) m_presets->addItem(tr(presets(m_instrument)[static_cast<size_t>(i)].name), QStringLiteral("#%1").arg(i));
    const QStringList own = QDir(presetsFolder()).entryList({QStringLiteral("*.json")}, QDir::Files, QDir::Name | QDir::IgnoreCase);
    if (!own.isEmpty()) m_presets->insertSeparator(m_presets->count());
    for (const QString& f : own) m_presets->addItem(QFileInfo(f).completeBaseName(), f);
    m_presets->setCurrentIndex(before.isEmpty() ? -1 : m_presets->findData(before));
}

void RigPanel::loadPreset(int index) {
    if (index < 0 || index >= factoryPresets(m_instrument)) return;
    Rig& rig = m_engine->rig(m_instrument);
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
    const QStringList parts = QString::fromLatin1(presets(m_instrument)[static_cast<size_t>(index)].chain).split(QLatin1Char('/'));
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
        m_engine->loadRig(m_instrument, o, &missing);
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
    if (!f.open(QIODevice::WriteOnly) || f.write(QJsonDocument(m_engine->rigData(m_instrument)).toJson()) < 0 || !f.commit())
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
    if (m_filling) return;
    Engine::InputChoice c;
    c.on = m_on->isChecked();
    c.deviceId = m_device->currentData().toString().toStdString();
    c.channel = m_channel->currentIndex();
    c.gainDb = static_cast<float>(m_gain->value());
    m_gainLabel->setText(tr("Gain %1 dB").arg(m_gain->value()));
    QSettings s;
    s.setValue(QStringLiteral("rig/input"), c.on);
    s.setValue(m_asioInputs ? QStringLiteral("rig/asioInput") : QStringLiteral("rig/device"), QString::fromStdString(c.deviceId));
    s.setValue(key("channel"), c.channel);
    s.setValue(key("gain"), m_gain->value());
    m_engine->setInputChoice(c);
    m_message.clear();
    showState();
}

void RigPanel::showState() {
    m_record->setText(recording() ? tr("&Stop") : tr("Re&cord"));
    m_record->setEnabled(m_engine->inputOpen());
    QString t = m_message;
    m_along->setEnabled(!recording());
    if (recording()) {
        const int s = static_cast<int>(m_engine->rigSeconds());
        t = tr("Recording %1").arg(QStringLiteral("%1:%2").arg(s / 60).arg(s % 60, 2, 10, QLatin1Char('0')));
    } else if (t.isEmpty() && m_on->isChecked())
        t = m_engine->inputOpen() ? tr("%1, buffer %2 ms").arg(m_engine->inputName()).arg(m_engine->latencyMs(), 0, 'f', 1)
                                  : tr("The input is not open. %1").arg(m_engine->outputNotes());
    if (m_state->text() != t) m_state->setText(t);
}

void RigPanel::toggleRecording() {
    auto& arrangement = m_engine->arrange();
    if (recording()) {
        const double length = m_engine->stopRigRecording();
        m_mine = false;
        const bool along = arrangement.playing();
        arrangement.stop();
        if (length <= 0) return showState();
        // What was heard left the computer one buffer later, and what was played came in one buffer later still.
        const qint64 began = m_engine->rigRecordedAt();
        const qint64 at = (along ? began - static_cast<qint64>(2 * m_engine->latencyMs() * rt::arrange::kRate / 1000) : began) - m_engine->rig(m_instrument).latency();
        QString error;
        static const rt::arrange::Source sources[] = {rt::arrange::Source::Guitar, rt::arrange::Source::Bass, rt::arrange::Source::Voice};
        if (m_engine->addFile(m_file, sources[static_cast<int>(m_instrument)], instrumentName(m_instrument), at, error)) {
            m_message = tr("Recorded, %1 s: it is in the arrangement.").arg(length, 0, 'f', 1);
            emit recorded();
        } else m_message = tr("Recorded, but %1 cannot be read: %2").arg(QDir::toNativeSeparators(m_file), error);
        arrangement.seek(m_startedAt);
        emit changed();
        return showState();
    }
    const QString folder = Engine::recordingsFolder(), when = QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH-mm-ss"));
    static const char* names[] = {"guitar", "bass", "voice"};
    const QString base = QDir(folder).filePath(when + QLatin1Char(' ') + QLatin1String(names[static_cast<int>(m_instrument)]));
    QString error;
    m_message.clear();
    m_file = base + QStringLiteral(".flac");
    m_startedAt = arrangement.position();
    if (m_tunerButton) m_tunerButton->setChecked(false);   // heard again
    if (m_along->isChecked()) arrangement.play(); else arrangement.stop();
    if (!m_engine->startRigRecording(m_file, base + QStringLiteral(" dry.flac"), error)) {
        arrangement.stop();
        return Dialogs::warning(this, tr("Recording"), tr("The recording cannot start: %1").arg(error));
    }
    m_mine = true;
    showState();
}

void RigPanel::tick() {
    if (!isVisible()) return;   // the input belongs to the page shown
    if (!m_engine->inputOpen()) {
        m_level->setValue(0);
        if (!m_note->text().isEmpty()) m_note->clear();
        if (m_tuner) m_tuner->hear(0);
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
    ++m_ticks;
    if (m_tuner && m_tuner->isVisible()) {
        if (m_ticks % 2 == 0) m_tuner->hear(rt::rig::pitch(m_tune, m_engine->sampleRate()));
    } else if (m_ticks % 3 == 0) {
        const double hz = rt::rig::pitch(m_tune, m_engine->sampleRate());
        QString t;
        if (hz > 0) {
            static const char* names[] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
            const double midi = 69 + 12 * std::log2(hz / 440);
            const int note = static_cast<int>(std::lround(midi)), cents = static_cast<int>(std::lround((midi - note) * 100));
            t = QStringLiteral("%1%2  %3%4").arg(QLatin1String(names[note % 12])).arg(note / 12 - 1).arg(cents > 0 ? QStringLiteral("+") : QString()).arg(cents);
            m_note->setStyleSheet(std::abs(cents) <= 4 ? QStringLiteral("color:#1f9d55") : QStringLiteral("color:#c2571a"));
        }
        m_note->setText(t);
        if (recording()) showState();
    }
}
