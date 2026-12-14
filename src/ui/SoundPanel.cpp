// SPDX-License-Identifier: GPL-3.0-or-later
#include "SoundPanel.h"

#include <QComboBox>
#include <QDir>
#include <QFile>
#include <QDial>
#include <QEvent>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSlider>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>

#include "Dialogs.h"

#include "device/OledText.h"

using rt::audio::Engine;

namespace {

// The 16 General MIDI families and the 80s synths (same order and English text as rt::audio::categoryName).
const char* const kFamilies[] = {
    QT_TR_NOOP("Pianos"), QT_TR_NOOP("Chromatic percussion"), QT_TR_NOOP("Organs"), QT_TR_NOOP("Guitars"),
    QT_TR_NOOP("Basses"), QT_TR_NOOP("Strings"), QT_TR_NOOP("Ensembles"), QT_TR_NOOP("Brass"),
    QT_TR_NOOP("Reeds"), QT_TR_NOOP("Pipes and flutes"), QT_TR_NOOP("Synth leads"), QT_TR_NOOP("Synth pads"),
    QT_TR_NOOP("Synth effects"), QT_TR_NOOP("World"), QT_TR_NOOP("Percussion"), QT_TR_NOOP("Sound effects"),
    QT_TR_NOOP("80s synths"), QT_TR_NOOP("Drum kits on the keys")};
static_assert(sizeof kFamilies / sizeof kFamilies[0] == rt::audio::kCategoryCount, "one name per family");

// General MIDI drum notes 35 to 81 (same English text as rt::audio::drumNoteName).
const char* const kDrums[] = {
    QT_TR_NOOP("Kick 2"), QT_TR_NOOP("Kick"), QT_TR_NOOP("Side stick"), QT_TR_NOOP("Snare"),
    QT_TR_NOOP("Hand clap"), QT_TR_NOOP("Snare 2"), QT_TR_NOOP("Low floor tom"), QT_TR_NOOP("Closed hi-hat"),
    QT_TR_NOOP("High floor tom"), QT_TR_NOOP("Pedal hi-hat"), QT_TR_NOOP("Low tom"), QT_TR_NOOP("Open hi-hat"),
    QT_TR_NOOP("Low-mid tom"), QT_TR_NOOP("High-mid tom"), QT_TR_NOOP("Crash cymbal"), QT_TR_NOOP("High tom"),
    QT_TR_NOOP("Ride cymbal"), QT_TR_NOOP("Chinese cymbal"), QT_TR_NOOP("Ride bell"), QT_TR_NOOP("Tambourine"),
    QT_TR_NOOP("Splash cymbal"), QT_TR_NOOP("Cowbell"), QT_TR_NOOP("Crash cymbal 2"),
    QT_TR_NOOP("Vibraslap"), QT_TR_NOOP("Ride cymbal 2"), QT_TR_NOOP("High bongo"), QT_TR_NOOP("Low bongo"), QT_TR_NOOP("Mute high conga"), QT_TR_NOOP("Open high conga"), QT_TR_NOOP("Low conga"), QT_TR_NOOP("High timbale"), QT_TR_NOOP("Low timbale"), QT_TR_NOOP("High agogo"), QT_TR_NOOP("Low agogo"), QT_TR_NOOP("Cabasa"), QT_TR_NOOP("Maracas"), QT_TR_NOOP("Short whistle"), QT_TR_NOOP("Long whistle"), QT_TR_NOOP("Short guiro"), QT_TR_NOOP("Long guiro"), QT_TR_NOOP("Claves"), QT_TR_NOOP("High wood block"), QT_TR_NOOP("Low wood block"), QT_TR_NOOP("Mute cuica"), QT_TR_NOOP("Open cuica"), QT_TR_NOOP("Mute triangle"), QT_TR_NOOP("Open triangle")};
constexpr int kFirstDrum = 35;
constexpr int kDrumCount = static_cast<int>(sizeof kDrums / sizeof kDrums[0]);

const char* const kLevels[Engine::LevelCount] = {QT_TR_NOOP("Volume"), QT_TR_NOOP("Reverb"), QT_TR_NOOP("Chorus"),
                                                QT_TR_NOOP("Drums"), QT_TR_NOOP("Keys volume"), QT_TR_NOOP("Keys pan")};

// The sound controls, knobs 3 to 8 (same order as rt::audio::Synth::Control).
const char* const kControls[] = {QT_TR_NOOP("Brightness"), QT_TR_NOOP("Resonance"), QT_TR_NOOP("Attack"),
                                 QT_TR_NOOP("Release"),    QT_TR_NOOP("Wah speed"), QT_TR_NOOP("Wah depth")};
static_assert(sizeof kControls / sizeof kControls[0] == rt::audio::Synth::ControlCount, "one name per control");

// The four faders of the MiniLab, in order.
const Engine::Level kFaderLevels[4] = {Engine::Master, Engine::Reverb, Engine::Chorus, Engine::Drums};

QString pick(const char* source, bool forDisplay) {
    const QString t = SoundPanel::tr(source);
    if (!forDisplay || rt::device::readsOnOled(t.toStdString())) return t;
    return QString::fromUtf8(source);
}

} // namespace

QString SoundPanel::familyName(int category, bool forDisplay) {
    if (category < 0 || category >= rt::audio::kCategoryCount) return QString();
    return pick(kFamilies[category], forDisplay);
}

QString SoundPanel::sfzFamilyName(int family) {
    return family == rt::audio::Sound::kDrumKitCategory ? tr("Drum kit (pads)") : familyName(family);
}

QString SoundPanel::drumName(int note, bool forDisplay) {
    const int i = note - kFirstDrum;
    if (i < 0 || i >= kDrumCount) return QString::number(note);
    return pick(kDrums[i], forDisplay);
}

QString SoundPanel::controlName(int control, bool forDisplay) {
    if (control < 0 || control >= rt::audio::Synth::ControlCount) return QString();
    return pick(kControls[control], forDisplay);
}

QString SoundPanel::levelName(Engine::Level level, bool forDisplay) {
    if (level < 0 || level >= Engine::LevelCount) return QString();
    return pick(kLevels[level], forDisplay);
}

SoundPanel::SoundPanel(Engine* engine, QWidget* parent) : QWidget(parent), m_engine(engine) {
    auto* lay = new QVBoxLayout(this);
    lay->setContentsMargins(0, 0, 0, 0);
    auto* row = new QHBoxLayout;
    lay->addLayout(row, 1);

    // The sound of the keys
    m_soundBox = new QGroupBox;
    auto* sl = new QGridLayout(m_soundBox);
    m_name = new QLabel;
    QFont nf = m_name->font();
    if (nf.pointSizeF() > 0) nf.setPointSizeF(nf.pointSizeF() * 1.6);
    nf.setBold(true);
    m_name->setFont(nf);
    m_name->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_family = new QLabel;
    m_prev = new QPushButton;
    m_next = new QPushButton;
    m_nextFamily = new QPushButton;
    auto* buttons = new QHBoxLayout;
    buttons->addWidget(m_prev);
    buttons->addWidget(m_next);
    buttons->addWidget(m_nextFamily);
    buttons->addStretch(1);
    m_addTo = new QToolButton;
    m_addTo->setPopupMode(QToolButton::InstantPopup);
    m_addTo->setToolButtonStyle(Qt::ToolButtonTextOnly);
    auto* addMenu = new QMenu(m_addTo);
    m_addTo->setMenu(addMenu);
    connect(addMenu, &QMenu::aboutToShow, this, [this, addMenu] { fillAddMenu(addMenu, m_engine->currentSound()); });
    auto* buttons2 = new QHBoxLayout;
    buttons2->addWidget(m_addTo);
    buttons2->addStretch(1);
    m_tree = new QTreeWidget;
    m_tree->setHeaderHidden(true);
    m_tree->setColumnCount(1);
    m_tree->setUniformRowHeights(true);
    m_tree->setMinimumHeight(150);
    m_tree->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_tree, &QTreeWidget::customContextMenuRequested, this, &SoundPanel::soundMenu);
    // Above the sounds: which ones (every sound, or a list), and the search by number or name.
    m_listLabel = new QLabel;
    m_lists = new QComboBox;
    m_lists->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    m_lists->setMinimumContentsLength(16);
    m_listLabel->setBuddy(m_lists);
    m_listMenu = new QToolButton;
    m_listMenu->setPopupMode(QToolButton::InstantPopup);
    m_listMenu->setText(QStringLiteral("..."));
    auto* listsMenu = new QMenu(m_listMenu);
    m_listMenu->setMenu(listsMenu);
    connect(listsMenu, &QMenu::aboutToShow, this, [this, listsMenu] {
        listsMenu->clear();
        listsMenu->addAction(tr("&New list..."), this, [this] { newList(); });
        const bool one = m_engine->activeList() >= 0;
        listsMenu->addAction(tr("&Rename this list..."), this, &SoundPanel::renameList)->setEnabled(one);
        listsMenu->addAction(tr("Re&move this list"), this, &SoundPanel::removeList)->setEnabled(one);
    });
    m_search = new QLineEdit;
    m_search->setClearButtonEnabled(true);
    m_searchDelay = new QTimer(this);
    m_searchDelay->setSingleShot(true);
    m_searchDelay->setInterval(900);   // a number typed, then a pause: its sound is chosen
    connect(m_searchDelay, &QTimer::timeout, this, &SoundPanel::searchNow);
    connect(m_search, &QLineEdit::textChanged, this, [this] {
        rebuildList();
        m_searchDelay->start();
    });
    connect(m_search, &QLineEdit::returnPressed, this, [this] {
        m_searchDelay->stop();
        searchNow();
    });
    connect(m_lists, &QComboBox::activated, this, [this](int i) {
        m_engine->setActiveList(m_lists->itemData(i).toInt());
    });
    auto* listRow = new QHBoxLayout;
    listRow->addWidget(m_listLabel);
    listRow->addWidget(m_lists, 1);
    listRow->addWidget(m_listMenu);
    auto* right = new QVBoxLayout;
    right->addLayout(listRow);
    right->addWidget(m_search);
    right->addWidget(m_tree, 1);
    sl->addWidget(m_name, 0, 0);
    sl->addWidget(m_family, 1, 0);
    sl->addLayout(buttons, 2, 0);
    sl->addLayout(buttons2, 3, 0, Qt::AlignTop);
    sl->addLayout(right, 0, 1, 5, 1);
    sl->setRowStretch(4, 1);
    sl->setColumnStretch(0, 2);
    sl->setColumnStretch(1, 3);
    row->addWidget(m_soundBox, 3);

    // Drum kit and levels (the faders of the MiniLab)
    m_mixBox = new QGroupBox;
    auto* ml = new QGridLayout(m_mixBox);
    m_kitLabel = new QLabel;
    m_kits = new QComboBox;
    m_kitLabel->setBuddy(m_kits);
    ml->addWidget(m_kitLabel, 0, 0, 1, 4);
    ml->addWidget(m_kits, 1, 0, 1, 4);
    for (int i = 0; i < 4; ++i) {
        m_sliders[i] = new QSlider(Qt::Vertical);
        m_sliders[i]->setRange(0, 127);
        m_sliders[i]->setMinimumHeight(90);
        m_sliders[i]->setValue(m_engine->level(kFaderLevels[i]));
        m_sliderLabels[i] = new QLabel;
        m_sliderLabels[i]->setAlignment(Qt::AlignHCenter);
        m_sliderLabels[i]->setBuddy(m_sliders[i]);
        ml->addWidget(m_sliders[i], 2, i, Qt::AlignHCenter);
        ml->addWidget(m_sliderLabels[i], 3, i);
        connect(m_sliders[i], &QSlider::valueChanged, this, [this, i](int v) {
            if (!m_updating) m_engine->setLevel(kFaderLevels[i], v);
        });
    }
    ml->setRowStretch(2, 1);

    // Sound controls (knobs 3 to 8 of the MiniLab)
    m_controlBox = new QGroupBox;
    auto* cl = new QGridLayout(m_controlBox);
    for (int c = 0; c < rt::audio::Synth::ControlCount; ++c) {
        m_dials[c] = new QDial;
        m_dials[c]->setRange(0, 127);
        m_dials[c]->setNotchesVisible(true);
        m_dials[c]->setNotchTarget(16);
        m_dials[c]->setFixedSize(46, 46);
        m_dials[c]->setValue(m_engine->soundControl(c));
        m_dialLabels[c] = new QLabel;
        m_dialLabels[c]->setAlignment(Qt::AlignHCenter);
        m_dialLabels[c]->setBuddy(m_dials[c]);
        cl->addWidget(m_dials[c], 2 * (c / 3), c % 3, Qt::AlignHCenter);
        cl->addWidget(m_dialLabels[c], 2 * (c / 3) + 1, c % 3);
        connect(m_dials[c], &QDial::valueChanged, this, [this, c](int v) {
            if (!m_updating) m_engine->setSoundControl(c, v);
        });
    }
    m_resetControls = new QPushButton;
    cl->addWidget(m_resetControls, 4, 0, 1, 3);
    connect(m_resetControls, &QPushButton::clicked, m_engine, &Engine::resetSoundControls);
    connect(m_engine, &Engine::soundControlChanged, this, [this](int c, int v) {
        if (c < 0 || c >= rt::audio::Synth::ControlCount) return;
        m_updating = true;
        m_dials[c]->setValue(v);
        m_updating = false;
    });
    row->addWidget(m_controlBox, 1);
    row->addWidget(m_mixBox, 1);

    m_state = new QLabel;
    m_state->setWordWrap(true);
    m_state->setTextInteractionFlags(Qt::TextSelectableByMouse);
    lay->addWidget(m_state);

    connect(m_prev, &QPushButton::clicked, m_engine, [this] { m_engine->step(-1); });
    connect(m_next, &QPushButton::clicked, m_engine, [this] { m_engine->step(1); });
    connect(m_nextFamily, &QPushButton::clicked, m_engine, &Engine::nextCategory);
    connect(m_tree, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem* item, QTreeWidgetItem*) {
        if (m_updating || !item) return;
        const QVariant v = item->data(0, Qt::UserRole);
        if (v.isValid()) m_engine->selectSound(v.toInt());
    });
    connect(m_kits, &QComboBox::currentIndexChanged, this, [this](int i) {
        if (!m_updating && i >= 0) m_engine->selectKit(i);
    });
    connect(m_engine, &Engine::soundsLoaded, this, [this] {
        rebuildList();
        showKits();
    });
    connect(m_engine, &Engine::soundChanged, this, &SoundPanel::showSound);
    connect(m_engine, &Engine::soundListsChanged, this, [this] {
        showLists();
        rebuildList();
    });
    connect(m_engine, &Engine::keysSfzStatusChanged, this, [this] { showSound(m_engine->currentSound()); });
    connect(m_engine, &Engine::kitChanged, this, [this](int i) {
        m_updating = true;
        m_kits->setCurrentIndex(i);
        m_updating = false;
    });
    connect(m_engine, &Engine::levelChanged, this, [this](Engine::Level l, int v) {
        for (int i = 0; i < 4; ++i) {
            if (kFaderLevels[i] != l) continue;
            m_updating = true;
            m_sliders[i]->setValue(v);
            m_updating = false;
        }
    });
    connect(m_engine, &Engine::stateChanged, this, &SoundPanel::refreshState);

    retranslate();
}

void SoundPanel::changeEvent(QEvent* e) {
    if (e->type() == QEvent::LanguageChange) retranslate();
    QWidget::changeEvent(e);
}

void SoundPanel::retranslate() {
    m_soundBox->setTitle(tr("Sound of the keys"));
    m_mixBox->setTitle(tr("Drums and mix"));
    m_prev->setText(tr("Previous"));
    m_next->setText(tr("Next"));
    m_nextFamily->setText(tr("Next family"));
    m_prev->setToolTip(tr("Previous sound (main encoder of the MiniLab turned left)"));
    m_next->setToolTip(tr("Next sound (main encoder of the MiniLab turned right)"));
    m_nextFamily->setToolTip(tr("First sound of the next family (main encoder of the MiniLab pressed)"));
    m_tree->setAccessibleName(tr("Sounds"));
    m_listLabel->setText(tr("&Show:"));
    m_listMenu->setToolTip(tr("New list, rename, remove"));
    m_addTo->setText(tr("Add to a list"));
    m_addTo->setToolTip(tr("Puts this sound in one of your lists (favourites, a song...). When a list is shown, the "
                           "encoder of the keyboard and Previous / Next go through its sounds only."));
    m_search->setPlaceholderText(tr("Number or name of a sound"));
    m_search->setToolTip(tr("Type a number (274) and the sound is chosen; or part of a name, then Enter."));
    showLists();
    m_kitLabel->setText(tr("Drum kit of the &pads:"));
    for (int i = 0; i < 4; ++i) {
        m_sliderLabels[i]->setText(levelName(kFaderLevels[i]));
        m_sliders[i]->setAccessibleName(levelName(kFaderLevels[i]));
        m_sliders[i]->setToolTip(tr("Fader %1 of the MiniLab").arg(i + 1));
    }
    m_controlBox->setTitle(tr("Sound controls"));
    for (int c = 0; c < rt::audio::Synth::ControlCount; ++c) {
        m_dialLabels[c]->setText(controlName(c));
        m_dials[c]->setAccessibleName(controlName(c));
        m_dials[c]->setToolTip(tr("Knob %1 of the MiniLab").arg(c + 3));
    }
    m_resetControls->setText(tr("Reset"));
    m_resetControls->setToolTip(tr("Every sound control back to the sound as it is"));
    rebuildList();
    refreshState();
}

namespace {
constexpr int kPositionRole = Qt::UserRole + 1;   // a sound's place in the list shown (-1: not a list)

QString soundText(const std::vector<rt::audio::Sound>& sounds, int i) {
    QString text = QStringLiteral("%1  %2").arg(i + 1, 3, 10, QLatin1Char('0')).arg(QString::fromStdString(sounds[static_cast<size_t>(i)].name));
    if (sounds[static_cast<size_t>(i)].isSfz()) text += QStringLiteral("  (SFZ)");
    return text;
}
} // namespace

void SoundPanel::showLists() {
    QSignalBlocker block(m_lists);
    m_lists->clear();
    m_lists->addItem(tr("All the sounds"), -1);
    const auto& lists = m_engine->soundLists();
    for (int l = 0; l < static_cast<int>(lists.size()); ++l)
        m_lists->addItem(tr("%1 (%2)").arg(lists[static_cast<size_t>(l)].name).arg(static_cast<int>(lists[static_cast<size_t>(l)].sounds.size())), l);
    m_lists->setCurrentIndex(m_lists->findData(m_engine->activeList()));
}

// Three ways to show the sounds: the ones found (a search typed), the active list (its order), or every sound
// by family.
void SoundPanel::rebuildList() {
    m_updating = true;
    m_tree->clear();
    const auto& sounds = m_engine->sounds();
    const int count = static_cast<int>(sounds.size());
    const auto add = [&](QTreeWidgetItem* parent, int i, int position) {
        auto* item = parent ? new QTreeWidgetItem(parent) : new QTreeWidgetItem(m_tree);
        item->setText(0, soundText(sounds, i));
        item->setData(0, Qt::UserRole, i);
        item->setData(0, kPositionRole, position);
        if (sounds[static_cast<size_t>(i)].isSfz())
            item->setToolTip(0, QDir::toNativeSeparators(QFile::decodeName(sounds[static_cast<size_t>(i)].sfz.c_str())));
        return item;
    };
    const QString find = m_search->text().trimmed();
    const int list = m_engine->activeList();
    m_tree->setRootIsDecorated(find.isEmpty() && list < 0);
    if (!find.isEmpty()) {
        bool digits = true;
        for (QChar c : find) digits = digits && c.isDigit();
        for (int i = 0; i < count; ++i) {
            const bool match = digits ? QString::number(i + 1).startsWith(find) || QStringLiteral("%1").arg(i + 1, 3, 10, QLatin1Char('0')).startsWith(find)
                                      : QString::fromStdString(sounds[static_cast<size_t>(i)].name).contains(find, Qt::CaseInsensitive);
            if (!match) continue;
            QTreeWidgetItem* item = add(nullptr, i, -1);
            item->setText(0, item->text(0) + QStringLiteral("  - ") + familyName(sounds[static_cast<size_t>(i)].category()));
        }
        if (m_tree->topLevelItemCount() == 0) {
            auto* none = new QTreeWidgetItem(m_tree, QStringList(tr("No sound found")));
            none->setFlags(Qt::NoItemFlags);
        }
    } else if (list >= 0 && list < static_cast<int>(m_engine->soundLists().size())) {
        const auto& l = m_engine->soundLists()[static_cast<size_t>(list)].sounds;
        for (int k = 0; k < static_cast<int>(l.size()); ++k) {
            const auto it = std::find(sounds.begin(), sounds.end(), l[static_cast<size_t>(k)]);
            if (it == sounds.end()) {   // its SFZ file gone, or the bank changed: shown, to be removed
                auto* item = new QTreeWidgetItem(m_tree, QStringList(tr("%1 (not available)").arg(QString::fromStdString(l[static_cast<size_t>(k)].name))));
                item->setData(0, kPositionRole, k);
                item->setForeground(0, palette().color(QPalette::Disabled, QPalette::Text));
                continue;
            }
            QTreeWidgetItem* item = add(nullptr, static_cast<int>(it - sounds.begin()), k);
            item->setText(0, item->text(0) + QStringLiteral("  - ") + familyName(it->category()));
        }
        if (l.empty()) {
            auto* none = new QTreeWidgetItem(m_tree, QStringList(tr("This list is empty: right-click a sound of \"All the sounds\", or use \"Add to a list\".")));
            none->setFlags(Qt::NoItemFlags);
        }
    } else {
        QTreeWidgetItem* families[rt::audio::kCategoryCount] = {};
        for (int i = 0; i < count; ++i) {
            const int c = sounds[static_cast<size_t>(i)].category();
            if (c < 0 || c >= rt::audio::kCategoryCount) continue;
            if (!families[c]) {
                families[c] = new QTreeWidgetItem(m_tree, QStringList(familyName(c)));
                families[c]->setFlags(Qt::ItemIsEnabled);
            }
            add(families[c], i, -1);
        }
    }
    m_updating = false;
    showSound(m_engine->currentSound());
}

void SoundPanel::searchNow() {
    const QString find = m_search->text().trimmed();
    if (find.isEmpty()) return;
    bool isNumber = false;
    const int n = find.toInt(&isNumber);
    if (isNumber) {
        if (n >= 1 && n <= static_cast<int>(m_engine->sounds().size())) m_engine->selectSound(n - 1);
        return;
    }
    // A name: the first sound found.
    for (QTreeWidgetItemIterator it(m_tree); *it; ++it)
        if ((*it)->data(0, Qt::UserRole).isValid()) {
            m_engine->selectSound((*it)->data(0, Qt::UserRole).toInt());
            return;
        }
}

void SoundPanel::fillAddMenu(QMenu* menu, int sound) {
    menu->clear();
    const auto& lists = m_engine->soundLists();
    const bool ok = sound >= 0 && sound < static_cast<int>(m_engine->sounds().size());
    for (int l = 0; l < static_cast<int>(lists.size()); ++l) {
        QAction* a = menu->addAction(lists[static_cast<size_t>(l)].name);
        a->setCheckable(true);
        a->setChecked(ok && m_engine->inList(l, sound));
        a->setEnabled(ok);
        connect(a, &QAction::triggered, this, [this, l, sound](bool on) {
            if (on) {
                m_engine->addToList(l, sound);
                return;
            }
            const auto& now = m_engine->soundLists()[static_cast<size_t>(l)].sounds;
            const auto it = std::find(now.begin(), now.end(), m_engine->sounds()[static_cast<size_t>(sound)]);
            if (it != now.end()) m_engine->removeFromList(l, static_cast<int>(it - now.begin()));
        });
    }
    if (!lists.empty()) menu->addSeparator();
    menu->addAction(tr("New list..."), this, [this, sound] { newList(sound); })->setEnabled(ok || lists.empty());
}

void SoundPanel::soundMenu(const QPoint& pos) {
    QTreeWidgetItem* item = m_tree->itemAt(pos);
    if (!item) return;
    const QVariant soundData = item->data(0, Qt::UserRole);
    const int position = item->data(0, kPositionRole).isValid() ? item->data(0, kPositionRole).toInt() : -1;
    const int list = m_engine->activeList();
    QMenu menu;
    if (soundData.isValid()) {
        QMenu* add = menu.addMenu(tr("Add to a list"));
        fillAddMenu(add, soundData.toInt());
    }
    if (list >= 0 && position >= 0 && m_search->text().trimmed().isEmpty()) {
        const int size = static_cast<int>(m_engine->soundLists()[static_cast<size_t>(list)].sounds.size());
        menu.addSeparator();
        menu.addAction(tr("Move up"), this, [this, list, position] { m_engine->moveInList(list, position, -1); })->setEnabled(position > 0);
        menu.addAction(tr("Move down"), this, [this, list, position] { m_engine->moveInList(list, position, 1); })->setEnabled(position + 1 < size);
        menu.addAction(tr("Remove from this list"), this, [this, list, position] { m_engine->removeFromList(list, position); });
    }
    if (!menu.isEmpty()) menu.exec(m_tree->viewport()->mapToGlobal(pos));
}

void SoundPanel::newList(int sound) {
    bool ok = false;
    const int n = static_cast<int>(m_engine->soundLists().size()) + 1;
    const QString name = QInputDialog::getText(this, tr("New list"), tr("Name of the list (favourites, a song...):"), QLineEdit::Normal,
                                               n == 1 ? tr("Favourites") : tr("My sounds %1").arg(n), &ok);
    if (!ok || name.trimmed().isEmpty()) return;
    const int list = m_engine->addSoundList(name);   // shown at once
    if (list >= 0 && sound >= 0) m_engine->addToList(list, sound);
}

void SoundPanel::renameList() {
    const int list = m_engine->activeList();
    if (list < 0) return;
    bool ok = false;
    const QString name = QInputDialog::getText(this, tr("Rename the list"), tr("Name of the list:"), QLineEdit::Normal,
                                               m_engine->soundLists()[static_cast<size_t>(list)].name, &ok);
    if (ok) m_engine->renameSoundList(list, name);
}

void SoundPanel::removeList() {
    const int list = m_engine->activeList();
    if (list < 0) return;
    if (!Dialogs::confirm(this, tr("Remove the list"),
                          tr("Remove the list \"%1\"? Its sounds stay in the bank.").arg(m_engine->soundLists()[static_cast<size_t>(list)].name),
                          tr("Remove")))
        return;
    m_engine->removeSoundList(list);
}

void SoundPanel::showSound(int index) {
    const auto& sounds = m_engine->sounds();
    const bool ok = index >= 0 && index < static_cast<int>(sounds.size());
    m_name->setText(ok ? QString::fromStdString(sounds[index].name) : tr("No sound"));
    QString family = ok ? tr("%1 - sound %2 of %3").arg(familyName(sounds[index].category())).arg(index + 1).arg(static_cast<int>(sounds.size()))
                        : QString();
    // An SFZ instrument: loading, or not readable (its file moved?).
    if (ok && sounds[index].isSfz()) {
        const int st = m_engine->keysSfzStatus();
        if (st == static_cast<int>(rt::audio::SfzSynth::Status::Loading)) family += QStringLiteral(" - ") + tr("loading...");
        else if (st == static_cast<int>(rt::audio::SfzSynth::Status::Failed)) family += QStringLiteral(" - ") + tr("could not be read");
    }
    m_family->setText(family);
    m_family->setToolTip(ok && sounds[index].isSfz() ? QDir::toNativeSeparators(QFile::decodeName(sounds[index].sfz.c_str())) : QString());
    m_prev->setEnabled(ok);
    m_next->setEnabled(ok);
    m_nextFamily->setEnabled(ok);
    if (!ok) return;
    // The sound shown in the list, its family opened.
    m_updating = true;
    m_tree->setCurrentItem(nullptr);
    for (QTreeWidgetItemIterator it(m_tree); *it; ++it) {
        QTreeWidgetItem* item = *it;
        if (!item->data(0, Qt::UserRole).isValid() || item->data(0, Qt::UserRole).toInt() != index) continue;
        if (item->parent()) item->parent()->setExpanded(true);
        m_tree->setCurrentItem(item);
        m_tree->scrollToItem(item);
        break;
    }
    m_updating = false;
}

void SoundPanel::showKits() {
    m_updating = true;
    m_kits->clear();
    for (const auto& kit : m_engine->drumKits())
        m_kits->addItem(QString::fromStdString(kit.name) + (kit.isSfz() ? QStringLiteral("  (SFZ)") : QString()));
    m_kits->setCurrentIndex(m_engine->currentKit());
    m_kits->setEnabled(m_kits->count() > 0);
    m_updating = false;
}

void SoundPanel::refreshState() {
    QString text;
    switch (m_engine->state()) {
    case Engine::State::Off:
        text = tr("Sound: starting...");
        break;
    case Engine::State::NoBank:
        text = tr("No sound bank found: reinstall Ritournelle (or set the RITOURNELLE_SOUNDS variable to a folder "
                  "of .sf2 files).");
        break;
    case Engine::State::BankError:
        text = tr("The sound bank %1 cannot be read: %2").arg(m_engine->bankPath(), m_engine->detail());
        break;
    case Engine::State::NoDevice:
        text = tr("No sound output found: plug in headphones or speakers. Ritournelle tries again every few seconds.");
        break;
    case Engine::State::DeviceError:
        text = tr("The sound output cannot be used (%1). Close the programs that may hold it; Ritournelle tries "
                  "again every few seconds.").arg(m_engine->detail());
        break;
    case Engine::State::Ready:
        text = tr("Sound: %1 (%2), %3 kHz, latency about %4 ms.")
                   .arg(m_engine->deviceName(), m_engine->apiName())
                   .arg(m_engine->sampleRate() / 1000.0, 0, 'g', 3)
                   .arg(qRound(m_engine->latencyMs()));
        break;
    }
    m_state->setText(text);
    m_state->setAccessibleName(text);
}
