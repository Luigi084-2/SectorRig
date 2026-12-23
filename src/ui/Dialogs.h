// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <QCoreApplication>
#include <QString>
#include <atomic>
#include <functional>

class QWidget;

// Message boxes whose buttons are translated by SectorRig itself (Qt's standard buttons would stay in
// English: Qt's own translations are not shipped).
class Dialogs {
    Q_DECLARE_TR_FUNCTIONS(Dialogs)
public:
    static void information(QWidget* parent, const QString& title, const QString& text);
    static void warning(QWidget* parent, const QString& title, const QString& text);
    // A question with two answers: yes (the given text) or Cancel. True for yes.
    static bool confirm(QWidget* parent, const QString& title, const QString& text, const QString& yes);
    // A whole number between min and max; false when cancelled.
    static bool askNumber(QWidget* parent, const QString& title, const QString& label, int& value, int min, int max);
    // WHAT on a thread of its own, behind a window with its progress (0 to 1). False: cancelled.
    static bool work(QWidget* parent, const QString& title, const QString& label, const std::function<void(std::atomic<double>&, std::atomic<bool>&)>& what);
};
