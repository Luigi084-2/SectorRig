// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <QIcon>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <QWidget>
#include <atomic>
#include <functional>
#include <string>
#include <vector>

#include "audio/AlbumStudio.h"
#include "audio/Engine.h"

class AlbumView;
class FxWindow;
class MixHand;
class QAction;
class QComboBox;
class QDoubleSpinBox;
class QGroupBox;
class QLabel;
class QLineEdit;
class QMenu;
class QPushButton;
class QSlider;
class QTableWidget;
class QToolButton;
class VuMeter;

// The page of the album: the finished mixes in their order, one mastering for all, and the files to give out.
class AlbumPanel : public QWidget {
    Q_OBJECT
public:
    explicit AlbumPanel(rt::audio::Engine* engine, QWidget* parent = nullptr);
    QMenu* menu() const { return m_menu; }
    void addFiles(const QStringList& files);
    // The arrangement of the project open now, as it is mixed. The same project again: in place of its earlier mix.
    void addMix(const QString& projectPath);

signals:
    void mixWanted();                              // MainWindow knows which project is open

protected:
    void changeEvent(QEvent* e) override;
    void showEvent(QShowEvent* e) override;
    void hideEvent(QHideEvent* e) override;
    void dragEnterEvent(QDragEnterEvent* e) override;
    void dropEvent(QDropEvent* e) override;

private:
    QWidget* makeSongs();
    QWidget* makeMastering();
    void retranslate();
    void refresh();                                // everything, as the album is
    void showSong();                               // the fields of the song chosen
    void showLevels();
    void showCurves();
    void tick();
    void fillPresets();
    void applyPreset(int index);
    int chosen() const { return m_chosen; }
    void choose(int id);
    void changeSong(const std::function<void(rt::arrange::Song&)>& what);
    void go(int delta);
    void removeSong();
    void askFiles();
    void askReference();
    void askCover();
    void askOpen();
    void askSaveAs();
    void continueIsrc();
    void exportAlbum();

    rt::audio::Engine* m_engine;
    rt::audio::AlbumStudio& m_studio;
    rt::arrange::Album& m_album;
    int m_chosen = 0;
    bool m_filling = false;
    QMenu* m_menu;
    MixHand* m_hand;
    FxWindow* m_fx;
    AlbumView* m_view;
    VuMeter* m_meter;
    QLabel *m_time, *m_state, *m_now;
    QPushButton *m_play, *m_start, *m_export, *m_hearMaster, *m_hearBefore, *m_hearReference;
    QTableWidget* m_table;
    QPushButton *m_addMix, *m_addFiles;
    QToolButton *m_up, *m_down, *m_remove;
    QGroupBox *m_songBox, *m_albumBox;
    QLineEdit *m_title, *m_artist, *m_isrc, *m_albumTitle, *m_albumArtist, *m_year, *m_genre;
    QDoubleSpinBox *m_gap, *m_level, *m_fadeIn, *m_fadeOut;
    QPushButton *m_cover, *m_isrcNext;
    std::vector<std::pair<QLabel*, const char*>> m_labels;     // with their text to translate
    QComboBox *m_preset, *m_target, *m_ceiling;
    QSlider* m_keep;
    QLabel* m_keepValue;
    QPushButton* m_reference;
    QToolButton* m_noReference;
    QAction *m_actPlay, *m_actStart, *m_actNext, *m_actBefore, *m_actMix, *m_actFiles, *m_actExport, *m_actNew, *m_actOpen, *m_actSaveAs;
    QTimer m_timer;
};
