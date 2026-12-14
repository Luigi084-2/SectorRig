// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <QString>
#include <QWidget>

#include "audio/Engine.h"

class QComboBox;
class QDial;
class QGroupBox;
class QLabel;
class QLineEdit;
class QMenu;
class QPushButton;
class QTimer;
class QToolButton;
class QSlider;
class QTreeWidget;
class QTreeWidgetItem;

// The sounds: the one the keys play (with every sound of the bank, by family, to choose with the mouse
// or the arrow keys; or the sounds of a list the person made; or those found by their number or name), the
// drum kit of the pads, the levels the faders set, and the state of the sound
// output. Everything here follows the engine, whoever changes it (this panel or the MiniLab).
class SoundPanel : public QWidget {
    Q_OBJECT
public:
    explicit SoundPanel(rt::audio::Engine* engine, QWidget* parent = nullptr);

    // Names in the language of the interface. With forDisplay, the English name when the translation
    // cannot be written on the MiniLab's display (ASCII only, see OledText.h).
    static QString familyName(int category, bool forDisplay = false);
    // The family of an SFZ instrument, as chosen in the SFZ windows (a drum kit: "Drum kit (pads)").
    static QString sfzFamilyName(int family);
    static QString drumName(int note, bool forDisplay = false);
    static QString levelName(rt::audio::Engine::Level level, bool forDisplay = false);
    static QString controlName(int control, bool forDisplay = false);   // a sound control (knobs 3 to 8)

protected:
    void changeEvent(QEvent* e) override;

private:
    void retranslate();
    void rebuildList();
    void showLists();
    void showSound(int index);
    void soundMenu(const QPoint& pos);            // the list's context menu
    void fillAddMenu(QMenu* menu, int sound);     // "Add to a list": the lists, and a new one
    void newList(int sound = -1);                 // asks its name; SOUND added to it
    void renameList();
    void removeList();
    void searchNow();                             // the typed number's sound chosen
    void showKits();
    void refreshState();

    rt::audio::Engine* m_engine;
    QGroupBox* m_soundBox = nullptr;
    QGroupBox* m_mixBox = nullptr;
    QLabel* m_name = nullptr;
    QLabel* m_family = nullptr;
    QPushButton* m_prev = nullptr;
    QPushButton* m_next = nullptr;
    QPushButton* m_nextFamily = nullptr;
    QTreeWidget* m_tree = nullptr;
    QLabel* m_listLabel = nullptr;
    QComboBox* m_lists = nullptr;                 // every sound, or one of the lists
    QToolButton* m_listMenu = nullptr;            // new list, rename, remove
    QToolButton* m_addTo = nullptr;               // the current sound added to a list
    QLineEdit* m_search = nullptr;                // a number or a name
    QTimer* m_searchDelay = nullptr;
    QLabel* m_kitLabel = nullptr;
    QComboBox* m_kits = nullptr;
    QSlider* m_sliders[4] = {};
    QLabel* m_sliderLabels[4] = {};
    QGroupBox* m_controlBox = nullptr;
    QDial* m_dials[rt::audio::Synth::ControlCount] = {};
    QLabel* m_dialLabels[rt::audio::Synth::ControlCount] = {};
    QPushButton* m_resetControls = nullptr;
    QLabel* m_state = nullptr;
    bool m_updating = false;
};
