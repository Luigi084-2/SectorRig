// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <QByteArray>
#include <QString>
#include <QStringList>
#include <QUrl>

namespace rt::score {

// The Mutopia Project (www.mutopiaproject.org): thousands of pieces in the public domain or under Creative
// Commons licences, each with a MIDI file and a small RDF file describing it. Here: reading its pages.
namespace mutopia {

// The lists of pieces for the keyboard instruments.
QList<QUrl> listPages();
// The MIDI files a list page links to (absolute, in Mutopia's "ftp" area), each once.
QList<QUrl> midiLinks(const QByteArray& html, const QUrl& page);
// The description next to a MIDI file (same name, .rdf).
QUrl rdfFor(const QUrl& midi);

struct Piece {
    QString title, composer, style, licence, instrument, id;
};
bool parseRdf(const QByteArray& rdf, Piece& out);
// Mutopia's composer codes: "BachJS" -> "J. S. Bach", "BeethovenLv" -> "L. v. Beethoven", "Traditional" as it is.
QString composerName(const QString& code);
// Its styles to SectorRig's genres (ScoreFiles::genreKeys()).
QString genreFor(const QString& style);

} // namespace mutopia
} // namespace rt::score
