// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <QStringList>
#include <QTimer>
#include <QWidget>
#include <string>
#include <utility>
#include <vector>

#include "audio/Engine.h"
#include "audio/VinylStudio.h"

class QAction;
class QButtonGroup;
class QCheckBox;
class QComboBox;
class QGroupBox;
class QHBoxLayout;
class QLabel;
class QLineEdit;
class QMenu;
class QPushButton;
class QScrollBar;
class QSpinBox;
class QTableWidget;
class QToolButton;
class VinylView;
class VuMeter;

// The page of the vinyls: each side recorded, cut in songs, cleaned, then written to files with their titles.
class VinylPanel : public QWidget {
    Q_OBJECT
public:
    explicit VinylPanel(rt::audio::Engine* engine, QWidget* parent = nullptr);
    QMenu* menu() const { return m_menu; }
    void addFiles(const QStringList& files);
    void refresh();
    bool mayLeave();                               // false: a side is being recorded, and goes on

protected:
    void changeEvent(QEvent* e) override;
    void showEvent(QShowEvent* e) override;
    void hideEvent(QHideEvent* e) override;

private:
    QWidget* makeSongs();
    QWidget* makeRecording();
    void retranslate();
    void tick();
    void fillInputs();
    void applyInput();
    void record();
    void showAdvice(float peak);
    void pasteTitles();
    void askCover();
    void askFiles();
    void askOpen();
    void exportDisc();
    void scrollBar();
    const rt::audio::VinylStudio::Side* side() const { return m_studio.side(m_studio.current()); }

    rt::audio::Engine* m_engine;
    rt::audio::VinylStudio& m_studio;
    int m_chosen = 0;
    bool m_filling = false, m_asioInputs = false;
    QMenu* m_menu;
    VinylView* m_view;
    QScrollBar* m_scroll;
    VuMeter* m_meter;
    QLabel *m_time, *m_state, *m_advice, *m_repaired;
    QPushButton *m_start, *m_play, *m_hearClean, *m_hearRaw, *m_export, *m_record;
    QHBoxLayout* m_sideRow;
    QButtonGroup* m_sideButtons;
    QToolButton *m_earlier, *m_later, *m_removeSide;
    QPushButton *m_addFile, *m_paste, *m_cut, *m_join, *m_find;
    QToolButton* m_removeTrack;
    QSpinBox* m_count;
    QTableWidget* m_table;
    QGroupBox *m_discBox, *m_recordBox, *m_cleanBox;
    QLineEdit *m_title, *m_artist, *m_year, *m_genre;
    QPushButton* m_cover;
    QCheckBox *m_on, *m_through, *m_auto, *m_rumble, *m_full;
    QComboBox *m_device, *m_clicks;
    std::vector<std::pair<QLabel*, const char*>> m_labels;
    QAction *m_actPlay, *m_actStart, *m_actRecord, *m_actCut, *m_actUndo, *m_actPaste, *m_actFiles, *m_actExport, *m_actNew, *m_actOpen;
    std::vector<float> m_live;
    float m_top = 0;                               // the highest that came in lately
    int m_silent = 0;
    QTimer m_timer;
};
