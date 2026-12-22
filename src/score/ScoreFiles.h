// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <QByteArray>
#include <QElapsedTimer>
#include <QList>
#include <QSet>
#include <QString>
#include <QStringList>

#include "score/Score.h"

class QJsonObject;

namespace rt::score {

// The pieces SectorRig knows: those it ships (public domain, Qt resource :/scores) and those the user
// imported (copied into SectorRig's own data folder, which updates leave alone). Files read: MIDI (.mid,
// .midi), MusicXML (.musicxml, .xml, and .mxl, its compressed form) and SectorRig's text (.rsc).
class ScoreFiles {
public:
    struct Entry {
        QString path;          // ":/scores/..." or a file of userFolder()
        QString title;
        QString composer;
        QString genre;         // English key: "Classical", "Rock"... (genreName() translates the known ones)
        QString source;        // where it came from: "" (the user's own file), "Mutopia"...
        QString licence;       // as the source gives it
        QString url;           // its page, for the credit
        int level = 0;
        bool builtIn = false;
        QString sha1;          // of the file's bytes: the same piece is not imported twice from a folder
    };
    // What is known of a user's piece without reading it again (library.json in userFolder()).
    static bool setInfo(const QString& path, const Entry& info);      // title, composer, genre, source, licence, url
    static Entry info(const QString& path);                           // empty title: not known
    static QStringList genreKeys();                                   // the genres offered for the user's pieces

    static QStringList extensions();                  // "mid", "midi", "kar", "musicxml", "xml", "mxl", "rsc"
    static QString fileFilter();                      // "*.mid *.midi ..."
    static QString userFolder();
    static QList<Entry> library();                    // the shipped pieces, then the user's, by title

    static bool load(const QString& path, Score& out, QString& error);
    // Copies a file into the user's folder after checking it can be read. storedPath: the copy.
    static bool import(const QString& source, QString& storedPath, QString& error, const QString& genre = QString());
    // A file received from a free library: written into the user's folder (sub, then name), with its info.
    static bool store(const QByteArray& data, const QString& sub, const QString& name, const Entry& info, QString& storedPath,
                      QString& error);
    static bool hasSource(const QString& url);                        // already received from there
    static bool remove(const QString& path);          // only the user's

    // A folder's name read as a genre ("Rock", "Hard rock", "Musique de film", "Video games"...): its key, or "".
    static QString genreFromFolder(const QString& name);
    // A folder's name that can be an artist's: not a genre, not "MIDI", "Misc", "Songs", a letter or a number.
    static bool looksLikeArtist(const QString& name);

    // A whole folder imported (its sub-folders too), the index written in batches: thousands of files at once.
    // The files go into the user's folder under the folder's name, its tree kept; the genre comes from the
    // nearest folder named like one, the composer (when the file gives none) from the folder holding the file.
    class FolderImport {
    public:
        enum Result { Imported, AlreadyThere, Unreadable };
        explicit FolderImport(const QString& root);
        ~FolderImport();                                          // finish()
        QStringList files() const;                                // the importable files under root, sorted
        Result add(const QString& file, QString& error);
        void finish();                                            // the index written

    private:
        QString m_root;
        QString m_target;
        QJsonObject* m_index;
        QSet<QString> m_known;   // sha1 of the user's pieces
        int m_unwritten = 0;
        QElapsedTimer m_sinceWritten;
    };

    // MusicXML (score-partwise), and the .mxl zip around it.
    static bool parseMusicXml(const QByteArray& xml, Score& out, QString& error);
    static bool unzipMusicXml(const QByteArray& zip, QByteArray& xml, QString& error);
};

} // namespace rt::score
