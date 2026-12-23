// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <QTimer>
#include <QWidget>
#include <vector>

#include "audio/Engine.h"

class QComboBox;
class QLabel;
class QProgressBar;
class QPushButton;
class QTreeWidget;
class QTreeWidgetItem;

// Everything recorded on the pages of the instruments, on the page where it is mixed: to listen to, to drag onto a
// track, to put back where it was played. Also what earlier sessions left on the disk, and the two loops.
class TakesPanel : public QWidget {
    Q_OBJECT
public:
    explicit TakesPanel(rt::audio::Engine* engine, QWidget* parent = nullptr);
    void refresh();
    void drop(const QString& key, int track, qint64 at);      // KEY: what a line dragged carries

signals:
    void changed();                       // something a project keeps
    void keyboardLoopWanted();

protected:
    void changeEvent(QEvent* e) override;
    void showEvent(QShowEvent* e) override;
    void hideEvent(QHideEvent* e) override;

private:
    void retranslate();
    void showButtons();
    QTreeWidgetItem* chosen() const;      // a take, or null
    int takeId(const QString& key);       // in the project; brings one from the disk in it
    void place(bool whereItWasPlayed);
    void listen();
    void menu(QPoint at);
    void sendLoop();

    rt::audio::Engine* m_engine;
    QComboBox* m_from;
    QTreeWidget* m_list;
    QLabel *m_title, *m_empty;
    QProgressBar* m_progress;
    QPushButton *m_listen, *m_here, *m_back, *m_loop, *m_keysLoop;
    std::vector<rt::arrange::Take> m_others;
    QTimer m_timer;
};
