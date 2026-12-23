// SPDX-License-Identifier: GPL-3.0-or-later
#include "Dialogs.h"

#include <algorithm>
#include <thread>

#include <QDialog>
#include <QDialogButtonBox>
#include <QEventLoop>
#include <QLabel>
#include <QMessageBox>
#include <QProgressDialog>
#include <QPushButton>
#include <QSpinBox>
#include <QTimer>
#include <QVBoxLayout>

namespace {
void show(QWidget* parent, QMessageBox::Icon icon, const QString& title, const QString& text, const QString& ok) {
    QMessageBox box(icon, title, text, QMessageBox::NoButton, parent);
    box.setTextFormat(Qt::PlainText);
    QPushButton* b = box.addButton(ok, QMessageBox::AcceptRole);
    box.setDefaultButton(b);
    box.setEscapeButton(b);
    box.exec();
}
} // namespace

void Dialogs::information(QWidget* parent, const QString& title, const QString& text) {
    show(parent, QMessageBox::Information, title, text, tr("OK"));
}

void Dialogs::warning(QWidget* parent, const QString& title, const QString& text) {
    show(parent, QMessageBox::Warning, title, text, tr("OK"));
}

bool Dialogs::confirm(QWidget* parent, const QString& title, const QString& text, const QString& yes) {
    QMessageBox box(QMessageBox::Question, title, text, QMessageBox::NoButton, parent);
    box.setTextFormat(Qt::PlainText);
    QPushButton* y = box.addButton(yes, QMessageBox::AcceptRole);
    QPushButton* n = box.addButton(tr("Cancel"), QMessageBox::RejectRole);
    box.setDefaultButton(n);
    box.setEscapeButton(n);
    box.exec();
    return box.clickedButton() == y;
}

bool Dialogs::askNumber(QWidget* parent, const QString& title, const QString& label, int& value, int min, int max) {
    QDialog d(parent);
    d.setWindowTitle(title);
    auto* lay = new QVBoxLayout(&d);
    auto* text = new QLabel(label);
    text->setWordWrap(true);
    auto* spin = new QSpinBox;
    spin->setRange(min, max);
    spin->setValue(std::clamp(value, min, max));
    text->setBuddy(spin);
    lay->addWidget(text);
    lay->addWidget(spin);
    auto* buttons = new QDialogButtonBox;
    QPushButton* ok = buttons->addButton(tr("OK"), QDialogButtonBox::AcceptRole);
    buttons->addButton(tr("Cancel"), QDialogButtonBox::RejectRole);
    ok->setDefault(true);
    lay->addWidget(buttons);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &d, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &d, &QDialog::reject);
    spin->selectAll();
    if (d.exec() != QDialog::Accepted) return false;
    value = spin->value();
    return true;
}

// The window is modal: nothing changes meanwhile.
bool Dialogs::work(QWidget* parent, const QString& title, const QString& label, const std::function<void(std::atomic<double>&, std::atomic<bool>&)>& what) {
    std::atomic<double> progress{0};
    std::atomic<bool> cancel{false}, done{false};
    std::thread worker([&] { what(progress, cancel); done.store(true); });
    QProgressDialog window(label, tr("Cancel"), 0, 1000, parent);
    window.setWindowTitle(title);
    window.setWindowModality(Qt::ApplicationModal);
    window.setAutoReset(false);
    window.setAutoClose(false);
    window.show();
    QEventLoop wait;
    QTimer poll;
    QObject::connect(&poll, &QTimer::timeout, &wait, [&] {
        if (done.load()) return wait.quit();
        if (window.wasCanceled()) cancel.store(true);
        else window.setValue(std::min(999, static_cast<int>(progress.load() * 1000)));
    });
    poll.start(50);
    wait.exec();
    poll.stop();
    worker.join();
    return !cancel.load();
}
