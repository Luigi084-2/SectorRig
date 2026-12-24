// SPDX-License-Identifier: GPL-3.0-or-later
#include <QtTest>
#include "core/UpdateInfo.h"
#include "core/Version.h"

using namespace rt::core;

namespace {
const char* kSample = "{\n  \"tag_name\": \"v0.0.14\", \"name\": \"SectorRig alpha 0.14\", \"draft\": false, \"prerelease\": false,\n  \"html_url\": \"https://github.com/Luigi084-2/SectorRig/releases/tag/v0.0.14\",\n  \"body\": \"### Mises à jour automatiques\\n- vérification au démarrage\",\n  \"assets\": [\n    {\"name\": \"SectorRig-alpha-0.14-portable.zip\", \"size\": 10, \"browser_download_url\": \"https://x/zip\"},\n    {\"name\": \"SectorRig-alpha-0.14-x86_64.AppImage\", \"size\": 47185920, \"browser_download_url\": \"https://x/appimage\"},\n    {\"name\": \"SectorRig-Setup-alpha-0.14.exe\", \"size\": 41943040, \"browser_download_url\": \"https://x/setup\"},\n    {\"name\": \"SectorRig-0.0.14-macos-universal.dmg\", \"size\": 99614720, \"browser_download_url\": \"https://x/dmg\"}\n  ]\n}";
}

class TestUpdate : public QObject {
    Q_OBJECT
private slots:
    void versions();
    void releaseForEachPlatform();
    void invalidReplies();
    void currentVersionIsParsable();
};

void TestUpdate::versions() {
    QCOMPARE(parseVersion(QStringLiteral("v0.0.14")).toString(), QStringLiteral("0.0.14"));
    QCOMPARE(parseVersion(QStringLiteral("0.1.2-alpha")).toString(), QStringLiteral("0.1.2"));
    QCOMPARE(parseVersion(QStringLiteral("V1.20.3")).toString(), QStringLiteral("1.20.3"));
    QVERIFY(!parseVersion(QStringLiteral("alpha 0.14")).valid());
    QVERIFY(!parseVersion(QStringLiteral("v0.14")).valid());
    QVERIFY(!parseVersion(QString()).valid());
    // Comparaison numérique, pas alphabétique : 0.0.10 > 0.0.9
    QVERIFY(isNewer(parseVersion(QStringLiteral("v0.0.10")), parseVersion(QStringLiteral("0.0.9"))));
    QVERIFY(isNewer(parseVersion(QStringLiteral("v0.1.0")), parseVersion(QStringLiteral("0.0.99"))));
    QVERIFY(!isNewer(parseVersion(QStringLiteral("v0.0.13")), parseVersion(QStringLiteral("0.0.13"))));
    QVERIFY(!isNewer(parseVersion(QStringLiteral("v0.0.12")), parseVersion(QStringLiteral("0.0.13"))));
    QVERIFY(!isNewer(parseVersion(QStringLiteral("n'importe quoi")), parseVersion(QStringLiteral("0.0.1"))));
}

void TestUpdate::releaseForEachPlatform() {
    ReleaseInfo w, l;
    QVERIFY(parseRelease(kSample, Platform::Windows, w));
    QCOMPARE(w.version.toString(), QStringLiteral("0.0.14"));
    QCOMPARE(w.title, QStringLiteral("SectorRig alpha 0.14"));
    QCOMPARE(w.assetName, QStringLiteral("SectorRig-Setup-alpha-0.14.exe"));
    QCOMPARE(w.assetUrl, QStringLiteral("https://x/setup"));
    QCOMPARE(w.assetSize, qint64(41943040));
    QVERIFY(w.notes.contains(QStringLiteral("Mises à jour")));
    QVERIFY(parseRelease(kSample, Platform::Linux, l));
    QCOMPARE(l.assetName, QStringLiteral("SectorRig-alpha-0.14-x86_64.AppImage"));
    QCOMPARE(l.assetSize, qint64(47185920));
    ReleaseInfo m;
    QVERIFY(parseRelease(kSample, Platform::MacOS, m));
    QCOMPARE(m.assetName, QStringLiteral("SectorRig-0.0.14-macos-universal.dmg"));
    QCOMPARE(m.assetUrl, QStringLiteral("https://x/dmg"));
    QCOMPARE(m.assetSize, qint64(99614720));
    // Version publiée sans .dmg (compilation macOS en échec) : pas de fichier, la page de la version sera ouverte.
    ReleaseInfo none;
    QVERIFY(parseRelease(R"({"tag_name":"v0.0.20","assets":[{"name":"SectorRig-Setup-alpha-0.20.exe","size":1,"browser_download_url":"https://x/s"}]})",
                         Platform::MacOS, none));
    QVERIFY(none.assetUrl.isEmpty());
    // The Intel image while there is no universal one; the universal one as soon as it is there, in any order.
    const auto two = [](const char* a, const char* b) {
        return QByteArray(R"({"tag_name":"v0.8.0","assets":[)") + R"({"name":"SectorRig-0.8.0-macos-)" + a + R"(.dmg","size":1,"browser_download_url":"https://x/)" + a + R"("},{"name":")" + b + R"(","size":1,"browser_download_url":"https://x/other"}]})";
    };
    ReleaseInfo mac;
    QVERIFY(parseRelease(two("intel", "x.exe"), Platform::MacOS, mac));
    QCOMPARE(mac.assetUrl, QStringLiteral("https://x/intel"));
    QVERIFY(parseRelease(two("intel", "SectorRig-0.8.0-macos-universal.dmg"), Platform::MacOS, mac));
    QCOMPARE(mac.assetName, QStringLiteral("SectorRig-0.8.0-macos-universal.dmg"));
    QVERIFY(parseRelease(two("universal", "SectorRig-0.8.0-macos-intel.dmg"), Platform::MacOS, mac));
    QCOMPARE(mac.assetUrl, QStringLiteral("https://x/universal"));
}

void TestUpdate::invalidReplies() {
    ReleaseInfo r;
    QString err;
    QVERIFY(!parseRelease("<html>rate limit</html>", Platform::Linux, r, &err));
    QVERIFY(!err.isEmpty());
    QVERIFY(!parseRelease(R"({"tag_name":"latest","assets":[]})", Platform::Linux, r, &err));
    QVERIFY(!parseRelease(R"({"tag_name":"v0.0.20","draft":true})", Platform::Linux, r, &err));
    // Version sans fichier pour la plateforme : lisible, mais sans téléchargement direct.
    QVERIFY(parseRelease(R"({"tag_name":"v0.0.20","assets":[]})", Platform::Windows, r, &err));
    QVERIFY(r.assetUrl.isEmpty());
}

void TestUpdate::currentVersionIsParsable() {
    // L'étiquette git attendue pour cette version doit être reconnue (sinon jamais de mise à jour).
    QVERIFY(parseVersion(QStringLiteral("v" SECTORRIG_VERSION_STRING)).valid());
}

QTEST_GUILESS_MAIN(TestUpdate)
#include "test_update.moc"
