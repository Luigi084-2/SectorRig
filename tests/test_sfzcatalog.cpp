// SPDX-License-Identifier: GPL-3.0-or-later
// The SFZ catalogue and what installs from it: reading the catalogue, unpacking zips in pieces (stored,
// deflated, data descriptors, ZIP64, damaged or hostile archives), the content hash and the installation.
// Usage: test_sfzcatalog [catalogue.json]   (the real catalogue, if given, is read and checked too)
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <cstdio>
#include <zlib.h>

#include "audio/SfzCatalog.h"

using namespace rt::audio;

static int g_failed = 0, g_checks = 0;
#define CHECK(cond)                                                              \
    do {                                                                         \
        ++g_checks;                                                              \
        if (!(cond)) {                                                           \
            ++g_failed;                                                          \
            std::fprintf(stderr, "FAILED line %d: %s\n", __LINE__, #cond);       \
        }                                                                        \
    } while (0)

// ------------------------------------------------------------------------------------ a small zip writer

struct ZipItem {
    QByteArray name, data;
    bool deflate = true;
    bool descriptor = false;   // sizes and CRC after the data, zero in the local header
    bool symlink = false;
};

static void le16(QByteArray& b, quint32 v) { b.append(char(v & 0xFF)).append(char((v >> 8) & 0xFF)); }
static void le32(QByteArray& b, quint32 v) { le16(b, v & 0xFFFF); le16(b, v >> 16); }
static void le64(QByteArray& b, quint64 v) { le32(b, quint32(v)); le32(b, quint32(v >> 32)); }

static QByteArray rawDeflate(const QByteArray& in) {
    z_stream zs{};
    deflateInit2(&zs, 6, Z_DEFLATED, -MAX_WBITS, 8, Z_DEFAULT_STRATEGY);
    QByteArray out(int(deflateBound(&zs, uLong(in.size()))) + 16, 0);
    zs.next_in = reinterpret_cast<Bytef*>(const_cast<char*>(in.constData()));
    zs.avail_in = uInt(in.size());
    zs.next_out = reinterpret_cast<Bytef*>(out.data());
    zs.avail_out = uInt(out.size());
    deflate(&zs, Z_FINISH);
    out.resize(int(zs.total_out));
    deflateEnd(&zs);
    return out;
}

// ZIP64: every entry's sizes and offset in its extra field, and the ZIP64 end records.
static QByteArray makeZip(const QList<ZipItem>& items, bool zip64 = false) {
    QByteArray z, cd;
    for (const ZipItem& it : items) {
        const bool dir = it.name.endsWith('/');
        const QByteArray body = dir ? QByteArray() : (it.deflate ? rawDeflate(it.data) : it.data);
        const quint32 crc = quint32(crc32(0, reinterpret_cast<const Bytef*>(it.data.constData()), uInt(it.data.size())));
        const quint16 method = (it.deflate && !dir) ? 8 : 0;
        const quint16 flags = 0x800 | (it.descriptor ? 0x8 : 0);
        const quint64 offset = quint64(z.size());
        QByteArray ext;
        if (zip64) {
            le16(ext, 0x0001);
            le16(ext, 24);
            le64(ext, quint64(it.data.size()));
            le64(ext, quint64(body.size()));
            le64(ext, offset);
        }
        le32(z, 0x04034b50);
        le16(z, zip64 ? 45 : 20);
        le16(z, flags);
        le16(z, method);
        le32(z, 0);   // time, date
        le32(z, it.descriptor ? 0 : crc);
        le32(z, it.descriptor ? 0 : (zip64 ? 0xFFFFFFFF : quint32(body.size())));
        le32(z, it.descriptor ? 0 : (zip64 ? 0xFFFFFFFF : quint32(it.data.size())));
        le16(z, quint32(it.name.size()));
        le16(z, 0);
        z += it.name;
        z += body;
        if (it.descriptor) {
            le32(z, 0x08074b50);
            le32(z, crc);
            le32(z, quint32(body.size()));
            le32(z, quint32(it.data.size()));
        }
        le32(cd, 0x02014b50);
        le16(cd, (3 << 8) | 45);   // made by Unix
        le16(cd, zip64 ? 45 : 20);
        le16(cd, flags);
        le16(cd, method);
        le32(cd, 0);
        le32(cd, crc);
        le32(cd, zip64 ? 0xFFFFFFFF : quint32(body.size()));
        le32(cd, zip64 ? 0xFFFFFFFF : quint32(it.data.size()));
        le16(cd, quint32(it.name.size()));
        le16(cd, quint32(ext.size()));
        le16(cd, 0);   // comment
        le16(cd, 0);   // disk
        le16(cd, 0);   // internal
        le32(cd, (it.symlink ? 0xA1FFu : (dir ? 0x41EDu : 0x81A4u)) << 16);
        le32(cd, zip64 ? 0xFFFFFFFF : quint32(offset));
        cd += it.name;
        cd += ext;
    }
    const quint64 cdOffset = quint64(z.size());
    z += cd;
    if (zip64) {
        const quint64 z64 = quint64(z.size());
        le32(z, 0x06064b50);
        le64(z, 44);
        le16(z, 45);
        le16(z, 45);
        le32(z, 0);
        le32(z, 0);
        le64(z, quint64(items.size()));
        le64(z, quint64(items.size()));
        le64(z, quint64(cd.size()));
        le64(z, cdOffset);
        le32(z, 0x07064b50);
        le32(z, 0);
        le64(z, z64);
        le32(z, 1);
    }
    le32(z, 0x06054b50);
    le16(z, 0);
    le16(z, 0);
    le16(z, zip64 ? 0xFFFF : quint32(items.size()));
    le16(z, zip64 ? 0xFFFF : quint32(items.size()));
    le32(z, zip64 ? 0xFFFFFFFF : quint32(cd.size()));
    le32(z, zip64 ? 0xFFFFFFFF : quint32(cdOffset));
    le16(z, 0);
    return z;
}

static QString writeFile(const QString& path, const QByteArray& data) {
    QFile f(path);
    f.open(QIODevice::WriteOnly);
    f.write(data);
    return path;
}

static QByteArray readFile(const QString& path) {
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray("<missing>");
}

// The hash the catalogue maker (tools/sfz-catalog/make_catalog.py) computes, done here independently.
static QString expectedHash(QList<QPair<QString, QByteArray>> files) {
    std::sort(files.begin(), files.end(), [](const auto& a, const auto& b) { return a.first.toUtf8() < b.first.toUtf8(); });
    QByteArray all;
    for (const auto& f : files)
        all += f.first.toUtf8() + '\0' + QCryptographicHash::hash(f.second, QCryptographicHash::Sha256).toHex() + '\n';
    return QString::fromLatin1(QCryptographicHash::hash(all, QCryptographicHash::Sha256).toHex());
}

// --------------------------------------------------------------------------------------------- the tests

static QByteArray noise(int n, int seed) {
    QByteArray b(n, 0);
    quint32 x = quint32(seed) * 2654435761u + 1;
    for (int i = 0; i < n; ++i) {
        x = x * 1664525u + 1013904223u;
        b[i] = char(x >> 24);
    }
    return b;
}

static void unzipTests(const QString& tmp) {
    // A small instrument: a deflated .sfz, a big sample in several pieces (deflate and stored), a folder,
    // a name in UTF-8, a file with a data descriptor, an empty one.
    const QByteArray sfz = "<region> sample=samples/a.wav\n";
    const QByteArray big = noise(700 * 1024, 1) + QByteArray(300 * 1024, 'x');
    const QList<ZipItem> items = {
        {"Inst-abc/", {}, false},
        {"Inst-abc/Piano.sfz", sfz},
        {"Inst-abc/samples/", {}, false},
        {"Inst-abc/samples/a.wav", big},
        {"Inst-abc/samples/b.wav", big.left(400000), false},
        {"Inst-abc/Notes \xc3\xa9t\xc3\xa9.txt", "été", true, true},
        {"Inst-abc/empty.txt", {}, true},
    };
    const QList<QPair<QString, QByteArray>> expect = {
        {"Piano.sfz", sfz}, {"samples/a.wav", big}, {"samples/b.wav", big.left(400000)},
        {QString::fromUtf8("Notes été.txt"), "été"}, {"empty.txt", {}}};
    const QString hash = expectedHash(expect);

    for (int zip64 = 0; zip64 < 2; ++zip64) {
        const QString zip = writeFile(tmp + QStringLiteral("/a%1.zip").arg(zip64), makeZip(items, zip64));
        const QString dest = tmp + QStringLiteral("/out%1").arg(zip64);
        qint64 lastProgress = 0;
        int calls = 0;
        const UnzipResult r = unzipFolder(zip, QStringLiteral("Inst-abc"), dest, [&](qint64 b) { lastProgress = b; ++calls; });
        CHECK(r.ok);
        if (!r.ok) std::fprintf(stderr, "  %s\n", qPrintable(r.error));
        CHECK(r.files == 5);
        CHECK(r.contentSha256 == hash);
        CHECK(r.bytes == sfz.size() + big.size() + 400000 + QByteArray("été").size());
        CHECK(lastProgress == r.bytes && calls > 3);
        CHECK(readFile(dest + "/Piano.sfz") == sfz);
        CHECK(readFile(dest + "/samples/a.wav") == big);
        CHECK(readFile(dest + "/samples/b.wav") == big.left(400000));
        CHECK(readFile(dest + QString::fromUtf8("/Notes été.txt")) == "été");
        CHECK(QFile::exists(dest + "/empty.txt") && readFile(dest + "/empty.txt").isEmpty());
        CHECK(!QFile::exists(dest + "/Inst-abc"));
    }

    // The hash as computed alone (the same function the installer uses).
    {
        QList<QPair<QString, QByteArray>> raw;
        for (const auto& e : expect) raw << qMakePair(e.first, QCryptographicHash::hash(e.second, QCryptographicHash::Sha256));
        CHECK(sfzContentHash(raw) == hash);
        // Sorted by UTF-8 bytes: "B" before "a", "z" before "é".
        CHECK(sfzContentHash({{"a", QByteArray(32, 1)}, {"B", QByteArray(32, 2)}}) ==
              sfzContentHash({{"B", QByteArray(32, 2)}, {"a", QByteArray(32, 1)}}));
    }

    // Hostile or damaged archives: nothing outside the folder, nothing half-checked.
    const auto refused = [&](const QString& what, const QByteArray& zipData, const QString& root = QStringLiteral("R")) {
        const QString zip = writeFile(tmp + "/bad.zip", zipData);
        const QString dest = tmp + "/bad-" + what;
        const UnzipResult r = unzipFolder(zip, root, dest);
        if (r.ok) std::fprintf(stderr, "  accepted: %s\n", qPrintable(what));
        return !r.ok;
    };
    CHECK(refused("dotdot", makeZip({{"R/../evil.txt", "x"}})));
    CHECK(!QFile::exists(tmp + "/evil.txt"));
    CHECK(refused("dotdot2", makeZip({{"R/a/../../evil.txt", "x"}})));
    CHECK(refused("absolute", makeZip({{"/etc/evil", "x"}}, false), QString()));
    CHECK(refused("backslash", makeZip({{"R/..\\evil.txt", "x"}})));
    CHECK(refused("drive", makeZip({{"R/C:evil.txt", "x"}})));
    CHECK(refused("outside", makeZip({{"R/ok.txt", "x"}, {"Other/evil.txt", "x"}})));
    {
        ZipItem link{"R/link", "/etc/passwd", false};
        link.symlink = true;
        CHECK(refused("symlink", makeZip({link})));
    }
    CHECK(refused("notzip", QByteArray("this is not a zip at all, not even close to one")));
    CHECK(refused("empty", QByteArray()));
    {
        QByteArray z = makeZip({{"R/a.bin", noise(50000, 2)}});
        z[100] = char(z[100] ^ 0x55);   // inside the deflated data
        CHECK(refused("corrupt", z));
        QByteArray s = makeZip({{"R/a.bin", noise(50000, 3), false}});
        s[200] = char(s[200] ^ 1);      // stored: only the CRC can tell
        CHECK(refused("crc", s));
        QByteArray cut = makeZip({{"R/a.bin", noise(50000, 4)}});
        CHECK(refused("cut", cut.left(cut.size() / 2)));
    }

    // Stopped: nothing reported as done.
    {
        const QString zip = writeFile(tmp + "/c.zip", makeZip(items));
        std::atomic<bool> stop{false};
        const UnzipResult r = unzipFolder(zip, QStringLiteral("Inst-abc"), tmp + "/c", [&](qint64 b) { if (b > 100000) stop = true; }, &stop);
        CHECK(!r.ok && r.cancelled);
    }
}

static void installTests(const QString& tmp) {
    const QByteArray sfz = "<region> sample=s.wav\n";
    const QByteArray wav = noise(20000, 9);
    const QString zip = writeFile(tmp + "/inst.zip", makeZip({{"Repo-123/", {}, false}, {"Repo-123/Inst.sfz", sfz}, {"Repo-123/s.wav", wav}}));
    SfzCatalogEntry e;
    e.id = QStringLiteral("someone.repo");
    e.name = QStringLiteral("Some instrument");
    e.root = QStringLiteral("Repo-123");
    e.commit = QStringLiteral("123");
    e.files = 2;
    e.contentSha256 = expectedHash({{"Inst.sfz", sfz}, {"s.wav", wav}});
    const QString lib = tmp + "/library";
    QString err;
    CHECK(installSfzInstrument(e, zip, lib, &err));
    CHECK(err.isEmpty());
    CHECK(readFile(lib + "/someone.repo/Inst.sfz") == sfz);
    CHECK(!QFileInfo::exists(lib + "/someone.repo.part"));
    SfzInstalled in = sfzInstalled(lib + "/someone.repo");
    CHECK(in.present && in.commit == "123" && in.contentSha256 == e.contentSha256);
    CHECK(!sfzInstalled(lib + "/nothing").present);

    // An update: the folder replaced, a file of the old one gone.
    writeFile(lib + "/someone.repo/old.txt", "old");
    e.commit = QStringLiteral("124");
    CHECK(installSfzInstrument(e, zip, lib, &err));
    CHECK(!QFile::exists(lib + "/someone.repo/old.txt"));
    CHECK(sfzInstalled(lib + "/someone.repo").commit == "124");

    // Not what the catalogue checked: refused, the installed one left as it was.
    SfzCatalogEntry wrong = e;
    wrong.commit = QStringLiteral("999");
    wrong.contentSha256 = QString(64, QLatin1Char('0'));
    CHECK(!installSfzInstrument(wrong, zip, lib, &err));
    CHECK(err.contains(QStringLiteral("not what the catalogue checked")));
    CHECK(sfzInstalled(lib + "/someone.repo").commit == "124");
    CHECK(!QFileInfo::exists(lib + "/someone.repo.part"));
    wrong = e;
    wrong.files = 3;
    CHECK(!installSfzInstrument(wrong, zip, lib, &err));
    wrong = e;
    wrong.root = QStringLiteral("Other");
    CHECK(!installSfzInstrument(wrong, zip, lib, &err));
}

static void catalogueTests(const QString& realCatalogue) {
    // Entries that cannot be installed safely are left out.
    const QByteArray json = R"({"format":1,"instruments":[
      {"id":"a.b","name":"A","download":{"url":"https://x/y.zip","root":"y-1"},"content_sha256":"0123456789012345678901234567890123456789012345678901234567890123",
       "installed_bytes":1234,"files":3,"selection":"light","license":"CC0-1.0","programs":[{"file":"p.sfz","name":"P","family":3,"level_db":-2.5}]},
      {"id":"../evil","name":"E","download":{"url":"https://x/y.zip","root":"y"},"content_sha256":"0123456789012345678901234567890123456789012345678901234567890123","programs":[{"file":"p.sfz","name":"P","family":0}]},
      {"id":"noprog","name":"N","download":{"url":"https://x/y.zip","root":"y"},"content_sha256":"0123456789012345678901234567890123456789012345678901234567890123","programs":[]},
      {"id":"nohash","name":"H","download":{"url":"https://x/y.zip","root":"y"},"content_sha256":"12","programs":[{"file":"p.sfz","name":"P","family":0}]}
    ]})";
    QString err;
    const auto c = parseSfzCatalog(json, &err);
    CHECK(c.size() == 1);
    if (!c.isEmpty()) {
        CHECK(c[0].id == "a.b" && c[0].light && c[0].installedBytes == 1234 && c[0].files == 3);
        CHECK(c[0].programs.size() == 1 && c[0].programs[0].family == 3 && c[0].programs[0].levelDb == -2.5);
    }
    CHECK(parseSfzCatalog("{\"format\":2}", &err).isEmpty() && !err.isEmpty());
    CHECK(parseSfzCatalog("not json", &err).isEmpty());

    if (realCatalogue.isEmpty()) return;
    qputenv("RITOURNELLE_SFZ_CATALOG", realCatalogue.toLocal8Bit());
    const auto real = loadSfzCatalog(&err);
    CHECK(real.size() >= 50);
    int light = 0, programs = 0, kits = 0;
    qint64 lightBytes = 0;
    for (const auto& e : real) {
        CHECK(e.url.startsWith(QStringLiteral("https://codeload.github.com/")) && e.url.endsWith(e.commit));
        CHECK(e.root.endsWith(e.commit));
        CHECK(!e.license.isEmpty() && !e.author.isEmpty());
        if (e.license.startsWith(QStringLiteral("CC-BY"))) CHECK(!e.attribution.isEmpty());
        for (const auto& p : e.programs) {
            CHECK(p.family >= 0 && p.family <= 17 && p.file.endsWith(QStringLiteral(".sfz"), Qt::CaseInsensitive));
            if (p.family == 17) ++kits;
            if (!p.drumMap.empty()) CHECK(p.family == 17 && p.drumMap.size() == 128 && p.drumMap[36] >= 0 && p.drumMap[38] >= 0 && p.drumMap[42] >= 0);
        }
        programs += int(e.programs.size());
        if (e.light) { ++light; lightBytes += e.installedBytes; }
    }
    // Instruments installed before gains existed get the catalogue's, found by "<id>/<program file>".
    {
        const SfzCatalogEntry& e = real.front();
        double g = 99;
        CHECK(sfzCatalogGain(QStringLiteral("/somewhere/SFZ/") + e.id + QLatin1Char('/') + e.programs.front().file, &g));
        CHECK(g == e.programs.front().gainDb);
        CHECK(!sfzCatalogGain(QStringLiteral("/somewhere/SFZ/other/") + e.programs.front().file, &g));
        int gains = 0;
        for (const auto& x : real)
            for (const auto& p : x.programs) {
                CHECK(p.gainDb >= -12 && p.gainDb <= 18);
                if (p.gainDb != 0) ++gains;
            }
        CHECK(gains > 60);
    }
    std::printf("real catalogue: %d instruments, %d programs, %d light (%lld MiB)\n", int(real.size()), programs, light,
                static_cast<long long>(lightBytes >> 20));
    CHECK(light > 20 && lightBytes < (512ll << 20));
    CHECK(kits == 3);   // Colombo, Muldjord, Gogodze Phu
}

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    QTemporaryDir tmp;
    CHECK(tmp.isValid());
    unzipTests(tmp.path());
    installTests(tmp.path());
    catalogueTests(argc > 1 ? QString::fromLocal8Bit(argv[1]) : QString());
    std::printf("test_sfzcatalog: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
