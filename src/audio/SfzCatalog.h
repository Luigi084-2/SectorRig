// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <QList>
#include <QString>
#include <QStringList>
#include <atomic>
#include <functional>
#include <vector>

// The catalogue of free SFZ instruments (data/sfz-catalog.json, made by tools/sfz-catalog) and what installs
// them: a zip of the instrument's repository unpacked into the library folder, checked against the hash of its
// content. Qt Core only (tested alone); downloading is the window's (SfzLibraryDialog).
namespace rt::audio {

struct SfzProgram {
    QString file;      // in the instrument's folder
    QString name;
    int family = 0;    // Sound::category()
    double levelDb = 0;   // measured against the General MIDI piano
    double gainDb = 0;    // what puts it level with the General MIDI sounds of its family (applied)
    std::vector<int> drumMap;   // a drum kit not laid out as General MIDI: its key for each note 0..127 (-1: none)
};

struct SfzCatalogEntry {
    QString id, name, author, license, licenseUrl, homepage, attribution;
    QString url;       // GitHub's zip of the pinned commit
    QString root;      // the folder the zip holds everything in
    QString commit;
    qint64 installedBytes = 0;
    int files = 0;
    QString contentSha256;
    bool light = false;   // under 50 MiB installed
    QList<SfzProgram> programs;
};

// The catalogue: built in (:/data/sfz-catalog.json), or the file named by RITOURNELLE_SFZ_CATALOG (tests).
// Empty and ERROR set if it cannot be read.
QList<SfzCatalogEntry> loadSfzCatalog(QString* error = nullptr);
QList<SfzCatalogEntry> parseSfzCatalog(const QByteArray& json, QString* error = nullptr);

// The catalogue's gain for FILE (an .sfz file, local path) if it is one of its programs installed in a library
// folder ("<id>/<program file>" ending the path): instruments installed before gains existed get theirs.
bool sfzCatalogGain(const QString& file, double* gainDb);
const SfzProgram* sfzCatalogProgram(const QString& file);   // the same lookup; nullptr if not one of them

// The hash of a folder's content as the catalogue gives it: SHA-256 of the lines "path NUL sha256 LF" of every
// file (paths relative, "/" between folders, sorted by their UTF-8 bytes), hex.
QString sfzContentHash(const QList<QPair<QString, QByteArray>>& fileHashes);   // (path, raw sha256)

struct UnzipResult {
    bool ok = false;
    bool cancelled = false;
    QString error;                 // English
    QString contentSha256;         // of what was written
    int files = 0;
    qint64 bytes = 0;
};

// Unpacks ZIP into DEST, keeping only what is under ROOT ("root/..." -> "..."), reading and writing in pieces
// (never the whole archive in memory). Stored and deflated entries, ZIP64, data descriptors; each entry's size
// and CRC checked; paths that would leave DEST ("..", absolute, drive letters) refused. PROGRESS (may be null)
// gets the bytes written so far; CANCEL (may be null) stops it.
UnzipResult unzipFolder(const QString& zip, const QString& root, const QString& dest,
                        const std::function<void(qint64)>& progress = {}, const std::atomic<bool>* cancel = nullptr);

// The library folder: where instruments are installed ("SFZ" in Ritournelle's data folder unless changed).
QString sfzLibraryFolder();
void setSfzLibraryFolder(const QString& folder);

// An instrument installed in FOLDER (its own folder in the library): the commit and hash checked when it was.
struct SfzInstalled {
    bool present = false;
    QString commit, contentSha256;
};
SfzInstalled sfzInstalled(const QString& folder);

// Installs what DOWNLOADED (the zip) holds for ENTRY into LIBRARY/<id>: unpacked beside it, checked (hash and
// number of files), then put in place of any older one, with a note of what was installed. True if installed.
bool installSfzInstrument(const SfzCatalogEntry& entry, const QString& zip, const QString& library, QString* error,
                          const std::function<void(qint64)>& progress = {}, const std::atomic<bool>* cancel = nullptr);

} // namespace rt::audio
