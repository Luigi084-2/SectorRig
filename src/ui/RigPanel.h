// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <QTimer>
#include <QWidget>
#include <vector>

#include "audio/Engine.h"

class RigView;

// The page of an instrument that is plugged in or sung (guitar, bass, voice): the input of the sound card, the tuner,
// its own rig (RigView) with only the equipment made for it, its presets, its recording.
class RigPanel : public QWidget {
    Q_OBJECT
public:
    RigPanel(rt::audio::Engine* engine, rt::rig::Instrument instrument, QWidget* parent = nullptr);
    void activate();                        // its page is shown: the input goes through its rig
    void stopRecording();
    bool recording() const { return m_mine && m_engine->rigRecording(); }
    static QString instrumentName(rt::rig::Instrument i);
    static int factoryPresets(rt::rig::Instrument i);
    void loadPreset(int factory);
    class AudioLoopPanel* loop() const { return m_loop; }

signals:
    void recorded();                        // a recording was put in the arrangement
    void loopSent();                        // the loop was put in the arrangement
    void changed();                         // something a project keeps

protected:
    void changeEvent(QEvent* e) override;
    void showEvent(QShowEvent* e) override;

private:
    void retranslate();
    void fillInputs();
    void fillPresets();
    void fillAddMenu();
    void applyInput();
    void showState();
    void toggleRecording();
    void measureDelay();
    void beginPass();                       // one take: played along, from a bar before when only a part is wanted
    void endPass(bool stopped);
    void fillTargets();
    void showPart();                        // the bars chosen, as the arrangement has them
    void partEdited();
    void savePreset();
    void removePreset();
    void openPreset(int index);
    void tick();
    QString presetsFolder() const;
    QString key(const char* name) const;    // of a setting of this instrument

    rt::audio::Engine* m_engine;
    rt::rig::Instrument m_instrument;
    bool m_asioInputs = false;
    bool m_mine = false;                    // the recording under way was started here
    RigView* m_view;
    class QScrollArea* m_scroll;
    class QCheckBox *m_on, *m_along, *m_count, *m_punch, *m_again;
    class QSpinBox *m_firstBar, *m_lastBar;
    class QLabel *m_ontoLabel, *m_toLabel;
    class QComboBox* m_onto;                // the track that gets the take
    class AudioLoopPanel* m_loop;
    class QPushButton* m_tunerButton = nullptr;
    class TunerView* m_tuner = nullptr;      // guitar and bass
    void showTuner(bool on);
    void route();                            // silent while tuning, if so wished
    class QComboBox *m_device, *m_channel, *m_presets;
    class QSlider* m_gain;
    class QLabel *m_gainLabel, *m_state, *m_note, *m_presetLabel;
    class QProgressBar* m_level;
    class QToolButton *m_add, *m_save;
    class QPushButton *m_arrange, *m_record;
    class QMenu* m_addMenu;
    class QToolButton* m_timing;            // measures the delay of the sound card
    class QAction *m_saveAs, *m_delete;
    QTimer m_timer;
    std::vector<float> m_tune;
    int m_ticks = 0;
    double m_shownLevel = 0;
    QString m_message, m_file;
    bool m_counted = false;                         // a bar of metronome before it
    qint64 m_startedAt = 0, m_from = 0, m_to = 0;   // what the take is for, along the arrangement
    int m_track = 0;                        // chosen in m_onto when it began
    int m_pass = 0;                         // takes made in a row
    bool m_waiting = false;                 // between two takes
    bool m_first = true, m_filling = false;
};
