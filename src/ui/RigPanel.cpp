// SPDX-License-Identifier: GPL-3.0-or-later
#include "RigPanel.h"
#include "TimelineView.h"
#include "TunerView.h"
#include "AudioLoopPanel.h"

#include <QAction>
#include <QCheckBox>
#include <QComboBox>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QEvent>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QProgressBar>
#include <QProgressDialog>
#include <QPushButton>
#include <QSaveFile>
#include <QScrollArea>
#include <QSettings>
#include <QShowEvent>
#include <QSignalBlocker>
#include <QSizePolicy>
#include <QSlider>
#include <QSpinBox>
#include <QStandardPaths>
#include <QToolButton>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>
#include <cstdint>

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
    m_state->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);   // a long message must not widen the window
    bar->addWidget(m_add);
    bar->addWidget(m_arrange);
    bar->addSpacing(12);
    bar->addWidget(m_presetLabel);
    bar->addWidget(m_presets);
    bar->addWidget(m_save);
    bar->addStretch(1);
    lay->addLayout(bar);
    // The recording: for which track, along what, again and again.
    auto* rec = new QHBoxLayout;
    m_ontoLabel = new QLabel;
    m_onto = new QComboBox;
    m_onto->setMinimumWidth(130);
    m_ontoLabel->setBuddy(m_onto);
    m_count = new QCheckBox;
    m_count->setChecked(QSettings().value(QStringLiteral("rig/countIn"), false).toBool());
    m_punch = new QCheckBox;
    m_firstBar = new QSpinBox;
    m_lastBar = new QSpinBox;
    for (QSpinBox* b : {m_firstBar, m_lastBar}) b->setRange(1, 9999);
    m_toLabel = new QLabel;
    m_again = new QCheckBox;
    rec->addWidget(m_record);
    rec->addWidget(m_ontoLabel);
    rec->addWidget(m_onto);
    rec->addSpacing(8);
    for (QWidget* w : std::initializer_list<QWidget*>{m_along, m_count, m_punch, m_firstBar, m_toLabel, m_lastBar, m_again}) rec->addWidget(w);
    rec->addSpacing(8);
    rec->addWidget(m_state, 1);
    m_timing = new QToolButton;
    m_timing->setToolButtonStyle(Qt::ToolButtonTextOnly);
    connect(m_timing, &QToolButton::clicked, this, &RigPanel::measureDelay);
    rec->addWidget(m_timing);
    lay->addLayout(rec);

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
    connect(m_count, &QCheckBox::toggled, this, [](bool on) { QSettings().setValue(QStringLiteral("rig/countIn"), on); });
    connect(m_along, &QCheckBox::toggled, this, &RigPanel::showState);
    connect(m_punch, &QCheckBox::toggled, this, [this](bool on) {
        if (on && !m_engine->arrange().hasPart()) partEdited();      // the bars shown
        showState();
    });
    connect(m_firstBar, &QSpinBox::valueChanged, this, &RigPanel::partEdited);
    connect(m_lastBar, &QSpinBox::valueChanged, this, &RigPanel::partEdited);
    connect(m_engine, &Engine::arrangementChanged, this, [this] { if (isVisible()) { fillTargets(); showPart(); } });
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
        m_mine = m_waiting = false;
        m_engine->arrange().endRecording();
        m_engine->arrange().stop();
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
    m_count->setChecked(s.value(QStringLiteral("rig/countIn"), false).toBool());
    m_channel->setCurrentIndex(std::clamp(s.value(key("channel"), 0).toInt(), 0, 2));
    m_gain->setValue(std::clamp(s.value(key("gain"), 0).toInt(), -20, 40));
    fillInputs();
    m_filling = false;
    fillTargets();
    showPart();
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

void RigPanel::stopRecording() { if (recording() || m_waiting) toggleRecording(); }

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
    m_along->setToolTip(tr("The tracks already recorded (and the metronome, if it is on) play while you record. The recording goes to its track, at the playhead."));
    m_ontoLabel->setText(tr("for:"));
    m_onto->setToolTip(tr("The track of the arrangement this take is for. Where it already has something, the new take is heard instead; the one before stays among the takes of the track."));
    m_count->setText(tr("Count-in"));
    m_count->setToolTip(tr("One bar of metronome to get ready, then the recording begins at the playhead, even at the very start."));
    m_punch->setText(tr("Only bars"));
    m_punch->setToolTip(tr("Records a passage again: it plays from one bar before, what you play is kept between these bars, and it stops by itself. The part chosen on the ruler of the arrangements."));
    m_toLabel->setText(tr("to", "from bar 3 to bar 5"));
    m_firstBar->setAccessibleName(tr("First bar"));
    m_lastBar->setAccessibleName(tr("Last bar"));
    m_timing->setText(tr("Timing..."));
    m_timing->setToolTip(tr("Measures the delay of the sound card, so that takes fall exactly on the tracks. To be done once for each card."));
    m_again->setText(tr("Take after take"));
    m_again->setToolTip(tr("Begins again until you press Stop. Every take is kept: choose the best parts in the arrangements."));
    fillTargets();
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

static rt::arrange::Source sourceOf(rt::rig::Instrument i) {
    return i == rt::rig::Instrument::Bass ? rt::arrange::Source::Bass : i == rt::rig::Instrument::Voice ? rt::arrange::Source::Voice : rt::arrange::Source::Guitar;
}

void RigPanel::fillTargets() {
    if (recording() || m_waiting) return;
    // As before; at first the track of this instrument, if there is one: a second recording there is a second take.
    const bool known = m_onto->count() > 0;
    int wanted = m_onto->currentData().toInt();
    const auto& tracks = m_engine->arrange().tracks();
    const bool gone = wanted && std::none_of(tracks.begin(), tracks.end(), [wanted](const auto& t) { return t.id == wanted; });
    m_onto->clear();
    int first = 0;
    for (const auto& t : tracks) if (t.source == sourceOf(m_instrument)) {
        m_onto->addItem(QString::fromStdString(t.name), t.id);
        if (!first) first = t.id;
    }
    m_onto->addItem(tr("New track"), 0);
    if (!known || gone) wanted = first;
    m_onto->setCurrentIndex(std::max(0, m_onto->findData(wanted)));
}

void RigPanel::showPart() {
    const auto& a = m_engine->arrange();
    if (!a.hasPart()) return;
    const double bar = a.frame(a.beats());
    const QSignalBlocker one(m_firstBar), two(m_lastBar);
    const int first = static_cast<int>(std::lround(static_cast<double>(a.partFrom()) / bar)) + 1;
    m_firstBar->setValue(first);
    m_lastBar->setValue(std::max(first, static_cast<int>(std::lround(static_cast<double>(a.partTo()) / bar))));
}

void RigPanel::partEdited() {
    if (m_lastBar->value() < m_firstBar->value()) {
        const QSignalBlocker quiet(m_lastBar);
        m_lastBar->setValue(m_firstBar->value());
    }
    auto& a = m_engine->arrange();
    a.setPart(std::llround(a.frame((m_firstBar->value() - 1) * a.beats())), std::llround(a.frame(m_lastBar->value() * a.beats())));
    emit changed();
}

void RigPanel::showState() {
    const bool on = recording() || m_waiting, punch = m_punch->isChecked();
    m_record->setText(on ? tr("&Stop") : tr("Re&cord"));
    m_record->setEnabled(m_engine->inputOpen() || on);
    QString t = m_message;
    m_along->setEnabled(!on && !punch);       // a passage has to be heard coming
    m_count->setEnabled(!on && !punch && m_along->isChecked());
    m_onto->setEnabled(!on);
    m_punch->setEnabled(!on);
    m_again->setEnabled(punch);
    m_timing->setEnabled(!on && m_engine->inputOpen());
    for (QWidget* w : std::initializer_list<QWidget*>{m_firstBar, m_lastBar, m_toLabel}) w->setEnabled(punch && !on);
    if (recording()) {
        const int s = static_cast<int>(m_engine->rigSeconds());
        const auto at = m_engine->arrange().position();
        t = (m_to || m_counted) && at < m_from ? tr("Get ready...") + QStringLiteral("  %1").arg(static_cast<int>(std::ceil(static_cast<double>(m_from - at) / m_engine->arrange().frame(1)))) : tr("Recording %1").arg(QStringLiteral("%1:%2").arg(s / 60).arg(s % 60, 2, 10, QLatin1Char('0')));
        if (m_pass > 1) t += QStringLiteral("  (%1)").arg(m_pass);
    } else if (t.isEmpty() && m_on->isChecked())
        t = m_engine->inputOpen() ? tr("%1, buffer %2 ms").arg(m_engine->inputName()).arg(m_engine->latencyMs(), 0, 'f', 1)
                                  : tr("The input is not open. %1").arg(m_engine->outputNotes());
    if (m_state->text() != t) { m_state->setText(t); m_state->setToolTip(t); }
}

void RigPanel::toggleRecording() {
    if (recording()) return endPass(true);
    auto& a = m_engine->arrange();
    if (m_waiting) {                          // stopped between two takes
        m_waiting = false;
        a.seek(m_startedAt);
        return showState();
    }
    m_startedAt = a.position();
    m_pass = 0;
    m_track = m_onto->currentData().toInt();
    if (m_tunerButton) m_tunerButton->setChecked(false);   // heard again
    m_from = m_punch->isChecked() ? a.partFrom() : a.position();
    m_to = m_punch->isChecked() ? a.partTo() : 0;
    m_counted = !m_to && m_along->isChecked() && m_count->isChecked();
    if ((m_to || m_counted) && a.playing()) {                // it has to stop before it goes back
        a.stop();
        m_waiting = true;
        QTimer::singleShot(200, this, [this] { if (m_waiting) { m_waiting = false; beginPass(); } });
        return showState();
    }
    beginPass();
}

void RigPanel::beginPass() {
    auto& a = m_engine->arrange();
    const QString when = QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH-mm-ss"));
    static const char* names[] = {"guitar", "bass", "voice"};
    const QString base = QDir(Engine::recordingsFolder()).filePath(when + QLatin1Char(' ') + QLatin1String(names[static_cast<int>(m_instrument)]));
    QString error;
    m_message.clear();
    m_file = base + QStringLiteral(".flac");
    ++m_pass;
    const bool along = m_to || m_along->isChecked();
    a.beginRecording(along ? m_track : 0, m_from, m_to ? m_to : INT64_MAX);
    // A bar to get ready: the music, and the metronome where there is none yet (before the first bar).
    if (m_to || m_counted) a.seekBefore(m_from, std::llround(a.frame(a.beats())), m_counted ? m_from : std::min<int64_t>(0, m_from));
    if (along) a.play(); else a.stop();
    if (!m_engine->startRigRecording(m_file, base + QStringLiteral(" dry.flac"), error)) {
        a.endRecording();
        a.stop();
        return Dialogs::warning(this, tr("Recording"), tr("The recording cannot start: %1").arg(error));
    }
    m_mine = true;
    showState();
}

// STOPPED: by the player, not at the end of the passage.
void RigPanel::endPass(bool stopped) {
    auto& a = m_engine->arrange();
    const double length = m_engine->stopRigRecording();
    m_mine = false;
    const bool along = a.playing();
    const int64_t reached = a.position();
    a.stop();
    a.endRecording();
    const auto back = [this, &a] { a.seek(m_startedAt); showState(); };
    if (length <= 0) return back();
    if ((m_to || m_counted) && reached < m_from + rt::arrange::kRate / 5) {   // stopped before the passage: nothing to keep
        QFile::remove(m_file);
        QFile::remove(m_file.chopped(5) + QStringLiteral(" dry.flac"));
        return back();
    }
    // What was heard left the computer later than it was made, and what was played came in later still.
    const qint64 began = m_engine->rigRecordedAt();
    const qint64 at = (along ? began - m_engine->roundTrip() : began) - m_engine->rig(m_instrument).latency();
    QString error;
    const int id = m_engine->keepRecording(m_file, sourceOf(m_instrument), instrumentName(m_instrument), at, m_track, m_to || m_counted ? m_from : 0, m_to ? m_to : INT64_MAX, error);
    if (const auto* t = a.take(id)) {
        m_track = t->track;                   // the next ones too
        QString track;
        int same = 0;
        for (const auto& k : a.tracks()) if (k.id == t->track) track = QString::fromStdString(k.name);
        for (const auto& k : a.takes()) same += k.track == t->track;
        m_message = same > 1 ? tr("%1 of %2 (%3 s): it is heard now, the others stay among the takes.").arg(TimelineView::takeName(*t), track).arg(length, 0, 'f', 1)
                             : tr("Recorded, %1 s: it is in the arrangement.").arg(length, 0, 'f', 1);
        fillTargets();
        m_onto->setCurrentIndex(std::max(0, m_onto->findData(m_track)));
        emit recorded();
    } else m_message = tr("Recorded, but %1 cannot be read: %2").arg(QDir::toNativeSeparators(m_file), error);
    emit changed();
    if (!stopped && id && m_to && m_again->isChecked()) {
        m_waiting = true;
        QTimer::singleShot(200, this, [this] { if (m_waiting) { m_waiting = false; beginPass(); } });
        return showState();
    }
    back();
}

void RigPanel::measureDelay() {
    if (recording() || m_waiting) return;
    if (!m_engine->inputOpen()) return Dialogs::information(this, tr("Timing of the recordings"), tr("Turn the input on first."));
    const auto ms = [this] { return QString::number(m_engine->roundTrip() * 1000.0 / rt::arrange::kRate, 'f', 1); };
    if (!Dialogs::confirm(this, tr("Timing of the recordings"),
                          tr("SectorRig measures the time the sound takes to go out of the computer and come back, so that each take falls exactly on the tracks.\n\n"
                             "Join an output of the sound card to its input with a cable, or put the microphone in front of a loudspeaker or the headphones. "
                             "Take the headphones off your ears: short sounds will be played for 3 seconds.\n\nNow: %1 ms (%2).")
                              .arg(ms(), m_engine->roundTripMeasured() ? tr("measured") : tr("estimated")), tr("Measure"))) return;
    auto& probe = m_engine->delayProbe();
    m_engine->startMeasure();
    QProgressDialog window(tr("Listening..."), tr("Cancel"), 0, 100, this);
    window.setWindowTitle(tr("Timing of the recordings"));
    window.setWindowModality(Qt::WindowModal);
    window.setMinimumDuration(0);
    window.setAutoReset(false);
    window.setAutoClose(false);
    QEventLoop wait;
    QTimer poll;
    QElapsedTimer clock;
    clock.start();
    connect(&poll, &QTimer::timeout, &wait, [&] {
        if (!probe.running() || window.wasCanceled() || clock.elapsed() > 8000) return wait.quit();   // the card may have stopped
        window.setValue(static_cast<int>(probe.progress() * 100));
    });
    poll.start(40);
    wait.exec();
    const bool cancelled = window.wasCanceled();
    probe.stop();
    window.close();
    if (cancelled) return;
    const double frames = probe.result();
    if (frames < 0)
        return Dialogs::warning(this, tr("Timing of the recordings"), tr("The sounds did not come back clearly. Turn the volume or the gain up a little, check the jack chosen, and try again. Nothing was changed."));
    m_engine->setRoundTrip(frames);
    Dialogs::information(this, tr("Timing of the recordings"), tr("Measured: %1 ms. The takes and the loop are now set by it, with this sound card and this buffer.").arg(ms()));
}

void RigPanel::tick() {
    if (!isVisible()) return;   // the input belongs to the page shown
    // The end of the passage, once what was played there has come in.
    if (recording() && m_to && m_engine->arrange().position() > m_to + m_engine->roundTrip() + rt::arrange::kRate * 80 / 1000) endPass(false);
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
