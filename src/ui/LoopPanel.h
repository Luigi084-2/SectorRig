// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <QString>
#include <QWidget>

#include "audio/Engine.h"

class QCheckBox;
class QComboBox;
class QGroupBox;
class QLabel;
class QPushButton;
class QSpinBox;
class QTimer;
class TrackView;
class VuMeter;

// The loop: Rec, Play / Stop, Undo and Clear (also on the MiniLab: Shift + Pads 4 to 7), free or in bars
// (tempo, number of bars, metronome), its layers as coloured tracks with the play head, and the output meter.
class LoopPanel : public QWidget {
    Q_OBJECT
public:
    explicit LoopPanel(rt::audio::Engine* engine, QWidget* parent = nullptr);

    // A short line for the MiniLab's display on the state of the loop (forDisplay: English when the
    // translation cannot be shown there).
    static QString stateLine(const rt::audio::Looper& looper, bool forDisplay);
    // Asks, then clears the loop (also from the menu).
    void askClear();
    // Recording what is played (keys, pads, loop) to write it as a file afterwards.
    void toggleTake();
    void exportTake();
    void exportLoop();
    // Blocks of the layers along the loop (also from the Loop menu): the selected block copied, pasted after
    // the copied one (Ctrl+C / Ctrl+V), duplicated a number of times, removed.
    void copySelection();
    void paste();
    void duplicateSelection();
    void removeSelection();

protected:
    void changeEvent(QEvent* e) override;

private:
    void retranslate();
    void refresh();
    void tick();
    void gridEdited();

    rt::audio::Engine* m_engine;
    QGroupBox* m_box = nullptr;
    QPushButton* m_record = nullptr;
    QPushButton* m_play = nullptr;
    QPushButton* m_undo = nullptr;
    QPushButton* m_clear = nullptr;
    QLabel* m_modeLabel = nullptr;
    QComboBox* m_mode = nullptr;
    QLabel* m_tempoLabel = nullptr;
    QSpinBox* m_tempo = nullptr;
    QComboBox* m_bars = nullptr;
    QCheckBox* m_metronome = nullptr;
    QCheckBox* m_together = nullptr;
    QLabel* m_state = nullptr;
    TrackView* m_tracks = nullptr;
    VuMeter* m_meter = nullptr;
    QTimer* m_timer = nullptr;
    bool m_updating = false;
    QGroupBox* m_takeBox = nullptr;
    QPushButton* m_take = nullptr;
    QLabel* m_takeTime = nullptr;
    QPushButton* m_exportTake = nullptr;
    QPushButton* m_exportLoop = nullptr;
    void refreshTake();
    void duplicate(int layer, int clip);
    void editMix(int layer);
    int m_copyChannel = -1;   // the copied block: its layer's channel and where it starts
    int m_copyUnit = -1;
};
