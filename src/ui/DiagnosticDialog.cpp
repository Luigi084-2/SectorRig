// SPDX-License-Identifier: GPL-3.0-or-later
#include "DiagnosticDialog.h"

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QDateTime>
#include <QDir>
#include <QEvent>
#include <QFile>
#include <QFileDialog>
#include <QFontDatabase>
#include <QHBoxLayout>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QStandardPaths>
#include <QSysInfo>
#include <QTimer>
#include <QVBoxLayout>

#include "Dialogs.h"
#include "core/Version.h"
#include "device/Identity.h"
#include "device/MiniLabDevice.h"

DiagnosticDialog::DiagnosticDialog(rt::device::MiniLabDevice* device, QWidget* parent)
    : QDialog(parent), m_device(device) {
    setMinimumSize(760, 480);
    auto* lay = new QVBoxLayout(this);
    m_info = new QLabel;
    m_info->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_info->setWordWrap(true);
    lay->addWidget(m_info);
    m_text = new QPlainTextEdit;
    m_text->setReadOnly(true);
    m_text->setMaximumBlockCount(5000);
    m_text->setLineWrapMode(QPlainTextEdit::NoWrap);
    m_text->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    lay->addWidget(m_text, 1);
    auto* testRow = new QHBoxLayout;   // for the test of a keyboard
    auto* row = new QHBoxLayout;
    m_pause = new QPushButton;
    m_pause->setCheckable(true);
    m_identity = new QPushButton;
    m_clear = new QPushButton;
    m_listenAll = new QCheckBox;
    m_mark = new QPushButton;
    m_copy = new QPushButton;
    m_save = new QPushButton;
    m_close = new QPushButton;
    row->addWidget(m_pause);
    row->addWidget(m_identity);
    row->addWidget(m_clear);
    row->addStretch(1);
    row->addWidget(m_copy);
    row->addWidget(m_save);
    row->addWidget(m_close);
    testRow->addWidget(m_mark);
    testRow->addWidget(m_listenAll);
    testRow->addStretch(1);
    lay->addLayout(testRow);
    lay->addLayout(row);

    connect(m_clear, &QPushButton::clicked, m_text, &QPlainTextEdit::clear);
    connect(m_mark, &QPushButton::clicked, this, [this] {
        note(QStringLiteral("========== MARK %1 ==========").arg(++m_marks));
        m_mark->setText(tr("Mark %1").arg(m_marks + 1));
    });
    connect(m_clear, &QPushButton::clicked, this, [this] {
        m_marks = 0;
        m_mark->setText(tr("Mark %1").arg(1));
    });
    connect(m_listenAll, &QCheckBox::toggled, this, [this](bool on) {
        if (m_device) m_device->setListenAll(on);
    });
    connect(m_copy, &QPushButton::clicked, this, [this] { QApplication::clipboard()->setText(header() + m_text->toPlainText()); });
    connect(m_save, &QPushButton::clicked, this, &DiagnosticDialog::save);
    connect(m_close, &QPushButton::clicked, this, &QDialog::close);
    connect(m_identity, &QPushButton::clicked, this, [this] { if (m_device) m_device->requestIdentity(); });
    if (m_device) {
        connect(m_device, &rt::device::MiniLabDevice::connectedChanged, this, &DiagnosticDialog::refreshHeader);
        connect(m_device, &rt::device::MiniLabDevice::identityReceived, this, &DiagnosticDialog::refreshHeader);
        connect(m_device, &rt::device::MiniLabDevice::wrongModeChanged, this, &DiagnosticDialog::refreshHeader);
    }
    auto* audio = new QTimer(this);
    audio->setInterval(1000);
    connect(audio, &QTimer::timeout, this, [this] {
        if (!m_audioInfo) return;
        m_audioLine = m_audioInfo();
        refreshHeader();
        // Also in the list, once a second, to be read next to the notes played.
        if (!m_pause->isChecked()) note(m_audioLine);
    });
    audio->start();
    retranslate();
}

void DiagnosticDialog::setAudioInfo(std::function<QString()> info) {
    m_audioInfo = std::move(info);
    if (m_audioInfo) m_audioLine = m_audioInfo();
    refreshHeader();
}

void DiagnosticDialog::hideEvent(QHideEvent* e) {
    m_listenAll->setChecked(false);
    QDialog::hideEvent(e);
}

void DiagnosticDialog::changeEvent(QEvent* e) {
    if (e->type() == QEvent::LanguageChange) retranslate();
    QDialog::changeEvent(e);
}

void DiagnosticDialog::retranslate() {
    setWindowTitle(tr("MIDI diagnostic"));
    m_pause->setText(tr("Pause"));
    m_pause->setToolTip(tr("Stops adding messages to the list (the keyboard keeps working)."));
    m_identity->setText(tr("Ask the keyboard who it is"));
    m_identity->setToolTip(tr("Sends the MIDI identity request: the answer shows the model and the firmware version."));
    m_clear->setText(tr("Clear"));
    m_mark->setText(tr("Mark %1").arg(m_marks + 1));
    m_mark->setToolTip(tr("Adds a numbered line to the list, to tell the steps of a test apart."));
    m_listenAll->setText(tr("All the keyboard's ports"));
    m_listenAll->setToolTip(tr("Also shows what the keyboard sends on its other MIDI ports, which SectorRig does not use. "
                               "For a test of a new keyboard."));
    m_copy->setText(tr("Copy all"));
    m_save->setText(tr("Save..."));
    m_close->setText(tr("Close"));
    refreshHeader();
}

QString DiagnosticDialog::header() const {
    QString h;
    h += QStringLiteral("SectorRig %1 (%2) - %3 %4\n")
             .arg(QStringLiteral(SECTORRIG_VERSION_LABEL), QStringLiteral(SECTORRIG_VERSION_STRING),
                  QSysInfo::prettyProductName(), QSysInfo::currentCpuArchitecture());
    h += QStringLiteral("MIDI: %1\n").arg(rt::device::MiniLabDevice::compiledBackends().join(QStringLiteral(", ")));
    if (!m_audioLine.isEmpty()) h += m_audioLine + QLatin1Char('\n');
    if (m_device && m_device->isConnected()) {
        h += QStringLiteral("Device: %1, in \"%2\", out \"%3\"%4\n")
                 .arg(m_device->modelName(), m_device->inputPortName(),
                      m_device->outputPortName().isEmpty() ? QStringLiteral("-") : m_device->outputPortName(),
                      m_device->wrongMode() ? QStringLiteral(" (not in DAW mode)") : QString());
        const auto& id = m_device->identity();
        if (id.valid)
            h += QStringLiteral("Identity: maker %1, family %2, model %3, version bytes %4\n")
                     .arg(QString::fromStdString(id.manufacturerHex())).arg(id.family).arg(id.model)
                     .arg(QString::fromStdString(id.versionString()));
    } else {
        h += QStringLiteral("Device: none\n");
    }
    if (m_device) {
        // Every port of the system: how it names the keyboard's ports is what a new keyboard is found by.
        h += QStringLiteral("Inputs: %1\n").arg(m_device->systemInputs().isEmpty() ? QStringLiteral("-") : QStringLiteral("\"") + m_device->systemInputs().join(QStringLiteral("\", \"")) + QStringLiteral("\""));
        h += QStringLiteral("Outputs: %1\n").arg(m_device->systemOutputs().isEmpty() ? QStringLiteral("-") : QStringLiteral("\"") + m_device->systemOutputs().join(QStringLiteral("\", \"")) + QStringLiteral("\""));
    }
    return h + QLatin1Char('\n');
}

void DiagnosticDialog::refreshHeader() {
    m_info->setText(header().trimmed().toHtmlEscaped().replace(QLatin1Char('\n'), QStringLiteral("<br>")));
}

void DiagnosticDialog::log(bool incoming, const QByteArray& bytes, const QString& meaning) {
    if (m_pause->isChecked()) return;
    const QString hex = QString::fromStdString(
        rt::device::toHex(reinterpret_cast<const uint8_t*>(bytes.constData()), static_cast<size_t>(bytes.size())));
    m_text->appendPlainText(QStringLiteral("%1  %2  %3%4")
                                .arg(QTime::currentTime().toString(QStringLiteral("HH:mm:ss.zzz")),
                                     incoming ? QStringLiteral("IN ") : QStringLiteral("OUT"), hex,
                                     meaning.isEmpty() ? QString() : QStringLiteral("   ") + meaning));
}

void DiagnosticDialog::note(const QString& text) {
    m_text->appendPlainText(QStringLiteral("%1  ---  %2").arg(QTime::currentTime().toString(QStringLiteral("HH:mm:ss.zzz")), text));
}

void DiagnosticDialog::save() {
    QString dir = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
    if (dir.isEmpty()) dir = QDir::homePath();
    const QString suggested = QDir(dir).filePath(
        QStringLiteral("sectorrig-midi-%1.txt").arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss"))));
    const QString file = QFileDialog::getSaveFileName(this, tr("Save the MIDI diagnostic"), suggested, tr("Text files (*.txt)"));
    if (file.isEmpty()) return;
    QFile f(file);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Text) || f.write((header() + m_text->toPlainText() + QLatin1Char('\n')).toUtf8()) < 0) {
        Dialogs::warning(this, tr("MIDI diagnostic"), tr("Could not write %1: %2").arg(QDir::toNativeSeparators(file), f.errorString()));
        return;
    }
    note(tr("Saved to %1").arg(QDir::toNativeSeparators(file)));
}
