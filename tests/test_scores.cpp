// SPDX-License-Identifier: GPL-3.0-or-later
// Scores: SectorRig's text (every piece shipped), how notes are written (spelling, values, bars), MIDI and
// MusicXML files (also compressed, .mxl), and the import into the user's folder.
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <cmath>
#include <cstdio>
#include <cstring>

#include <zlib.h>

#include "score/Score.h"
#include "score/Mutopia.h"
#include "score/ScoreFiles.h"

using namespace rt::score;

static int g_failures = 0;
static int g_checks = 0;
#define CHECK(cond)                                                                    \
    do {                                                                               \
        ++g_checks;                                                                    \
        if (!(cond)) {                                                                 \
            ++g_failures;                                                              \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                \
        }                                                                              \
    } while (0)

static const char* kXml = R"(<?xml version="1.0" encoding="UTF-8"?>
<score-partwise version="3.1">
  <work><work-title>Petit essai</work-title></work>
  <identification><creator type="composer">Quelqu'un</creator></identification>
  <part-list><score-part id="P1"><part-name>Piano</part-name></score-part></part-list>
  <part id="P1">
    <measure number="1">
      <attributes><divisions>2</divisions><key><fifths>-1</fifths></key><time><beats>3</beats><beat-type>4</beat-type></time><staves>2</staves></attributes>
      <direction><sound tempo="90"/></direction>
      <note><pitch><step>F</step><octave>4</octave></pitch><duration>2</duration><staff>1</staff></note>
      <note><pitch><step>B</step><alter>-1</alter><octave>4</octave></pitch><duration>1</duration><staff>1</staff></note>
      <note><chord/><pitch><step>D</step><octave>5</octave></pitch><duration>1</duration><staff>1</staff></note>
      <note><rest/><duration>1</duration><staff>1</staff></note>
      <note><pitch><step>C</step><octave>5</octave></pitch><duration>2</duration><tie type="start"/><staff>1</staff></note>
      <backup><duration>6</duration></backup>
      <note><pitch><step>F</step><octave>3</octave></pitch><duration>6</duration><staff>2</staff></note>
    </measure>
    <measure number="2">
      <note><pitch><step>C</step><octave>5</octave></pitch><duration>2</duration><tie type="stop"/><staff>1</staff></note>
      <note><grace/><pitch><step>E</step><octave>5</octave></pitch><staff>1</staff></note>
      <note><pitch><step>A</step><octave>4</octave></pitch><duration>4</duration><staff>1</staff></note>
      <backup><duration>6</duration></backup>
      <note><pitch><step>C</step><octave>3</octave></pitch><duration>6</duration><staff>2</staff></note>
    </measure>
  </part>
</score-partwise>)";

// A zip of two files: META-INF/container.xml (stored) and the score (deflated).
static QByteArray makeMxl(const QByteArray& xml) {
    QByteArray zip, central;
    int count = 0;
    const auto u16 = [](QByteArray& b, uint32_t v) { b.append(static_cast<char>(v & 0xFF)), b.append(static_cast<char>(v >> 8 & 0xFF)); };
    const auto u32 = [&](QByteArray& b, uint32_t v) { u16(b, v & 0xFFFF), u16(b, v >> 16); };
    const auto add = [&](const QByteArray& name, const QByteArray& data, bool compress) {
        QByteArray body = data;
        if (compress) {
            body.resize(static_cast<qsizetype>(compressBound(static_cast<uLong>(data.size())) + 64));
            z_stream zs{};
            deflateInit2(&zs, 9, Z_DEFLATED, -MAX_WBITS, 8, Z_DEFAULT_STRATEGY);
            zs.next_in = reinterpret_cast<Bytef*>(const_cast<char*>(data.constData()));
            zs.avail_in = static_cast<uInt>(data.size());
            zs.next_out = reinterpret_cast<Bytef*>(body.data());
            zs.avail_out = static_cast<uInt>(body.size());
            deflate(&zs, Z_FINISH);
            body.resize(static_cast<qsizetype>(zs.total_out));
            deflateEnd(&zs);
        }
        const uint32_t crc = static_cast<uint32_t>(crc32(0, reinterpret_cast<const Bytef*>(data.constData()), static_cast<uInt>(data.size())));
        const uint32_t offset = static_cast<uint32_t>(zip.size());
        u32(zip, 0x04034b50), u16(zip, 20), u16(zip, 0), u16(zip, compress ? 8 : 0), u16(zip, 0), u16(zip, 0);
        u32(zip, crc), u32(zip, static_cast<uint32_t>(body.size())), u32(zip, static_cast<uint32_t>(data.size()));
        u16(zip, static_cast<uint32_t>(name.size())), u16(zip, 0);
        zip.append(name).append(body);
        u32(central, 0x02014b50), u16(central, 20), u16(central, 20), u16(central, 0), u16(central, compress ? 8 : 0);
        u16(central, 0), u16(central, 0), u32(central, crc), u32(central, static_cast<uint32_t>(body.size()));
        u32(central, static_cast<uint32_t>(data.size())), u16(central, static_cast<uint32_t>(name.size()));
        u16(central, 0), u16(central, 0), u16(central, 0), u16(central, 0), u32(central, 0), u32(central, offset);
        central.append(name);
        ++count;
    };
    add("META-INF/container.xml",
        R"(<?xml version="1.0"?><container><rootfiles><rootfile full-path="music/essai.xml"/></rootfiles></container>)", false);
    add("music/essai.xml", xml, true);
    const uint32_t cdOffset = static_cast<uint32_t>(zip.size());
    zip.append(central);
    u32(zip, 0x06054b50), u16(zip, 0), u16(zip, 0), u16(zip, static_cast<uint32_t>(count)), u16(zip, static_cast<uint32_t>(count));
    u32(zip, static_cast<uint32_t>(central.size())), u32(zip, cdOffset), u16(zip, 0);
    return zip;
}

static void checkEssai(const Score& s) {
    CHECK(s.title == "Petit essai");
    CHECK(s.composer == "Quelqu'un");
    CHECK(s.keyFifths == -1 && s.beatsPerBar == 3 && s.beatUnit == 4);
    CHECK(std::fabs(s.bpm - 90) < 1e-9);
    // Right hand: F4 (1), Bb4 + D5 (0.5), rest, C5 tied over the bar (1 + 1), A4 (2). Grace note left out.
    int right = 0, left = 0;
    bool tie = false, chord = false;
    for (const Note& n : s.notes) {
        (n.staff == 0 ? right : left)++;
        if (n.key == 72) tie = std::fabs(n.start - 2.0) < 1e-9 && std::fabs(n.length - 2.0) < 1e-9;
        if (n.key == 70) chord = std::fabs(n.start - 1.0) < 1e-9 && std::fabs(n.length - 0.5) < 1e-9;
    }
    CHECK(right == 5 && left == 2);
    CHECK(tie && chord);
}

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    QStandardPaths::setTestModeEnabled(true);

    // --- SectorRig's text: lengths, chords, ties, bars checked.
    {
        Score s;
        std::string e;
        CHECK(parseText("title: T\ntime: 4/4\nright: c4/4 e4+g4/8 r f#4/2 | c5/1~ | c5/2 bb4/4. a4/8\nleft: c3/1 | c3/1 | c3/1", s, e));
        CHECK(s.notes.size() == 10);   // 7 on the right (the tied C5 is one note), 3 on the left
        CHECK(s.barCount() == 3);
        bool tied = false;
        for (const Note& n : s.notes) tied = tied || (n.key == 72 && std::fabs(n.length - 6.0) < 1e-9);
        CHECK(tied);
        CHECK(!parseText("right: c4/4 c4 c4 | c4", s, e));       // a bar line in the middle of a bar
        CHECK(!e.empty());
        CHECK(!parseText("right: h4/4", s, e));
        CHECK(!parseText("right: c4/3", s, e));
    }
    // --- Spelling in keys.
    CHECK(spell(61, 0).alter == 1 && spell(61, 0).step == 28);      // C#4 in C
    CHECK(spell(70, -1).alter == -1 && spell(70, -1).step == 34);   // Bb4 in F
    CHECK(spell(66, 1).alter == 1);                                  // F#4 in G (from the key)
    CHECK(keyAlter(34, -1) == -1 && keyAlter(31, 1) == 1 && keyAlter(28, 0) == 0);
    // --- Notation: a note over a bar line is tied; a whole bar of rest is one rest.
    {
        Score s;
        std::string e;
        CHECK(parseText("time: 3/4\nright: c5/4 d5/2 | e5/2. | r/2.\nleft: r/2. | r/2. | r/2.", s, e));
        s.notes[1].length = 3.0;   // D5 lasting into the next bar
        s.notes.erase(s.notes.begin() + 2);
        const Notation n = layout(s);
        CHECK(n.bars == 2);
        bool tiedOver = false;
        for (const Glyph& g : n.staff[0]) tiedOver = tiedOver || (g.tied && g.bar == 0);
        CHECK(tiedOver);
        CHECK(n.staff[1].size() == 2 && n.staff[1][0].rest && n.staff[1][0].value == 1);
    }
    // --- Every piece shipped reads, both hands as long as each other.
    if (argc > 1) {
        const QDir dir(QString::fromLocal8Bit(argv[1]));
        int count = 0;
        for (const QString& f : dir.entryList({QStringLiteral("*.rsc")}, QDir::Files)) {
            Score s;
            QString error;
            const bool ok = ScoreFiles::load(dir.filePath(f), s, error);
            if (!ok) std::printf("%s: %s\n", qPrintable(f), qPrintable(error));
            CHECK(ok);
            CHECK(s.level >= 1 && s.level <= 3);
            CHECK(!s.title.empty() && !s.composer.empty());
            ++count;
        }
        std::printf("%d pieces shipped\n", count);
        CHECK(count >= 10);
    }
    // --- MusicXML, plain and compressed.
    {
        Score s;
        QString error;
        CHECK(ScoreFiles::parseMusicXml(QByteArray(kXml), s, error));
        checkEssai(s);
        QByteArray xml;
        CHECK(ScoreFiles::unzipMusicXml(makeMxl(QByteArray(kXml)), xml, error));
        CHECK(xml == QByteArray(kXml));
        CHECK(!ScoreFiles::parseMusicXml(QByteArray("<html/>"), s, error));
        CHECK(!ScoreFiles::unzipMusicXml(QByteArray("not a zip at all, really not"), xml, error));
    }
    // --- MIDI: written, read back as a score (hands by the tracks' pitch).
    {
        rt::audio::MidiFileData d;
        d.ppq = 96;
        d.bpm = 75;
        d.beatsPerBar = 3;
        d.keyFifths = 2;
        rt::audio::MidiTrack hi, lo;
        hi.name = "Right";
        lo.name = "Left";
        for (int i = 0; i < 6; ++i) {
            hi.messages.push_back({static_cast<uint64_t>(i * 48), 0x90, static_cast<uint8_t>(72 + i), 90});
            hi.messages.push_back({static_cast<uint64_t>(i * 48 + 47), 0x80, static_cast<uint8_t>(72 + i), 0});
        }
        lo.messages.push_back({0, 0x91, 48, 70});
        lo.messages.push_back({288, 0x81, 48, 0});
        lo.messages.push_back({0, 0x99, 36, 100});   // drums: left out
        lo.messages.push_back({10, 0x89, 36, 0});
        d.tracks = {hi, lo};
        rt::audio::MidiFileData back;
        std::string e;
        CHECK(rt::audio::MidiFile::parse(rt::audio::MidiFile::build(d), back, e));
        CHECK(back.ppq == 96 && std::fabs(back.bpm - 75) < 0.01 && back.beatsPerBar == 3 && back.keyFifths == 2);
        CHECK(back.tracks.size() == 3);   // the tempo track, then the two
        const Score s = fromMidi(back, "midi");
        CHECK(s.notes.size() == 7);
        int left = 0;
        for (const Note& n : s.notes) left += n.staff == 1 ? 1 : 0;
        CHECK(left == 1);
        for (const Note& n : s.notes)
            if (n.key == 72) CHECK(std::fabs(n.length - 0.5) < 1e-9);   // 47 ticks of 96: rounded to an eighth
        rt::audio::MidiFileData bad;
        CHECK(!rt::audio::MidiFile::parse({'R', 'I', 'F', 'F'}, bad, e));
    }
    // --- Import: copied into the user's folder, read from there, removed.
    {
        QTemporaryDir tmp;
        const QString src = tmp.filePath(QStringLiteral("essai.musicxml"));
        QFile f(src);
        CHECK(f.open(QIODevice::WriteOnly));
        f.write(kXml);
        f.close();
        QString stored, error;
        CHECK(ScoreFiles::import(src, stored, error));
        CHECK(stored.startsWith(ScoreFiles::userFolder()));
        QString second;
        CHECK(ScoreFiles::import(src, second, error));   // the same name again: a second copy
        CHECK(second != stored);
        Score s;
        CHECK(ScoreFiles::load(stored, s, error));
        checkEssai(s);
        int mine = 0;
        for (const ScoreFiles::Entry& e : ScoreFiles::library()) mine += e.builtIn ? 0 : 1;
        CHECK(mine == 2);
        CHECK(ScoreFiles::remove(stored) && ScoreFiles::remove(second));
        CHECK(!ScoreFiles::remove(src));   // not the user's folder: never removed
        const QString junk = tmp.filePath(QStringLiteral("junk.mid"));
        QFile j(junk);
        CHECK(j.open(QIODevice::WriteOnly));
        j.write("hello");
        j.close();
        CHECK(!ScoreFiles::import(junk, stored, error));
        QDir(ScoreFiles::userFolder()).removeRecursively();
    }
    // --- Genres from folder names, artists, a whole folder imported.
    {
        CHECK(ScoreFiles::genreFromFolder(QStringLiteral("Rock")) == QStringLiteral("Rock"));
        CHECK(ScoreFiles::genreFromFolder(QStringLiteral("Hard_Rock & Metal")) == QStringLiteral("Rock"));
        CHECK(ScoreFiles::genreFromFolder(QStringLiteral("Musique de film")) == QStringLiteral("Film"));
        CHECK(ScoreFiles::genreFromFolder(QStringLiteral("Jeux vidéo")) == QStringLiteral("Video games"));
        CHECK(ScoreFiles::genreFromFolder(QStringLiteral("Christmas Rock")) == QStringLiteral("Christmas"));
        CHECK(ScoreFiles::genreFromFolder(QStringLiteral("Classic rock")) == QStringLiteral("Rock"));
        CHECK(ScoreFiles::genreFromFolder(QStringLiteral("Variété française")) == QStringLiteral("Pop"));
        CHECK(ScoreFiles::genreFromFolder(QStringLiteral("R&B")) == QStringLiteral("Soul"));
        CHECK(ScoreFiles::genreFromFolder(QStringLiteral("Hip-Hop")) == QStringLiteral("Hip-hop"));
        CHECK(ScoreFiles::genreFromFolder(QStringLiteral("Metallica")).isEmpty());   // a word inside a word: no
        CHECK(ScoreFiles::genreFromFolder(QStringLiteral("Poppy")).isEmpty());
        CHECK(ScoreFiles::looksLikeArtist(QStringLiteral("Depeche Mode")));
        CHECK(!ScoreFiles::looksLikeArtist(QStringLiteral("MIDI files")));
        CHECK(!ScoreFiles::looksLikeArtist(QStringLiteral("A")));
        CHECK(!ScoreFiles::looksLikeArtist(QStringLiteral("1990")));
        CHECK(!ScoreFiles::looksLikeArtist(QStringLiteral("Pop")));

        QTemporaryDir tmp;
        const QString root = tmp.filePath(QStringLiteral("Ma collection"));
        rt::audio::MidiFileData d;
        rt::audio::MidiTrack t;
        t.messages = {{0, 0x90, 60, 90}, {480, 0x80, 60, 0}, {0, 0x90, 64, 90}, {480, 0x80, 64, 0}};
        d.tracks = {t};
        const std::vector<uint8_t> b1 = rt::audio::MidiFile::build(d);
        t.messages[2].d1 = 67;
        t.messages[3].d1 = 67;
        d.tracks = {t};
        const std::vector<uint8_t> b2 = rt::audio::MidiFile::build(d);
        const auto put = [&](const QString& rel, const QByteArray& bytes) {
            const QString path = QDir(root).filePath(rel);
            QDir().mkpath(QFileInfo(path).absolutePath());
            QFile f(path);
            CHECK(f.open(QIODevice::WriteOnly));
            f.write(bytes);
        };
        const QByteArray one(reinterpret_cast<const char*>(b1.data()), static_cast<qsizetype>(b1.size()));
        const QByteArray two(reinterpret_cast<const char*>(b2.data()), static_cast<qsizetype>(b2.size()));
        put(QStringLiteral("Rock/Depeche Mode/Enjoy.mid"), one);
        put(QStringLiteral("Rock/Depeche Mode/Copie.mid"), one);           // the same bytes: once only
        put(QStringLiteral("Musique de film/Theme.kar"), two);
        put(QStringLiteral("Divers/broken.mid"), QByteArray("not a midi"));
        put(QStringLiteral("Divers/notes.txt"), QByteArray("not a piece"));  // not looked at
        int counts[3] = {0, 0, 0};
        {
            ScoreFiles::FolderImport job(root);
            const QStringList files = job.files();
            CHECK(files.size() == 4);
            for (const QString& f : files) {
                QString error;
                ++counts[job.add(f, error)];
            }
        }
        CHECK(counts[ScoreFiles::FolderImport::Imported] == 2);
        CHECK(counts[ScoreFiles::FolderImport::AlreadyThere] == 1);
        CHECK(counts[ScoreFiles::FolderImport::Unreadable] == 1);
        int rock = 0, film = 0;
        for (const ScoreFiles::Entry& e : ScoreFiles::library()) {
            if (e.builtIn) continue;
            CHECK(e.path.startsWith(QDir(ScoreFiles::userFolder()).filePath(QStringLiteral("Ma collection/"))));
            CHECK(e.level >= 1 && e.level <= 3);
            if (e.genre == QStringLiteral("Rock")) {
                ++rock;
                CHECK(e.composer == QStringLiteral("Depeche Mode"));
            }
            if (e.genre == QStringLiteral("Film")) {
                ++film;
                CHECK(e.composer.isEmpty());   // "Musique de film" is a genre, not an artist
            }
        }
        CHECK(rock == 1 && film == 1);
        // The same folder again: nothing new.
        {
            ScoreFiles::FolderImport job(root);
            int again = 0;
            for (const QString& f : job.files()) {
                QString error;
                again += job.add(f, error) == ScoreFiles::FolderImport::Imported ? 1 : 0;
            }
            CHECK(again == 0);
        }
        // The user's own folder is never imported into itself.
        CHECK(ScoreFiles::FolderImport(ScoreFiles::userFolder()).files().isEmpty());
        QDir(ScoreFiles::userFolder()).removeRecursively();
    }
    // --- Mutopia: links of a list page, the RDF of a piece, composer names, genres.
    {
        using namespace rt::score::mutopia;
        const QByteArray html = R"(<table><tr><td><a href="../ftp/BachJS/BWV846/bwv-846/bwv-846.mid">.mid file</a></td>
            <td><a href='https://www.mutopiaproject.org/ftp/AbtF/swallows/swallows.mid'>.mid</a></td>
            <td><a href="../ftp/BachJS/BWV846/bwv-846/bwv-846.mid">again</a> <a href="../ftp/x/y.pdf">pdf</a>
            <a href="http://elsewhere.example/notftp/z.mid">not ftp</a></td></tr></table>)";
        const QList<QUrl> links = midiLinks(html, QUrl(QStringLiteral("https://www.mutopiaproject.org/cgibin/make-table.cgi?Instrument=Piano")));
        CHECK(links.size() == 2);
        if (links.size() == 2) {
            CHECK(links[0].toString() == QStringLiteral("https://www.mutopiaproject.org/ftp/BachJS/BWV846/bwv-846/bwv-846.mid"));
            CHECK(rdfFor(links[1]).toString() == QStringLiteral("https://www.mutopiaproject.org/ftp/AbtF/swallows/swallows.rdf"));
        }
        const QByteArray rdf = R"(<?xml version="1.0" encoding="utf-8"?>
<rdf:RDF xmlns:rdf="http://www.w3.org/1999/02/22-rdf-syntax-ns#" xmlns:mp="http://www.mutopiaproject.org/piece-data/0.1/">
  <rdf:Description rdf:about=".">
    <mp:title>When the Swallows Homeward Fly (Agathe)</mp:title>
    <mp:composer>AbtF</mp:composer>
    <mp:for>Voice and Piano</mp:for>
    <mp:style>Song</mp:style>
    <mp:licence>Public Domain</mp:licence>
    <mp:id>Mutopia-2014/11/13-439</mp:id>
  </rdf:Description>
</rdf:RDF>)";
        Piece p;
        CHECK(parseRdf(rdf, p));
        CHECK(p.title == QStringLiteral("When the Swallows Homeward Fly (Agathe)") && p.composer == QStringLiteral("AbtF"));
        CHECK(p.licence == QStringLiteral("Public Domain") && p.style == QStringLiteral("Song"));
        CHECK(!parseRdf("<html>nope</html>", p));
        CHECK(composerName(QStringLiteral("BachJS")) == QStringLiteral("J. S. Bach"));
        CHECK(composerName(QStringLiteral("BeethovenLv")) == QStringLiteral("L. v. Beethoven"));
        CHECK(composerName(QStringLiteral("AbtF")) == QStringLiteral("F. Abt"));
        CHECK(composerName(QStringLiteral("Traditional")) == QStringLiteral("Traditional"));
        CHECK(genreFor(QStringLiteral("Baroque")) == QStringLiteral("Baroque"));
        CHECK(genreFor(QStringLiteral("Popular / Dance")) == QStringLiteral("Pop"));
        CHECK(genreFor(QStringLiteral("Jazz")) == QStringLiteral("Jazz"));
        CHECK(ScoreFiles::genreKeys().contains(genreFor(QStringLiteral("Whatever"))));
    }
    // --- Levels guessed: a nursery song is for beginners, Bach's prelude is not.
    if (argc > 1) {
        const QDir dir(QString::fromLocal8Bit(argv[1]));
        Score easy, harder;
        QString error;
        CHECK(ScoreFiles::load(dir.filePath(QStringLiteral("au-clair-de-la-lune.rsc")), easy, error));
        CHECK(ScoreFiles::load(dir.filePath(QStringLiteral("prelude-en-do.rsc")), harder, error));
        std::printf("levels guessed: %d and %d\n", estimateLevel(easy), estimateLevel(harder));
        CHECK(estimateLevel(easy) == 1);
        CHECK(estimateLevel(harder) >= 2);
        CHECK(easy.genre == "Folk");
    }
    // --- The index: genres of the user's pieces, pieces received from a library (in a sub-folder).
    {
        QTemporaryDir tmp;
        const QString src = tmp.filePath(QStringLiteral("song.musicxml"));
        QFile f(src);
        CHECK(f.open(QIODevice::WriteOnly));
        f.write(kXml);
        f.close();
        QString stored, error;
        CHECK(ScoreFiles::import(src, stored, error, QStringLiteral("Rock")));
        CHECK(ScoreFiles::info(stored).genre == QStringLiteral("Rock"));
        CHECK(ScoreFiles::info(stored).level >= 1);
        ScoreFiles::Entry e = ScoreFiles::info(stored);
        e.genre = QStringLiteral("Pop");
        CHECK(ScoreFiles::setInfo(stored, e));
        // From a library: stored with its credit.
        rt::audio::MidiFileData d;
        rt::audio::MidiTrack t;
        t.messages = {{0, 0x90, 60, 90}, {480, 0x80, 60, 0}};
        d.tracks = {t};
        const std::vector<uint8_t> bytes = rt::audio::MidiFile::build(d);
        ScoreFiles::Entry m;
        m.title = QStringLiteral("Prélude");
        m.composer = QStringLiteral("J. S. Bach");
        m.genre = QStringLiteral("Baroque");
        m.source = QStringLiteral("Mutopia");
        m.licence = QStringLiteral("Public Domain");
        m.url = QStringLiteral("https://www.mutopiaproject.org/ftp/BachJS/x/x.mid");
        QString fromLib;
        CHECK(!ScoreFiles::hasSource(m.url));
        CHECK(ScoreFiles::store(QByteArray(reinterpret_cast<const char*>(bytes.data()), static_cast<qsizetype>(bytes.size())),
                                QStringLiteral("mutopia/BachJS"), QStringLiteral("x?.mid"), m, fromLib, error));
        CHECK(fromLib.endsWith(QStringLiteral("x_.mid")));
        CHECK(ScoreFiles::hasSource(m.url));
        bool sawPop = false, sawLib = false;
        for (const ScoreFiles::Entry& x : ScoreFiles::library()) {
            sawPop = sawPop || (x.path == stored && x.genre == QStringLiteral("Pop"));
            sawLib = sawLib || (x.path == fromLib && x.source == QStringLiteral("Mutopia") && x.title == QStringLiteral("Prélude"));
        }
        CHECK(sawPop && sawLib);
        CHECK(ScoreFiles::remove(fromLib));
        CHECK(!ScoreFiles::hasSource(m.url));
        QDir(ScoreFiles::userFolder()).removeRecursively();
    }
    std::printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
