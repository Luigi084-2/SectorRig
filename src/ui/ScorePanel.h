// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <QSet>
#include <QWidget>
#include <memory>

#include "audio/Engine.h"
#include "score/ScoreFiles.h"

class FallingView;
class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QSpinBox;
class QStackedWidget;
class QTimer;
class StaffView;

// The pieces: a list (shipped public-domain pieces by level, and the user's own), each played with the sound
// of the keys or silently, shown as a score or as falling notes, with the keys to play lit. Importing is
// a button or a file dropped on the window; imported pieces stay through updates.
class ScorePanel : public QWidget {
    Q_OBJECT
public:
    explicit ScorePanel(rt::audio::Engine* engine, QWidget* parent = nullptr);
    void playOrStop();       // pause and play again from there (the space bar, on this tab)
    bool hasScore() const { return m_score != nullptr; }
    void importFiles(const QStringList& paths);   // checked, copied, then the last one is shown
    void askImport();                            // the file dialog
    void importFolder(const QString& folder);    // every piece in it and its sub-folders, with a progress
    void askImportFolder();                      // the folder dialog
    void setShowNames(bool on);
    static bool canImport(const QString& path);
    static QString genreName(const QString& key);   // translated, or the key itself
    void openFreeLibraries();

signals:
    void guideChanged(const QSet<int>& keys);    // the keys to play now (for the MiniLab drawn)

protected:
    void changeEvent(QEvent* e) override;
    void dragEnterEvent(QDragEnterEvent* e) override;
    void dropEvent(QDropEvent* e) override;

private:
    void retranslate();
    void reloadList(const QString& select = QString());   // the list from m_entries, filtered
    void refreshList(const QString& select = QString());  // m_entries read again from the disk, then the list
    void showMine(const QString& select);                 // after an import: the user's pieces shown
    void choose(const QString& path);
    void seek(double beat);
    void tick();
    void removeCurrent();
    void saveSettings();

    rt::audio::Engine* m_engine;
    QList<rt::score::ScoreFiles::Entry> m_entries;
    std::unique_ptr<rt::score::Score> m_score;
    QString m_path;
    double m_beat = 0;
    double m_shownBeat = -1;
    QSet<int> m_guide;

    QLabel* m_levelLabel = nullptr;
    QComboBox* m_level = nullptr;
    QLabel* m_genreLabel = nullptr;
    QComboBox* m_genre = nullptr;
    QLineEdit* m_search = nullptr;
    QPushButton* m_libraries = nullptr;
    void listMenu(const QPoint& pos);
    QListWidget* m_list = nullptr;
    QPushButton* m_import = nullptr;
    QPushButton* m_importFolder = nullptr;
    QTimer* m_searchDelay = nullptr;
    bool m_stale = true;   // m_entries to read again
    QPushButton* m_remove = nullptr;
    QLabel* m_title = nullptr;
    QPushButton* m_play = nullptr;
    QPushButton* m_rewind = nullptr;
    QCheckBox* m_hear = nullptr;
    QCheckBox* m_countIn = nullptr;
    QLabel* m_tempoLabel = nullptr;
    QSpinBox* m_tempo = nullptr;
    QComboBox* m_view = nullptr;
    QLabel* m_where = nullptr;
    QStackedWidget* m_stack = nullptr;
    StaffView* m_staff = nullptr;
    FallingView* m_falling = nullptr;
    QTimer* m_timer = nullptr;
    bool m_updating = false;
};
