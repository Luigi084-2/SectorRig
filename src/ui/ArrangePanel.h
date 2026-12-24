// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <QTimer>
#include <QWidget>
#include <atomic>
#include <functional>
#include <vector>

#include "audio/Engine.h"

class Knob;
class QCheckBox;
class QDoubleSpinBox;
class QLabel;
class QMenu;
class QPushButton;
class QSlider;
class QSpinBox;
class QToolButton;
class FxWindow;
class MixHand;
class TakesPanel;
class TimelineView;
class VuMeter;

// The page of the arrangements: the tracks along the time, and the mixing desk under them, up to the master.
class ArrangePanel : public QWidget {
    Q_OBJECT
public:
    explicit ArrangePanel(rt::audio::Engine* engine, QWidget* parent = nullptr);
    QMenu* menu() const { return m_menu; }        // shown in the menu bar with this page
    void importFiles(const QStringList& files);
    static bool canImport(const QString& path);

signals:
    void changed();
    void keyboardLoopWanted();

protected:
    void changeEvent(QEvent* e) override;
    void hideEvent(QHideEvent* e) override;
    void dragEnterEvent(QDragEnterEvent* e) override;
    void dropEvent(QDropEvent* e) override;

private:
    struct Channel {
        int track = 0;
        QWidget* box = nullptr;
        VuMeter* meter = nullptr;
        bool moves = false;                       // it has automation
        std::function<void()> show;               // its knobs, as the engine has them
    };
    void retranslate();
    void rebuild();                               // the channels of the desk
    Channel makeChannel(const rt::arrange::Track& t);
    void makeMaster();
    void showState();
    void tick();
    void edited();
    void gridEdited();
    void cycleEdited();
    void rename(int track);
    void correctPitch(int track, int clip);
    void removeTrack(int track);
    void askImport();
    void exportMix();
    void exportStems();
    // WORK on a thread of its own, behind a window with its progress. False: cancelled.
    bool work(const QString& title, const std::function<void(std::atomic<double>&, std::atomic<bool>&)>& what);
    void groupMenu(int track, QMenu* menu);

    rt::audio::Engine* m_engine;
    rt::arrange::Arrange& m_arrange;
    TimelineView* m_view;
    QMenu* m_menu;
    TakesPanel* m_takes;
    MixHand* m_hand;
    FxWindow* m_fx;
    QPushButton* m_write;
    QPushButton *m_play, *m_start, *m_export, *m_showTakes;
    QToolButton *m_zoomIn, *m_zoomOut, *m_zoomFit;
    QCheckBox *m_click, *m_snap, *m_cycle;
    QLabel *m_time, *m_tempoLabel, *m_loudness, *m_masterName;
    QDoubleSpinBox* m_tempo;
    QSpinBox* m_beats;
    QWidget *m_desk, *m_masterBox;
    VuMeter* m_masterMeter;
    std::vector<Knob*> m_masterKnobs;
    QSlider* m_masterFader;
    std::vector<Channel> m_channels;
    class QAction *m_actPlay, *m_actStart, *m_actSplit, *m_actDuplicate, *m_actRemove, *m_actUndo, *m_actRedo, *m_actFollow, *m_actImport, *m_actExport, *m_actStems, *m_actGroup;
    std::vector<int> m_built;                     // the tracks the desk shows, in order
    QTimer m_timer;
    bool m_filling = false;
};
