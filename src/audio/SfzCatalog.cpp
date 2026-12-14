// SPDX-License-Identifier: GPL-3.0-or-later
#include "SfzCatalog.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSettings>
#include <QStandardPaths>
#include <algorithm>
#include <vector>
#include <zlib.h>

namespace rt::audio {

// ------------------------------------------------------------------------------------------- catalogue

QList<SfzCatalogEntry> parseSfzCatalog(const QByteArray& json, QString* error) {
    QList<SfzCatalogEntry> out;
    QJsonParseError pe{};
    const QJsonDocument doc = QJsonDocument::fromJson(json, &pe);
    if (!doc.isObject() || doc.object().value(QStringLiteral("format")).toInt() != 1) {
        if (error) *error = QStringLiteral("The catalogue of instruments cannot be read (%1).").arg(pe.errorString());
        return out;
    }
    for (const QJsonValue& v : doc.object().value(QStringLiteral("instruments")).toArray()) {
        const QJsonObject o = v.toObject();
        SfzCatalogEntry e;
        e.id = o.value(QStringLiteral("id")).toString();
        e.name = o.value(QStringLiteral("name")).toString();
        e.author = o.value(QStringLiteral("author")).toString();
        e.license = o.value(QStringLiteral("license")).toString();
        e.licenseUrl = o.value(QStringLiteral("license_url")).toString();
        e.homepage = o.value(QStringLiteral("homepage")).toString();
        e.attribution = o.value(QStringLiteral("attribution")).toString();
        const QJsonObject d = o.value(QStringLiteral("download")).toObject();
        e.url = d.value(QStringLiteral("url")).toString();
        e.root = d.value(QStringLiteral("root")).toString();
        e.commit = o.value(QStringLiteral("commit")).toString();
        e.installedBytes = static_cast<qint64>(o.value(QStringLiteral("installed_bytes")).toDouble());
        e.files = o.value(QStringLiteral("files")).toInt();
        e.contentSha256 = o.value(QStringLiteral("content_sha256")).toString();
        e.light = o.value(QStringLiteral("selection")).toString() == QStringLiteral("light");
        for (const QJsonValue& p : o.value(QStringLiteral("programs")).toArray()) {
            const QJsonObject po = p.toObject();
            SfzProgram pr;
            pr.file = po.value(QStringLiteral("file")).toString();
            pr.name = po.value(QStringLiteral("name")).toString();
            pr.family = po.value(QStringLiteral("family")).toInt();
            pr.levelDb = po.value(QStringLiteral("level_db")).toDouble();
            pr.gainDb = std::clamp(po.value(QStringLiteral("gain_db")).toDouble(), -24.0, 24.0);
            const QJsonObject map = po.value(QStringLiteral("drum_map")).toObject();
            if (!map.isEmpty()) {
                pr.drumMap.assign(128, -1);
                for (auto it = map.begin(); it != map.end(); ++it) {
                    bool ok = false;
                    const int note = it.key().toInt(&ok);
                    const int key = it.value().toInt(-1);
                    if (ok && note >= 0 && note < 128 && key >= 0 && key < 128) pr.drumMap[static_cast<size_t>(note)] = key;
                }
            }
            e.programs << pr;
        }
        // An entry missing what installs it, or with an id that could leave the library folder, is left out.
        static const QRegularExpression idChars(QStringLiteral("^[a-z0-9][a-z0-9.-]*$"));
        if (!idChars.match(e.id).hasMatch() || e.url.isEmpty() || e.root.isEmpty() || e.contentSha256.size() != 64 ||
            e.programs.isEmpty())
            continue;
        out << e;
    }
    return out;
}

QList<SfzCatalogEntry> loadSfzCatalog(QString* error) {
    const QString path = qEnvironmentVariableIsSet("RITOURNELLE_SFZ_CATALOG")
                             ? qEnvironmentVariable("RITOURNELLE_SFZ_CATALOG")
                             : QStringLiteral(":/data/sfz-catalog.json");
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        if (error) *error = QStringLiteral("The catalogue of instruments cannot be opened: %1").arg(path);
        return {};
    }
    return parseSfzCatalog(f.readAll(), error);
}

const SfzProgram* sfzCatalogProgram(const QString& file) {
    static const QList<SfzCatalogEntry> catalogue = loadSfzCatalog();
    const QString f = QDir::fromNativeSeparators(QDir::cleanPath(file));
    for (const SfzCatalogEntry& e : catalogue)
        for (const SfzProgram& p : e.programs)
            if (f.endsWith(QLatin1Char('/') + e.id + QLatin1Char('/') + p.file)) return &p;
    return nullptr;
}

bool sfzCatalogGain(const QString& file, double* gainDb) {
    const SfzProgram* p = sfzCatalogProgram(file);
    if (p && gainDb) *gainDb = p->gainDb;
    return p != nullptr;
}

QString sfzContentHash(const QList<QPair<QString, QByteArray>>& fileHashes) {
    std::vector<std::pair<QByteArray, QByteArray>> lines;
    for (const auto& f : fileHashes) lines.emplace_back(f.first.toUtf8(), f.second.toHex());
    std::sort(lines.begin(), lines.end());   // by UTF-8 bytes: the order of Python's sorted() on str
    QCryptographicHash h(QCryptographicHash::Sha256);
    for (const auto& l : lines) {
        h.addData(l.first);
        h.addData(QByteArrayView("\0", 1));
        h.addData(l.second);
        h.addData(QByteArrayView("\n", 1));
    }
    return QString::fromLatin1(h.result().toHex());
}

// --------------------------------------------------------------------------------------------------- zip

namespace {

quint16 u16(const uchar* p) { return static_cast<quint16>(p[0] | (p[1] << 8)); }
quint32 u32(const uchar* p) { return static_cast<quint32>(p[0]) | (static_cast<quint32>(p[1]) << 8) | (static_cast<quint32>(p[2]) << 16) | (static_cast<quint32>(p[3]) << 24); }
quint64 u64(const uchar* p) { return static_cast<quint64>(u32(p)) | (static_cast<quint64>(u32(p + 4)) << 32); }

struct Entry {
    QString name;
    quint16 method = 0;
    quint32 crc = 0;
    quint64 csize = 0, usize = 0, offset = 0;
    bool symlink = false;
};

bool readAt(QFile& f, qint64 pos, qint64 n, QByteArray& out) {
    if (!f.seek(pos)) return false;
    out = f.read(n);
    return out.size() == n;
}

// The central directory: where every entry is, its sizes and CRC (local headers may leave them out).
bool centralDirectory(QFile& f, QList<Entry>& entries, QString& error) {
    const qint64 size = f.size();
    const qint64 tail = std::min<qint64>(size, 22 + 65535);
    QByteArray buf;
    if (size < 22 || !readAt(f, size - tail, tail, buf)) {
        error = QStringLiteral("not a zip file");
        return false;
    }
    qint64 eocd = -1;
    for (qint64 i = buf.size() - 22; i >= 0; --i)
        if (u32(reinterpret_cast<const uchar*>(buf.constData()) + i) == 0x06054b50) {
            eocd = i;
            break;
        }
    if (eocd < 0) {
        error = QStringLiteral("not a zip file (no central directory)");
        return false;
    }
    const uchar* e = reinterpret_cast<const uchar*>(buf.constData()) + eocd;
    quint64 count = u16(e + 10), cdSize = u32(e + 12), cdOffset = u32(e + 16);
    if (count == 0xFFFF || cdSize == 0xFFFFFFFF || cdOffset == 0xFFFFFFFF) {
        // ZIP64: its locator just before, then its own end record.
        QByteArray loc;
        const qint64 locPos = size - tail + eocd - 20;
        if (locPos < 0 || !readAt(f, locPos, 20, loc) || u32(reinterpret_cast<const uchar*>(loc.constData())) != 0x07064b50) {
            error = QStringLiteral("damaged zip file (ZIP64 locator)");
            return false;
        }
        QByteArray z;
        if (!readAt(f, static_cast<qint64>(u64(reinterpret_cast<const uchar*>(loc.constData()) + 8)), 56, z) ||
            u32(reinterpret_cast<const uchar*>(z.constData())) != 0x06064b50) {
            error = QStringLiteral("damaged zip file (ZIP64 end)");
            return false;
        }
        const uchar* zp = reinterpret_cast<const uchar*>(z.constData());
        count = u64(zp + 32);
        cdSize = u64(zp + 40);
        cdOffset = u64(zp + 48);
    }
    if (cdOffset + cdSize > static_cast<quint64>(size) || cdSize > (1u << 30)) {
        error = QStringLiteral("damaged zip file (central directory)");
        return false;
    }
    QByteArray cd;
    if (!readAt(f, static_cast<qint64>(cdOffset), static_cast<qint64>(cdSize), cd)) {
        error = QStringLiteral("damaged zip file (central directory)");
        return false;
    }
    const uchar* p = reinterpret_cast<const uchar*>(cd.constData());
    const uchar* end = p + cd.size();
    for (quint64 k = 0; k < count; ++k) {
        if (end - p < 46 || u32(p) != 0x02014b50) {
            error = QStringLiteral("damaged zip file (entry %1)").arg(k);
            return false;
        }
        Entry en;
        const quint16 madeBy = u16(p + 4), flags = u16(p + 8);
        en.method = u16(p + 10);
        en.crc = u32(p + 16);
        en.csize = u32(p + 20);
        en.usize = u32(p + 24);
        const quint16 nameLen = u16(p + 28), extraLen = u16(p + 30), commentLen = u16(p + 32);
        const quint32 external = u32(p + 38);
        en.offset = u32(p + 42);
        if (end - p < 46 + nameLen + extraLen + commentLen) {
            error = QStringLiteral("damaged zip file (entry %1)").arg(k);
            return false;
        }
        const QByteArray rawName(reinterpret_cast<const char*>(p + 46), nameLen);
        en.name = (flags & 0x800) ? QString::fromUtf8(rawName) : QString::fromLatin1(rawName);
        en.symlink = (madeBy >> 8) == 3 && ((external >> 16) & 0xF000) == 0xA000;   // Unix symbolic link
        // ZIP64 sizes and offset, in that order, for those at their maximum.
        for (const uchar* x = p + 46 + nameLen; x + 4 <= p + 46 + nameLen + extraLen;) {
            const quint16 id = u16(x), len = u16(x + 2);
            if (id == 0x0001) {
                const uchar* v = x + 4;
                const uchar* vend = v + len;
                if (en.usize == 0xFFFFFFFF && v + 8 <= vend) { en.usize = u64(v); v += 8; }
                if (en.csize == 0xFFFFFFFF && v + 8 <= vend) { en.csize = u64(v); v += 8; }
                if (en.offset == 0xFFFFFFFF && v + 8 <= vend) { en.offset = u64(v); }
            }
            x += 4 + len;
        }
        entries << en;
        p += 46 + nameLen + extraLen + commentLen;
    }
    return true;
}

// A path inside the destination, or "" for one that would leave it.
QString safePath(const QString& rel) {
    if (rel.isEmpty() || rel.startsWith(QLatin1Char('/')) || rel.contains(QLatin1Char('\\')) || rel.contains(QLatin1Char(':')))
        return {};
    for (const QString& part : rel.split(QLatin1Char('/'), Qt::SkipEmptyParts)) {
        if (part == QLatin1String("..") || part == QLatin1String(".")) return {};
        for (QChar c : part)
            if (c.unicode() < 0x20) return {};
    }
    return rel;
}

} // namespace

UnzipResult unzipFolder(const QString& zip, const QString& root, const QString& dest,
                        const std::function<void(qint64)>& progress, const std::atomic<bool>* cancel) {
    UnzipResult r;
    QFile f(zip);
    if (!f.open(QIODevice::ReadOnly)) {
        r.error = QStringLiteral("cannot open %1").arg(zip);
        return r;
    }
    QList<Entry> entries;
    if (!centralDirectory(f, entries, r.error)) return r;
    const QString prefix = root.isEmpty() ? QString() : root + QLatin1Char('/');
    QList<QPair<QString, QByteArray>> hashes;
    QByteArray in(256 * 1024, Qt::Uninitialized), out(256 * 1024, Qt::Uninitialized);
    const QDir destDir(dest);
    for (const Entry& en : entries) {
        if (cancel && cancel->load()) {
            r.cancelled = true;
            r.error = QStringLiteral("cancelled");
            return r;
        }
        if (!prefix.isEmpty() && !en.name.startsWith(prefix)) {
            if (en.name == root || en.name == prefix) continue;
            r.error = QStringLiteral("an entry outside %1: %2").arg(root, en.name);
            return r;
        }
        const QString rel = en.name.mid(prefix.size());
        if (rel.isEmpty()) continue;
        const bool dir = rel.endsWith(QLatin1Char('/'));
        const QString path = safePath(dir ? rel.chopped(1) : rel);
        if (path.isEmpty()) {
            r.error = QStringLiteral("a path that would leave the folder: %1").arg(en.name);
            return r;
        }
        if (dir) {
            destDir.mkpath(path);
            continue;
        }
        if (en.symlink) {
            r.error = QStringLiteral("a symbolic link (not installed): %1").arg(en.name);
            return r;
        }
        if (en.method != 0 && en.method != 8) {
            r.error = QStringLiteral("an entry packed in a way not read here (method %1): %2").arg(en.method).arg(en.name);
            return r;
        }
        // The local header: only its name and extra lengths count (sizes come from the central directory).
        QByteArray lh;
        if (!readAt(f, static_cast<qint64>(en.offset), 30, lh) || u32(reinterpret_cast<const uchar*>(lh.constData())) != 0x04034b50) {
            r.error = QStringLiteral("damaged zip file (local header of %1)").arg(en.name);
            return r;
        }
        const qint64 data = static_cast<qint64>(en.offset) + 30 + u16(reinterpret_cast<const uchar*>(lh.constData()) + 26) +
                            u16(reinterpret_cast<const uchar*>(lh.constData()) + 28);
        if (!f.seek(data)) {
            r.error = QStringLiteral("damaged zip file (%1)").arg(en.name);
            return r;
        }
        destDir.mkpath(QFileInfo(path).path());
        QFile o(destDir.filePath(path));
        if (!o.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            r.error = QStringLiteral("cannot write %1").arg(o.fileName());
            return r;
        }
        QCryptographicHash sha(QCryptographicHash::Sha256);
        uLong crc = crc32(0, nullptr, 0);
        quint64 written = 0, left = en.csize;
        z_stream zs{};
        if (en.method == 8 && inflateInit2(&zs, -MAX_WBITS) != Z_OK) {
            r.error = QStringLiteral("zlib");
            return r;
        }
        bool fine = true, finished = false;
        const auto put = [&](const char* d, qint64 n) {
            if (n <= 0) return true;
            if (o.write(d, n) != n) return false;
            sha.addData(QByteArrayView(d, n));
            crc = crc32(crc, reinterpret_cast<const Bytef*>(d), static_cast<uInt>(n));
            written += static_cast<quint64>(n);
            r.bytes += n;
            if (progress) progress(r.bytes);
            return true;
        };
        while (fine && left > 0) {
            if (cancel && cancel->load()) {
                fine = false;
                r.cancelled = true;
                r.error = QStringLiteral("cancelled");
                break;
            }
            const qint64 want = static_cast<qint64>(std::min<quint64>(left, static_cast<quint64>(in.size())));
            const qint64 got = f.read(in.data(), want);
            if (got != want) {
                fine = false;
                r.error = QStringLiteral("damaged zip file (%1 cut short)").arg(en.name);
                break;
            }
            left -= static_cast<quint64>(got);
            if (en.method == 0) {
                fine = put(in.constData(), got);
                if (!fine) r.error = QStringLiteral("cannot write %1").arg(o.fileName());
                continue;
            }
            zs.next_in = reinterpret_cast<Bytef*>(in.data());
            zs.avail_in = static_cast<uInt>(got);
            while (fine && zs.avail_in > 0 && !finished) {
                zs.next_out = reinterpret_cast<Bytef*>(out.data());
                zs.avail_out = static_cast<uInt>(out.size());
                const int z = inflate(&zs, Z_NO_FLUSH);
                if (z != Z_OK && z != Z_STREAM_END) {
                    fine = false;
                    r.error = QStringLiteral("damaged data in %1").arg(en.name);
                    break;
                }
                if (!put(out.constData(), out.size() - static_cast<qint64>(zs.avail_out))) {
                    fine = false;
                    r.error = QStringLiteral("cannot write %1").arg(o.fileName());
                }
                if (z == Z_STREAM_END) finished = true;
            }
        }
        // What is left in zlib's window once the input is all given.
        while (fine && en.method == 8 && !finished) {
            zs.next_out = reinterpret_cast<Bytef*>(out.data());
            zs.avail_out = static_cast<uInt>(out.size());
            zs.next_in = nullptr;
            zs.avail_in = 0;
            const int z = inflate(&zs, Z_FINISH);
            if (z != Z_OK && z != Z_STREAM_END && z != Z_BUF_ERROR) {
                fine = false;
                r.error = QStringLiteral("damaged data in %1").arg(en.name);
                break;
            }
            const qint64 n = out.size() - static_cast<qint64>(zs.avail_out);
            if (!put(out.constData(), n)) fine = false;
            if (z == Z_STREAM_END) finished = true;
            else if (n == 0) {
                fine = false;
                r.error = QStringLiteral("damaged data in %1 (cut short)").arg(en.name);
            }
        }
        if (en.method == 8) inflateEnd(&zs);
        o.close();
        if (fine && (written != en.usize || crc != en.crc)) {
            fine = false;
            r.error = QStringLiteral("damaged data in %1 (size or CRC)").arg(en.name);
        }
        if (!fine) return r;
        hashes << qMakePair(path, sha.result());
        ++r.files;
    }
    r.contentSha256 = sfzContentHash(hashes);
    r.ok = true;
    return r;
}

// ----------------------------------------------------------------------------------------------- library

QString sfzLibraryFolder() {
    const QString f = QSettings().value(QStringLiteral("sfzLibrary/folder")).toString();
    if (!f.isEmpty()) return f;
    return QDir(QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation)).filePath(QStringLiteral("SFZ"));
}

void setSfzLibraryFolder(const QString& folder) { QSettings().setValue(QStringLiteral("sfzLibrary/folder"), folder); }

namespace {
const QString kNote = QStringLiteral("ritournelle-installed.json");   // beside the instrument's files
}

SfzInstalled sfzInstalled(const QString& folder) {
    SfzInstalled s;
    QFile f(QDir(folder).filePath(kNote));
    if (!f.open(QIODevice::ReadOnly)) return s;
    const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
    s.commit = o.value(QStringLiteral("commit")).toString();
    s.contentSha256 = o.value(QStringLiteral("content_sha256")).toString();
    s.present = !s.commit.isEmpty();
    return s;
}

bool installSfzInstrument(const SfzCatalogEntry& entry, const QString& zip, const QString& library, QString* error,
                          const std::function<void(qint64)>& progress, const std::atomic<bool>* cancel) {
    const QDir lib(library);
    if (!lib.mkpath(QStringLiteral("."))) {
        if (error) *error = QStringLiteral("The folder %1 cannot be made.").arg(library);
        return false;
    }
    const QString target = lib.filePath(entry.id);
    const QString part = target + QStringLiteral(".part");
    QDir(part).removeRecursively();
    const UnzipResult r = unzipFolder(zip, entry.root, part, progress, cancel);
    const auto fail = [&](const QString& why) {
        QDir(part).removeRecursively();
        if (error) *error = why;
        return false;
    };
    if (!r.ok) return fail(r.cancelled ? QStringLiteral("cancelled") : r.error);
    if (r.contentSha256 != entry.contentSha256 || (entry.files > 0 && r.files != entry.files))
        return fail(QStringLiteral("what was received is not what the catalogue checked (%1 files, hash %2...)")
                        .arg(r.files).arg(r.contentSha256.left(12)));
    QFile note(QDir(part).filePath(kNote));
    if (!note.open(QIODevice::WriteOnly) ||
        note.write(QJsonDocument(QJsonObject{{QStringLiteral("id"), entry.id}, {QStringLiteral("commit"), entry.commit},
                                             {QStringLiteral("content_sha256"), r.contentSha256}})
                       .toJson()) <= 0)
        return fail(QStringLiteral("cannot write in %1").arg(part));
    note.close();
    // In place of an older one (an update): the old folder goes only once the new one is complete.
    if (QFileInfo::exists(target) && !QDir(target).removeRecursively()) return fail(QStringLiteral("%1 cannot be replaced (in use?)").arg(target));
    if (!QDir().rename(part, target)) return fail(QStringLiteral("%1 cannot be put in place").arg(target));
    return true;
}

} // namespace rt::audio
