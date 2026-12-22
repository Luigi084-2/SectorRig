// SPDX-License-Identifier: GPL-3.0-or-later
#include "ExportDialog.h"

#include <QApplication>
#include <QComboBox>
#include <QDateTime>
#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QProgressDialog>
#include <QPushButton>
#include <QSettings>
#include <QSpinBox>
#include <QStandardItemModel>
#include <QStandardPaths>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>
#include <algorithm>
#include <atomic>
#include <memory>
#include <thread>

#include "Dialogs.h"

using rt::audio::Engine;
using rt::audio::ExportOptions;
using rt::audio::Exporter;
using rt::audio::Performance;

namespace {

QString kHz(int rate) {
    // 44.1, 48, 88.2, 96, 176.4, 192
    return rate % 1000 == 0 ? QString::number(rate / 1000) : QString::number(rate / 1000.0, 'f', 1);
}

std::filesystem::path toPath(const QString& s) {
#ifdef _WIN32
    return std::filesystem::path(s.toStdWString());
#else
    return std::filesystem::path(QFile::encodeName(s).toStdString());
#endif
}

QString fromPath(const std::filesystem::path& p) {
#ifdef _WIN32
    return QString::fromStdWString(p.wstring());
#else
    return QFile::decodeName(QByteArray::fromStdString(p.string()));
#endif
}

QString defaultFolder() {
    QString music = QStandardPaths::writableLocation(QStandardPaths::MusicLocation);
    if (music.isEmpty()) music = QDir::homePath();
    return QDir(music).filePath(QStringLiteral("SectorRig"));
}

} // namespace

ExportDialog::ExportDialog(QWidget* parent, Source source) : QDialog(parent), m_source(source) {
    setWindowTitle(source == Loop ? tr("Export the loop") : tr("Export the recording"));
    auto* lay = new QVBoxLayout(this);
    auto* form = new QFormLayout;
    lay->addLayout(form);

    m_format = new QComboBox;
    m_format->addItem(tr("FLAC (lossless)"), ExportOptions::Flac);
    m_format->addItem(tr("Ogg Opus (compressed, very good)"), ExportOptions::OggOpus);
    m_format->addItem(tr("MP3 (compressed, plays everywhere)"), ExportOptions::Mp3);
    for (int i = 0; i < m_format->count(); ++i)
        if (!Exporter::available(static_cast<ExportOptions::Format>(m_format->itemData(i).toInt()))) {
            m_format->setItemText(i, tr("%1, not available on this computer").arg(m_format->itemText(i)));
            if (auto* model = qobject_cast<QStandardItemModel*>(m_format->model()))
                if (QStandardItem* item = model->item(i)) item->setEnabled(false);
        }
    form->addRow(tr("&Format:"), m_format);

    m_bits = new QComboBox;
    m_bits->addItem(tr("24 bits"), 24);
    m_bits->addItem(tr("16 bits (CD)"), 16);
    m_bitsLabel = new QLabel(tr("&Resolution:"));
    m_bitsLabel->setBuddy(m_bits);
    form->addRow(m_bitsLabel, m_bits);

    m_rate = new QComboBox;
    form->addRow(tr("&Sample rate:"), m_rate);

    m_about = new QLabel;
    m_about->setWordWrap(true);
    form->addRow(QString(), m_about);

    if (source == Loop) {
        m_turns = new QSpinBox;
        m_turns->setRange(1, 64);
        m_turns->setToolTip(tr("How many times the loop is played in the file. With 1, the file loops without a gap."));
        form->addRow(tr("&Times round:"), m_turns);
    }

    auto* pathRow = new QHBoxLayout;
    m_path = new QLineEdit;
    m_path->setMinimumWidth(360);
    auto* browse = new QPushButton(tr("&Browse..."));
    pathRow->addWidget(m_path, 1);
    pathRow->addWidget(browse);
    form->addRow(tr("&File:"), pathRow);

    auto* buttons = new QDialogButtonBox;
    m_ok = buttons->addButton(tr("Export"), QDialogButtonBox::AcceptRole);
    buttons->addButton(tr("Cancel"), QDialogButtonBox::RejectRole);
    lay->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, this, &ExportDialog::save);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(browse, &QPushButton::clicked, this, &ExportDialog::browse);

    // The last choices, or FLAC 24 bits / 48 kHz.
    QSettings s;
    s.beginGroup(QStringLiteral("export"));
    int f = m_format->findData(s.value(QStringLiteral("format"), int(ExportOptions::Flac)).toInt());
    if (f < 0 || !Exporter::available(static_cast<ExportOptions::Format>(m_format->itemData(f).toInt()))) f = 0;
    m_format->setCurrentIndex(f);
    const int b = m_bits->findData(s.value(QStringLiteral("bits"), 24).toInt());
    m_bits->setCurrentIndex(b < 0 ? 0 : b);
    m_rate->setProperty("wanted", s.value(QStringLiteral("rate"), 48000).toInt());
    if (m_turns) m_turns->setValue(s.value(QStringLiteral("turns"), 4).toInt());
    const QString folder = s.value(QStringLiteral("folder"), defaultFolder()).toString();
    s.endGroup();

    connect(m_format, &QComboBox::currentIndexChanged, this, &ExportDialog::formatChanged);
    connect(m_rate, &QComboBox::currentIndexChanged, this, [this] {
        if (m_rate->currentIndex() >= 0) m_rate->setProperty("wanted", m_rate->currentData().toInt());
    });
    formatChanged();
    m_path->setText(QDir(folder).filePath(defaultName()));
}

QString ExportDialog::defaultName() const {
    const auto fmt = static_cast<ExportOptions::Format>(m_format->currentData().toInt());
    const QString what = m_source == Loop ? tr("Loop") : tr("Recording");
    // Letters, digits, spaces and - only: a name every system takes.
    return QStringLiteral("SectorRig %1 %2.%3")
        .arg(what, QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH-mm-ss")),
             QString::fromLatin1(Exporter::extension(fmt)));
}

void ExportDialog::formatChanged() {
    const auto fmt = static_cast<ExportOptions::Format>(m_format->currentData().toInt());
    const int wanted = m_rate->property("wanted").toInt();
    std::vector<int> rates;
    if (fmt == ExportOptions::Flac) rates = Exporter::flacRates();
    else if (fmt == ExportOptions::Mp3) rates = {44100, 48000};
    else rates = {48000};
    {
        const QSignalBlocker block(m_rate);
        m_rate->clear();
        for (int r : rates) m_rate->addItem(tr("%1 kHz").arg(kHz(r)), r);
        int i = m_rate->findData(wanted);
        if (i < 0) i = m_rate->findData(48000);
        m_rate->setCurrentIndex(i < 0 ? 0 : i);
    }
    m_rate->setEnabled(rates.size() > 1);
    m_bits->setEnabled(fmt == ExportOptions::Flac);
    m_bitsLabel->setEnabled(fmt == ExportOptions::Flac);
    switch (fmt) {
    case ExportOptions::Flac:
        m_about->setText(tr("Exactly the sound played, about 5 to 10 MB a minute at 24 bits / 48 kHz. 16 bits / 44.1 kHz is CD quality."));
        break;
    case ExportOptions::OggOpus:
        m_about->setText(tr("About 260 kbit/s: hard to tell from the original, smaller than MP3 at the same quality. Always 48 kHz."));
        break;
    case ExportOptions::Mp3:
        m_about->setText(tr("320 kbit/s, the highest quality of MP3; reads on any player, car radio or phone."));
        break;
    }
    m_ok->setEnabled(Exporter::available(fmt));
    // The extension follows the format.
    const QString path = m_path->text();
    if (!path.isEmpty()) {
        const QFileInfo fi(path);
        m_path->setText(QDir(fi.path()).filePath(fi.completeBaseName() + QLatin1Char('.') + QString::fromLatin1(Exporter::extension(fmt))));
    }
}

void ExportDialog::browse() {
    const auto fmt = static_cast<ExportOptions::Format>(m_format->currentData().toInt());
    const QString ext = QString::fromLatin1(Exporter::extension(fmt));
    const QString filter = tr("%1 files (*.%2)").arg(ext.toUpper(), ext);
    QString p = QFileDialog::getSaveFileName(this, windowTitle(), m_path->text(), filter);
    if (p.isEmpty()) return;
    if (QFileInfo(p).suffix().compare(ext, Qt::CaseInsensitive) != 0) p += QLatin1Char('.') + ext;
    m_path->setText(p);
}

ExportOptions ExportDialog::options() const {
    ExportOptions o;
    o.format = static_cast<ExportOptions::Format>(m_format->currentData().toInt());
    o.bits = m_bits->currentData().toInt();
    o.rate = m_rate->currentData().toInt();
    o.path = toPath(m_path->text());
    o.title = QFileInfo(m_path->text()).completeBaseName().toStdString();
    return o;
}

int ExportDialog::turns() const { return m_turns ? m_turns->value() : 1; }

void ExportDialog::save() {
    const QString path = m_path->text().trimmed();
    if (path.isEmpty()) return;
    const QFileInfo fi(path);
    if (!QDir().mkpath(fi.absolutePath())) {
        Dialogs::warning(this, windowTitle(), tr("The folder %1 cannot be created.").arg(QDir::toNativeSeparators(fi.absolutePath())));
        return;
    }
    if (fi.exists() && !Dialogs::confirm(this, windowTitle(), tr("%1 already exists. Replace it?").arg(fi.fileName()), tr("Replace")))
        return;
    QSettings s;
    s.beginGroup(QStringLiteral("export"));
    s.setValue(QStringLiteral("format"), m_format->currentData().toInt());
    s.setValue(QStringLiteral("bits"), m_bits->currentData().toInt());
    s.setValue(QStringLiteral("rate"), m_rate->currentData().toInt());
    s.setValue(QStringLiteral("folder"), fi.absolutePath());
    if (m_turns) s.setValue(QStringLiteral("turns"), m_turns->value());
    s.endGroup();
    accept();
}

void ExportDialog::run(QWidget* parent, Engine* engine, Source source) {
    const QString title = source == Loop ? tr("Export the loop") : tr("Export the recording");
    if (source == Recording && engine->lastTake().empty()) {
        Dialogs::information(parent, title, tr("Nothing recorded yet: click Record (Ctrl+R), play, then Stop."));
        return;
    }
    if (source == Loop && engine->looper().layers().empty()) {
        Dialogs::information(parent, title, tr("There is no loop to export."));
        return;
    }
    ExportDialog d(parent, source);
    if (d.exec() != QDialog::Accepted) return;

    ExportOptions o = d.options();
    Performance take;
    if (source == Loop) {
        uint64_t skip = 0;
        take = engine->loopTake(d.turns(), skip);
        o.skip = skip;
        o.tail = d.turns() > 1;   // one turn: exactly a loop, to be played again and again
        if (take.empty()) {
            Dialogs::warning(parent, title, tr("The loop cannot be exported now (a recording is running?)."));
            return;
        }
    } else {
        take = engine->lastTake();
    }

    // Written on a thread of its own; the window shows how far it is and can stop it.
    struct Job {
        std::atomic<double> progress{0};
        std::atomic<bool> cancel{false};
        std::atomic<bool> done{false};
        bool ok = false;
        std::string error;
    };
    auto job = std::make_shared<Job>();
    std::vector<std::string> banks;
    for (const QString& b : engine->bankPaths()) banks.push_back(QFile::encodeName(b).toStdString());
    std::thread worker([job, take = std::move(take), banks, o] {
        job->ok = Exporter::write(take, banks, o, &job->progress, &job->cancel, job->error);
        job->done.store(true, std::memory_order_release);
    });

    {
        // The progress window lives only while the file is written: it is gone (and its timer stopped) before
        // the next window opens. (In 0.07 the timer went on and kept showing it again: the app hung.)
        QProgressDialog progress(tr("Writing %1...").arg(fromPath(o.path.filename())), tr("Cancel"), 0, 1000, parent);
        progress.setWindowTitle(title);
        progress.setWindowModality(Qt::WindowModal);
        progress.setMinimumDuration(300);
        progress.setAutoReset(false);
        progress.setAutoClose(false);
        QEventLoop wait;
        QTimer poll;
        poll.setInterval(50);
        QObject::connect(&poll, &QTimer::timeout, &wait, [&] {
            if (job->done.load(std::memory_order_acquire)) {
                poll.stop();
                wait.quit();
                return;
            }
            if (progress.wasCanceled()) job->cancel.store(true);
            progress.setValue(std::min(999, static_cast<int>(job->progress.load() * 1000)));
        });
        poll.start();
        wait.exec();
        poll.stop();
        worker.join();
        progress.hide();
    }

    const QString file = fromPath(o.path);
    if (!job->ok && job->cancel.load()) {
        QFile::remove(file);
        return;
    }
    if (!job->ok) {
        QFile::remove(file);
        Dialogs::warning(parent, title, tr("The file could not be written: %1").arg(QString::fromStdString(job->error)));
        return;
    }
    if (Dialogs::confirm(parent, title, tr("Saved: %1").arg(QDir::toNativeSeparators(file)), tr("Show in folder")))
        QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(file).absolutePath()));
}
