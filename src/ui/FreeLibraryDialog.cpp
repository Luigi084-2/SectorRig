// SPDX-License-Identifier: GPL-3.0-or-later
#include "FreeLibraryDialog.h"

#include <QDialogButtonBox>
#include <QFileInfo>
#include <QLabel>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProgressBar>
#include <QPushButton>
#include <QVBoxLayout>

#include "core/Version.h"
#include "score/Mutopia.h"
#include "score/ScoreFiles.h"

using rt::score::ScoreFiles;
namespace mutopia = rt::score::mutopia;

namespace {
constexpr int kParallel = 3;   // a few at a time: kind to the library's server
} // namespace

FreeLibraryDialog::FreeLibraryDialog(QWidget* parent) : QDialog(parent), m_net(new QNetworkAccessManager(this)) {
    setWindowTitle(tr("Free libraries"));
    auto* lay = new QVBoxLayout(this);
    m_text = new QLabel(tr("<b>The Mutopia Project</b> (mutopiaproject.org): hundreds of pieces for piano and harpsichord, "
                           "free to play, copy and share: in the public domain or under Creative Commons licences. Mostly "
                           "classical music (Bach, Mozart, Beethoven, Chopin, Satie...), with some folk tunes, hymns, ragtime "
                           "and dances.<br><br>They are received into your pieces, sorted by genre, with a guessed level, and "
                           "credited to their source. About 20 MB; it can be run again later to receive only the new ones.<br><br>"
                           "Pop, rock or electro hits are not in free libraries: their melodies belong to their authors. "
                           "Pieces you have (MIDI, MusicXML) can be imported and filed in those genres."));
    m_text->setWordWrap(true);
    m_text->setTextFormat(Qt::RichText);
    m_text->setMinimumWidth(460);
    lay->addWidget(m_text);
    m_bar = new QProgressBar;
    m_bar->setRange(0, 1);
    m_bar->setValue(0);
    lay->addWidget(m_bar);
    m_state = new QLabel;
    m_state->setWordWrap(true);
    lay->addWidget(m_state);
    auto* buttons = new QDialogButtonBox;
    m_go = buttons->addButton(tr("Receive the library"), QDialogButtonBox::ActionRole);
    m_close = buttons->addButton(tr("Close"), QDialogButtonBox::RejectRole);
    lay->addWidget(buttons);
    connect(m_go, &QPushButton::clicked, this, [this] {
        if (m_active) stop(tr("Stopped: %1 pieces received.").arg(m_received));
        else start();
    });
    connect(buttons, &QDialogButtonBox::rejected, this, [this] {
        if (m_active) stop(QString());
        reject();
    });
}

QNetworkReply* FreeLibraryDialog::get(const QUrl& url) {
    QNetworkRequest rq(url);
    rq.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("SectorRig/" SECTORRIG_VERSION_STRING));
    rq.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    rq.setTransferTimeout(30000);
    return m_net->get(rq);
}

void FreeLibraryDialog::start() {
    m_active = true;
    m_pages = mutopia::listPages();
    m_todo.clear();
    m_total = m_done = m_received = m_failed = m_running = 0;
    m_go->setText(tr("Stop"));
    m_bar->setRange(0, 0);   // busy, until the list is known
    m_state->setText(tr("Reading the list of pieces..."));
    listNext();
}

void FreeLibraryDialog::stop(const QString& message) {
    m_active = false;
    m_todo.clear();
    m_pages.clear();
    for (QNetworkReply* r : m_net->findChildren<QNetworkReply*>()) r->abort();
    m_go->setText(tr("Receive the library"));
    if (m_bar->maximum() == 0) m_bar->setRange(0, 1);
    if (!message.isEmpty()) m_state->setText(message);
}

void FreeLibraryDialog::listNext() {
    if (!m_active) return;
    if (m_pages.isEmpty()) {
        // The list is known: what is not here yet, a few at a time.
        QList<QUrl> fresh;
        for (const QUrl& u : m_todo)
            if (!ScoreFiles::hasSource(u.toString())) fresh.push_back(u);
        m_todo = fresh;
        m_total = static_cast<int>(m_todo.size());
        m_bar->setRange(0, std::max(1, m_total));
        m_bar->setValue(0);
        if (m_total == 0) {
            stop(tr("Everything is already in your pieces."));
            return;
        }
        for (int i = 0; i < kParallel; ++i) fetchNext();
        return;
    }
    const QUrl page = m_pages.takeFirst();
    QNetworkReply* r = get(page);
    connect(r, &QNetworkReply::finished, this, [this, r, page] {
        r->deleteLater();
        if (!m_active) return;
        if (r->error() != QNetworkReply::NoError) {
            stop(tr("The library cannot be reached: %1").arg(r->errorString()));
            return;
        }
        for (const QUrl& u : mutopia::midiLinks(r->readAll(), page))
            if (!m_todo.contains(u)) m_todo.push_back(u);
        listNext();
    });
}

void FreeLibraryDialog::fetchNext() {
    if (!m_active || m_todo.isEmpty()) return;
    const QUrl midi = m_todo.takeFirst();
    ++m_running;
    // First its description, then the MIDI file itself.
    QNetworkReply* r = get(mutopia::rdfFor(midi));
    connect(r, &QNetworkReply::finished, this, [this, r, midi] {
        r->deleteLater();
        if (!m_active) return;
        mutopia::Piece piece;
        const bool described = r->error() == QNetworkReply::NoError && mutopia::parseRdf(r->readAll(), piece);
        QNetworkReply* m = get(midi);
        connect(m, &QNetworkReply::finished, this, [this, m, midi, piece, described] {
            m->deleteLater();
            if (!m_active) return;
            const QByteArray data = m->readAll();
            rt::audio::MidiFileData parsed;
            std::string e;
            rt::score::Score score;
            const bool ok = m->error() == QNetworkReply::NoError &&
                            rt::audio::MidiFile::parse(std::vector<uint8_t>(data.begin(), data.end()), parsed, e);
            if (ok) score = rt::score::fromMidi(parsed, QFileInfo(midi.path()).completeBaseName().toStdString());
            if (ok && !score.notes.empty()) {
                // Folder: the composer's code in Mutopia's own tree.
                const QStringList parts = midi.path().split(QLatin1Char('/'), Qt::SkipEmptyParts);
                const int ftp = static_cast<int>(parts.indexOf(QStringLiteral("ftp")));
                const QString composerCode = ftp >= 0 && ftp + 1 < parts.size() ? parts[ftp + 1] : QStringLiteral("Other");
                ScoreFiles::Entry info;
                info.title = described ? piece.title : QString::fromStdString(score.title);
                info.composer = mutopia::composerName(described ? piece.composer : composerCode);
                info.genre = mutopia::genreFor(piece.style);
                info.source = QStringLiteral("Mutopia");
                info.licence = described ? piece.licence : QString();
                info.url = midi.toString();
                info.level = rt::score::estimateLevel(score);
                QString stored, error;
                if (ScoreFiles::store(data, QStringLiteral("mutopia/") + composerCode, QFileInfo(midi.path()).fileName(), info, stored, error))
                    ++m_received;
                else
                    ++m_failed;
            } else {
                ++m_failed;
            }
            pieceDone();
        });
    });
}

void FreeLibraryDialog::pieceDone() {
    --m_running;
    ++m_done;
    m_bar->setValue(m_done);
    m_state->setText(tr("%1 of %2 pieces received").arg(m_received).arg(m_total) +
                     (m_failed ? QStringLiteral(" (") + tr("%1 not readable, left out").arg(m_failed) + QLatin1Char(')') : QString()));
    if (!m_todo.isEmpty()) {
        fetchNext();
    } else if (m_running == 0) {
        stop(tr("Done: %1 pieces received into your pieces.").arg(m_received) +
             (m_failed ? QLatin1Char(' ') + tr("%1 not readable, left out.").arg(m_failed) : QString()));
    }
}
