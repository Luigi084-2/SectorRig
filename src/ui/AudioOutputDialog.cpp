// SPDX-License-Identifier: GPL-3.0-or-later
#include "AudioOutputDialog.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLabel>
#include <QPushButton>
#include <QSettings>
#include <QTimer>
#include <QVBoxLayout>

#include "audio/AudioOutput.h"
#include "audio/Engine.h"

using rt::audio::AudioOutput;
using rt::audio::Engine;

namespace {

AudioOutput::Choice savedChoice() {
    QSettings s;
    AudioOutput::Choice c;
    c.deviceId = s.value(QStringLiteral("audio/device")).toString().toStdString();
    c.bufferFrames = s.value(QStringLiteral("audio/buffer"), 0).toUInt();
    c.exclusive = s.value(QStringLiteral("audio/exclusive"), false).toBool();
    return c;
}

} // namespace

void AudioOutputDialog::applySaved(Engine* engine) {
    if (!engine) return;
    AudioOutput::Choice c = savedChoice();
    QSettings s;
    if (s.value(QStringLiteral("audio/asioOpening"), false).toBool()) {   // the last start ended inside an ASIO driver
        s.remove(QStringLiteral("audio/asioOpening"));
        s.setValue(QStringLiteral("audio/asioFailed"), true);
        s.remove(QStringLiteral("audio/device"));
        c.deviceId.clear();
    }
    engine->setOutputChoice(c);
}

AudioOutputDialog::AudioOutputDialog(Engine* engine, QWidget* parent) : QDialog(parent), m_engine(engine) {
    setWindowTitle(tr("Sound output and latency"));
    auto* lay = new QVBoxLayout(this);
    auto* intro = new QLabel(tr("The latency is the time between a key and its sound. Under 10 ms it cannot be felt; a smaller "
                                "buffer gives less of it, but if the sound crackles, choose a bigger one."));
    intro->setWordWrap(true);
    lay->addWidget(intro);
    auto* form = new QFormLayout;
    m_device = new QComboBox;
    m_device->setMinimumWidth(340);
    auto* refresh = new QPushButton(tr("Refresh"));
    auto* deviceRow = new QHBoxLayout;
    deviceRow->addWidget(m_device, 1);
    deviceRow->addWidget(refresh);
    form->addRow(tr("&Output:"), deviceRow);
    m_buffer = new QComboBox;
    form->addRow(tr("&Buffer:"), m_buffer);
    m_exclusive = new QCheckBox(tr("&Exclusive mode (Windows): the shortest delay, but no sound from other programs meanwhile"));
    m_exclusive->setToolTip(tr("SectorRig alone uses the output (WASAPI exclusive mode). If the system refuses it, the shared "
                               "mode is used and this window says so."));
#ifdef Q_OS_WIN
    form->addRow(QString(), m_exclusive);
#else
    m_exclusive->hide();
#endif
    m_panel = new QPushButton(tr("Settings of the ASIO driver..."));
    connect(m_panel, &QPushButton::clicked, this, [this] {
        if (!rt::audio::AsioDevice::controlPanel()) m_verdict->setText(tr("This driver has no window of its own."));
    });
    form->addRow(QString(), m_panel);
    lay->addLayout(form);
    m_result = new QLabel;
    m_result->setWordWrap(true);
    m_result->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_verdict = new QLabel;
    m_verdict->setWordWrap(true);
    lay->addWidget(m_result);
    lay->addWidget(m_verdict);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close);
    m_apply = buttons->addButton(tr("&Apply"), QDialogButtonBox::ApplyRole);
    lay->addWidget(buttons);

    const AudioOutput::Choice c = m_engine ? m_engine->outputChoice() : savedChoice();
    fillDevices();
    const int di = m_device->findData(QString::fromStdString(c.deviceId));
    m_device->setCurrentIndex(di < 0 ? 0 : di);
    fillBuffers();
    const int bi = m_buffer->findData(c.bufferFrames);
    m_buffer->setCurrentIndex(bi < 0 ? 0 : bi);
    m_exclusive->setChecked(c.exclusive);
    showKind();
    connect(m_device, &QComboBox::currentIndexChanged, this, &AudioOutputDialog::showKind);

    connect(refresh, &QPushButton::clicked, this, [this] {
        const QVariant keep = m_device->currentData();
        fillDevices();
        const int i = m_device->findData(keep);
        m_device->setCurrentIndex(i < 0 ? 0 : i);
    });
    connect(m_exclusive, &QCheckBox::toggled, this, [this] { fillBuffers(); });
    connect(m_apply, &QPushButton::clicked, this, &AudioOutputDialog::apply);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    showResult();
    // The period is measured on the audio thread: shown again as it settles.
    auto* timer = new QTimer(this);
    connect(timer, &QTimer::timeout, this, &AudioOutputDialog::showResult);
    timer->start(500);
}

bool AudioOutputDialog::asioChosen() const { return AudioOutput::isAsio(m_device->currentData().toString().toStdString()); }

void AudioOutputDialog::showKind() {
    const bool asio = asioChosen();
#ifdef Q_OS_WIN
    m_exclusive->setVisible(!asio);
#endif
    m_panel->setVisible(asio);
    m_panel->setEnabled(rt::audio::AsioDevice::active());
    fillBuffers();
}

void AudioOutputDialog::fillDevices() {
    m_device->clear();
    QString defaultName;
    const auto list = AudioOutput::devices();
    for (const auto& d : list)
        if (d.isDefault) defaultName = QString::fromStdString(d.name);
    m_device->addItem(defaultName.isEmpty() ? tr("The system's default output") : tr("The system's default output (now %1)").arg(defaultName),
                      QString());
    for (const auto& d : list) m_device->addItem(QString::fromStdString(d.name), QString::fromStdString(d.id));
}

void AudioOutputDialog::fillBuffers() {
    const QVariant keep = m_buffer->currentData();
    m_buffer->clear();
    const unsigned rate = m_engine && m_engine->sampleRate() ? m_engine->sampleRate() : 48000;
    const auto ms = [rate](unsigned frames) { return 1000.0 * frames / rate; };
    const unsigned automatic = AudioOutput::automaticFrames(m_exclusive->isChecked());
    if (asioChosen()) m_buffer->addItem(tr("Automatic (the size set in the ASIO driver)"), 0u);
    else m_buffer->addItem(tr("Automatic (%1 frames, %2 ms)").arg(automatic).arg(ms(automatic), 0, 'f', 1), 0u);
    for (const unsigned f : {64u, 128u, 256u, 512u, 1024u}) m_buffer->addItem(tr("%1 frames (%2 ms)").arg(f).arg(ms(f), 0, 'f', 1), f);
    const int i = m_buffer->findData(keep);
    m_buffer->setCurrentIndex(i < 0 ? 0 : i);
}

void AudioOutputDialog::apply() {
    AudioOutput::Choice c;
    c.deviceId = m_device->currentData().toString().toStdString();
    c.bufferFrames = m_buffer->currentData().toUInt();
    c.exclusive = m_exclusive->isVisible() && m_exclusive->isChecked();
    QSettings s;
    s.setValue(QStringLiteral("audio/device"), QString::fromStdString(c.deviceId));
    s.setValue(QStringLiteral("audio/buffer"), c.bufferFrames);
    s.setValue(QStringLiteral("audio/exclusive"), c.exclusive);
    if (m_engine) m_engine->setOutputChoice(c);
    s.remove(QStringLiteral("audio/asioFailed"));
    showKind();   // the rate may have changed
    showResult();
}

void AudioOutputDialog::showResult() {
    if (!m_engine || m_engine->sampleRate() == 0) {
        m_result->setText(tr("The sound is not running."));
        m_verdict->clear();
        return;
    }
    const double latency = m_engine->latencyMs();
    const double period = m_engine->measuredPeriodMs();
    QString text = tr("Now: %1%2, \"%3\", %4 Hz, %5 buffers of %6 frames: latency %7 ms.")
                       .arg(m_engine->apiName(), m_engine->exclusiveOutput() ? tr(" exclusive") : QString(), m_engine->deviceName())
                       .arg(m_engine->sampleRate())
                       .arg(m_engine->periods())
                       .arg(m_engine->periodFrames())
                       .arg(latency, 0, 'f', 1);
    if (period > 0) text += QLatin1Char(' ') + tr("Measured: a buffer every %1 ms.").arg(period, 0, 'f', 2);
    if (!m_engine->outputNotes().isEmpty()) text += QStringLiteral("\n") + m_engine->outputNotes();
    if (QSettings().value(QStringLiteral("audio/asioFailed"), false).toBool())
        text += QLatin1Char('\n') + tr("The ASIO driver closed SectorRig the last time: the system's output is used instead.");
    m_result->setText(text);
    if (latency < 10.0) m_verdict->setText(tr("<b>Very good</b>: the delay cannot be felt."));
    else if (latency < 20.0) m_verdict->setText(tr("<b>Good</b>: fine for playing; a smaller buffer would make it shorter."));
    else m_verdict->setText(tr("<b>Can be felt</b>: choose a smaller buffer%1.")
                                .arg(m_exclusive->isVisible() && !m_engine->exclusiveOutput() ? tr(" or the exclusive mode") : QString()));
}
