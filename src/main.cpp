// SPDX-License-Identifier: GPL-3.0-or-later
// SectorRig: free software for the Arturia MiniLab 3. Copyright (c) 2026 Luigi LAPLACE and contributors.
#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QIcon>
#include <QPainter>
#include <QPalette>
#include <QPixmap>
#include <QScreen>
#include <QSettings>
#include <QSplashScreen>
#include <QSslSocket>
#include <QTimer>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include "audio/Engine.h"
#include "audio/Exporter.h"
#include "score/ScoreFiles.h"
#include "audio/Sounds.h"
#include "audio/Synth.h"
#include "core/Languages.h"
#include "core/TsTranslator.h"
#include "core/Version.h"
#include "device/MidiPorts.h"
#include "device/MiniLabDevice.h"
#include "device/OledText.h"
#include "ui/MainWindow.h"
#include "ui/Translation.h"

namespace {

bool hasArg(int argc, char* argv[], const char* a) {
    for (int i = 1; i < argc; ++i)
        if (std::strcmp(argv[i], a) == 0) return true;
    return false;
}

// Splash screen: the logo with its name (src/resources/images/splash.png) and the version written on it.
QPixmap splashPixmap() {
    QPixmap pix(QStringLiteral(":/images/splash.png"));
    if (pix.isNull()) return pix;
    QPainter p(&pix);
    p.setRenderHint(QPainter::TextAntialiasing);
    QFont f = p.font();
    f.setPixelSize(qMax(14, pix.height() / 34));
    p.setFont(f);
    p.setPen(QColor(0xa8, 0xb0, 0xba));
    const int m = pix.height() / 40;
    p.drawText(pix.rect().adjusted(m, m, -m, -m), Qt::AlignRight | Qt::AlignBottom,
               QStringLiteral(SECTORRIG_VERSION_LABEL));   // the licence is on the logo
    return pix;
}

// Self-test of an installed copy (used by the packaging scripts before anything is published):
// Qt display plugin, MIDI system compiled in, labsupport, translations, TLS (updates), audio system, sound
// bank and synthesizer, images.
// Exit code 0 when everything is right; the details go to the file given after --selftest (optional).
int selfTest(int argc, char* argv[]) {
    QString report;
    int code = 0;
    auto line = [&report](const QString& s) { report += s + QLatin1Char('\n'); };
    line(QStringLiteral("SectorRig %1 (%2)").arg(QStringLiteral(SECTORRIG_VERSION_LABEL), QStringLiteral(SECTORRIG_VERSION_STRING)));
    QString reportPath;
    for (int i = 1; i + 1 < argc; ++i)
        if (std::strcmp(argv[i], "--selftest") == 0 && argv[i + 1][0] != '-') reportPath = QString::fromLocal8Bit(argv[i + 1]);
#ifdef _WIN32
    // Display plugin checked BEFORE the application is created (otherwise Qt shows a blocking error box).
    const QString exeDir = QFileInfo(QString::fromLocal8Bit(argv[0])).absolutePath();
    if (!QFile::exists(exeDir + QStringLiteral("/platforms/qwindows.dll"))) {
        line(QStringLiteral("ERROR: platforms/qwindows.dll missing next to sectorrig.exe"));
        code = 2;
    }
#endif
    if (code == 0) {
        QApplication app(argc, argv);
        line(QStringLiteral("Qt %1, platform %2").arg(QString::fromLatin1(qVersion()), QGuiApplication::platformName()));
        line(QStringLiteral("Architecture: %1 bits").arg(sizeof(void*) * 8));

        const QStringList midi = rt::device::MiniLabDevice::compiledBackends();
        if (midi.isEmpty() || (midi.size() == 1 && midi.first().contains(QLatin1String("Dummy"), Qt::CaseInsensitive))) {
            line(QStringLiteral("ERROR: no MIDI system compiled in (%1)").arg(midi.join(QStringLiteral(", "))));
            code = 3;
        } else {
            line(QStringLiteral("MIDI: %1").arg(midi.join(QStringLiteral(", "))));
        }

        const rt::device::PortMatch m = rt::device::identifyPort("Minilab3:Minilab3 MIDI 24:0");
        if (!m.model || m.roles != (CS_ROLE_KEYS | CS_ROLE_CONTROLS | CS_ROLE_DISPLAY)) {
            line(QStringLiteral("ERROR: labsupport does not recognise the MiniLab 3"));
            code = 4;
        } else {
            line(QStringLiteral("labsupport: %1 recognised").arg(QString::fromUtf8(m.model->name)));
        }
        if (rt::device::toOledAscii("Привет Réglages") != "Privet Reglages") {
            line(QStringLiteral("ERROR: display transliteration"));
            code = 4;
        }

        QStringList langs;
        for (const rt::core::Language& l : rt::core::languages()) {
            const QString res = rt::core::translationResource(l.code);
            if (res.isEmpty()) continue;
            rt::core::TsTranslator t;
            QString err;
            if (!t.loadTs(res, &err) || t.isEmpty()) {
                line(QStringLiteral("ERROR: translation %1 unreadable (%2)").arg(l.code, err));
                code = 5;
            } else {
                langs << QStringLiteral("%1 %2").arg(l.code).arg(t.count());
            }
        }
        line(QStringLiteral("Translations: %1").arg(langs.join(QStringLiteral(", "))));

        // TLS: https for the update checks. Without it, no update can be found.
        if (QSslSocket::supportsSsl()) {
            line(QStringLiteral("TLS (https): OK (%1, %2)").arg(QSslSocket::activeBackend(), QSslSocket::sslLibraryVersionString()));
        } else {
            line(QStringLiteral("ERROR: TLS (https) unavailable: Qt tls plugin missing (available: %1)")
                     .arg(QSslSocket::availableBackends().join(QStringLiteral(", "))));
            code = 6;
        }
        // Sound: an audio system compiled in, the sound bank shipped, and a note actually rendered
        // (offline: the build machines have no sound card).
        const QStringList audio = rt::audio::Engine::compiledAudioSystems();
        if (audio.isEmpty()) {
            line(QStringLiteral("ERROR: no audio system compiled in"));
            code = 8;
        } else {
            line(QStringLiteral("Audio: %1").arg(audio.join(QStringLiteral(", "))));
        }
        const QString bank = rt::audio::Engine::findBank();
        if (bank.isEmpty()) {
            line(QStringLiteral("ERROR: no sound bank (looked in: %1)").arg(rt::audio::Engine::bankCandidates().join(QStringLiteral(", "))));
            code = 9;
        } else {
            rt::audio::Synth synth(48000);
            std::string error;
            std::vector<std::string> files{QFile::encodeName(bank).toStdString()};
            const QString synth80 = rt::audio::Engine::synth80Bank(bank);
            if (!synth80.isEmpty()) files.push_back(QFile::encodeName(synth80).toStdString());
            if (!synth.load(files, error)) {
                line(QStringLiteral("ERROR: sound bank %1 unreadable: %2").arg(bank, QString::fromStdString(error)));
                code = 9;
            } else {
                if (!synth.sounds().empty()) {
                    synth.select(0, synth.sounds().front());
                    synth.noteOn(0, 60, 100);
                } else {
                    synth.select(9, synth.drumKits().front());
                    synth.noteOn(9, 36, 100);
                }
                std::vector<float> buf(4800 * 2);
                synth.render(buf.data(), 4800);
                float peak = 0;
                for (float v : buf) peak = qMax(peak, qAbs(v));
                if (peak < 0.001f) {
                    line(QStringLiteral("ERROR: the synthesizer renders silence (%1)").arg(bank));
                    code = 9;
                } else {
                    line(QStringLiteral("Sounds: %1 (%2 sounds, %3 drum kits), test note peak %4")
                             .arg(bank).arg(synth.sounds().size()).arg(synth.drumKits().size()).arg(peak, 0, 'f', 3));
                }
                // Ritournelle 80s, computed at build time: always shipped.
                int synth80 = 0;
                for (const rt::audio::Sound& s : synth.sounds()) synth80 += s.sfont == rt::audio::Sound::kSynth80Bank ? 1 : 0;
                if (synth.bankCount() < 2 || synth80 == 0) {
                    line(QStringLiteral("ERROR: the Ritournelle 80s bank is missing next to %1").arg(bank));
                    code = 9;
                } else {
                    line(QStringLiteral("80s synths: %1 sounds").arg(synth80));
                }
            }
        }
        // Scores shipped (Qt resources).
        {
            int shipped = 0;
            for (const auto& e : rt::score::ScoreFiles::library()) shipped += e.builtIn ? 1 : 0;
            if (shipped < 10) {
                line(QStringLiteral("ERROR: scores missing (%1 found)").arg(shipped));
                code = 11;
            } else {
                line(QStringLiteral("Scores: %1 pieces shipped").arg(shipped));
            }
        }
        // Files: the formats this libsndfile can write. The Windows and macOS packages ship all three.
        {
            using rt::audio::ExportOptions;
            using rt::audio::Exporter;
            QStringList have, missing;
            for (auto f : {ExportOptions::Flac, ExportOptions::OggOpus, ExportOptions::Mp3})
                (Exporter::available(f) ? have : missing) << QString::fromLatin1(Exporter::extension(f));
            line(QStringLiteral("Export: %1%2").arg(have.join(QStringLiteral(", ")),
                                                     missing.isEmpty() ? QString() : QStringLiteral(" (not available: %1)").arg(missing.join(QStringLiteral(", ")))));
#if defined(_WIN32) || defined(__APPLE__)
            if (!missing.isEmpty()) {
                line(QStringLiteral("ERROR: export formats missing"));
                code = 10;
            }
#else
            if (have.isEmpty()) {
                line(QStringLiteral("ERROR: no export format"));
                code = 10;
            }
#endif
        }
        if (splashPixmap().isNull() || QIcon(QStringLiteral(":/images/sectorrig.png")).isNull()) {
            line(QStringLiteral("ERROR: images (splash screen, icon) missing"));
            code = 7;
        } else {
            line(QStringLiteral("Images: OK"));
        }
    }
    line(code == 0 ? QStringLiteral("RESULT: OK") : QStringLiteral("RESULT: FAILED (code %1)").arg(code));
    if (!reportPath.isEmpty()) {
        QFile f(reportPath);
        if (f.open(QIODevice::WriteOnly | QIODevice::Text)) f.write(report.toUtf8());
    }
    return code;
}

} // namespace

int main(int argc, char* argv[]) {
    if (hasArg(argc, argv, "--selftest")) return selfTest(argc, argv);

#if !defined(_WIN32) && !defined(__APPLE__)
    // The AppImage ships the X11 (xcb) display plugin: under Wayland (Fedora KDE) it goes through XWayland,
    // unless the user chose a platform. A build from source uses the system's Qt and its plugins.
    if (qEnvironmentVariableIsSet("APPIMAGE") && qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM")) qputenv("QT_QPA_PLATFORM", "xcb");
#endif
    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("SectorRig"));
    QApplication::setOrganizationName(QStringLiteral("SectorRig"));
    QApplication::setApplicationVersion(QStringLiteral(SECTORRIG_VERSION_STRING));
    QApplication::setWindowIcon(QIcon(QStringLiteral(":/images/sectorrig.png")));
    QGuiApplication::setDesktopFileName(QStringLiteral("sectorrig"));

    // SectorRig has its own look, dark like the gear it draws, the same on every system.
    QApplication::setStyle(QStringLiteral("Fusion"));
    {
        QPalette p;
        const QColor text(0xe9, 0xea, 0xee), window(0x1f, 0x22, 0x29), base(0x17, 0x19, 0x1f), button(0x33, 0x38, 0x43), accent(0xff, 0x8a, 0x1f);
        for (auto role : {QPalette::WindowText, QPalette::Text, QPalette::ButtonText, QPalette::ToolTipText}) p.setColor(role, text);
        p.setColor(QPalette::Window, window);
        p.setColor(QPalette::Base, base);
        p.setColor(QPalette::AlternateBase, QColor(0x25, 0x28, 0x30));
        p.setColor(QPalette::Button, button);
        p.setColor(QPalette::ToolTipBase, QColor(0x2c, 0x30, 0x3a));
        p.setColor(QPalette::Highlight, accent);
        p.setColor(QPalette::HighlightedText, QColor(0x14, 0x14, 0x14));
        p.setColor(QPalette::Link, QColor(0x6f, 0xb1, 0xff));
        p.setColor(QPalette::LinkVisited, QColor(0xb6, 0x9c, 0xff));
        p.setColor(QPalette::PlaceholderText, QColor(0x8d, 0x95, 0xa3));
        p.setColor(QPalette::BrightText, Qt::white);
        for (auto role : {QPalette::WindowText, QPalette::Text, QPalette::ButtonText}) p.setColor(QPalette::Disabled, role, QColor(0x76, 0x7d, 0x8a));
        p.setColor(QPalette::Disabled, QPalette::Highlight, QColor(0x4a, 0x50, 0x5c));
        QApplication::setPalette(p);
    }

    Translation::apply(rt::core::resolveLanguage(Translation::setting()));

    // Splash screen (at least 1.5 s) while the main window gets ready. --no-splash turns it off.
    std::unique_ptr<QSplashScreen> splash;
    QElapsedTimer shown;
    if (!hasArg(argc, argv, "--no-splash")) {
        QPixmap pix = splashPixmap();
        if (!pix.isNull()) {
            const QScreen* screen = QGuiApplication::primaryScreen();
            const QSize avail = screen ? screen->availableGeometry().size() : QSize(1280, 800);
            // The logo is about square: held by the height of the screen too.
            const qreal target = qMin(520.0, qMin(avail.width() * 0.55, avail.height() * 0.65 * pix.width() / pix.height()));
            pix.setDevicePixelRatio(qMax<qreal>(1.0, pix.width() / target));
            splash = std::make_unique<QSplashScreen>(pix, Qt::WindowStaysOnTopHint | Qt::FramelessWindowHint);
            splash->show();
            shown.start();
            app.processEvents();
        }
    }

    MainWindow w;
    const auto start = [&w] {
        w.show();
        w.startDevice();
    };
    if (splash) {
        const int remaining = static_cast<int>(qMax<qint64>(0, 1500 - shown.elapsed()));
        QTimer::singleShot(remaining, &w, [&w, &splash, start] {
            start();
            splash->finish(&w);
        });
    } else {
        start();
    }
    return app.exec();
}
