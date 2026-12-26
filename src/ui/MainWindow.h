// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <array>

#include <QColor>
#include <QHash>
#include <QMainWindow>
#include <QPointer>
#include <QString>

class QAction;
class QActionGroup;
class QLabel;
class QMenu;
class QPushButton;
class QTimer;
class DiagnosticDialog;
class LoopPanel;
class SoundPanel;
class SurfaceView;
class Updater;

namespace rt::audio { class Engine; }
namespace rt::device { class MiniLabDevice; }

// Main window: the home screen (HomeView), then a page for each instrument: guitar, bass and voice (RigPanel), the
// MIDI keyboard (its state, the sounds, the loop, the scores, the MiniLab drawn live) and the arrangements
// (ArrangePanel); and the menus (language, MIDI diagnostic, updates). Everything written here is translated (tr) and written again
// when the language changes.
class SfzLibraryDialog;
class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(QWidget* parent = nullptr);
    ~MainWindow() override;

    // Searches the keyboard and checks for updates (called once the window is shown).
    void startDevice();

protected:
    void changeEvent(QEvent* e) override;
    void dragEnterEvent(QDragEnterEvent* e) override;   // a piece dropped anywhere: imported
    void dropEvent(QDropEvent* e) override;

private:
    void buildMenus();
    void showSfzLibrary();
    // Projects (.srig files) and the session: what was there when SectorRig closed (or 2 s after
    // the last change, in case the computer stops) comes back at the next launch.
    void newProject();
    void openProject();
    bool saveProject(bool choosePath);   // false: not saved (cancelled or failed)
    void saveSession();
    void restoreSession();
    void projectEdited();
    void showTitle();
    void retranslate();
    void refreshStatus();
    void refreshHint();
    void refreshControllerMenu();          // its title and entries, "(plugged in)" up to date                    // the help line under the window, for the keyboard plugged in
    void showProblem(const QString& message);
    void about();
    void openDiagnostic();
    void chooseLanguage(const QString& code);
    // Text for the device's display: the translation when it can be written in Latin letters, else the
    // English source text (the display only has ASCII).
    QString oled(const char* source) const;
    void sendDisplay(const QString& line1, const QString& line2);
    void showHome();              // the sound of the keys on the display (or "SectorRig / Ready to play")
    void showValue(bool fader, int value, const QString& line1);
    void showLoop();              // the state of the loop on the display, for a moment   // a level bar, then home again
    void showBriefly();           // the text just shown stays 2.5 s, then the display goes back home
    void lightPads();
    QColor loopPadColor(int slot) const;   // pads 9-16: the layer's colour, dim if muted, blinking if recording
    void updateLoopPads();                 // sends only what changed
    QString transportName(int button) const;

    rt::device::MiniLabDevice* m_device = nullptr;
    rt::audio::Engine* m_engine = nullptr;
    SoundPanel* m_sounds = nullptr;
    LoopPanel* m_loop = nullptr;
    class ScorePanel* m_scores = nullptr;
    class QTabWidget* m_tabs = nullptr;
    // The pages. PAGE: a Place (InstrumentModels.h), or -1 for the home screen.
    void goTo(int page);
    void tickHeader();
    void sendToArrangement(bool loop);
    int m_page = -1;
    bool m_pedalDown = false;
    class HomeView* m_homeView = nullptr;
    class QStackedWidget* m_pages = nullptr;
    class QWidget* m_header = nullptr;
    std::array<class RigPanel*, 3> m_rigs{};
    class ArrangePanel* m_arrangePanel = nullptr;
    class AlbumPanel* m_albumPanel = nullptr;
    class VinylPanel* m_vinylPanel = nullptr;
    void mixToAlbum();
    QPushButton *m_back = nullptr, *m_toArrange = nullptr, *m_toAlbum = nullptr, *m_loopToArrange = nullptr, *m_takeToArrange = nullptr, *m_stopLoop = nullptr, *m_playTracks = nullptr;
    QLabel *m_pageIcon = nullptr, *m_pageName = nullptr, *m_pageInfo = nullptr;
    QMenu* m_placesMenu = nullptr;
    std::array<QAction*, 8> m_places{};
    QAction* m_importPiece = nullptr;
    QAction* m_importFolder = nullptr;
    QAction* m_exportMidi = nullptr;
    QTimer* m_blinkTimer = nullptr;
    QTimer* m_lampTimer = nullptr;          // the transport lamps, the metronome's beat
    QHash<int, QRgb> m_lampsSent;           // by cs_button: what the keyboard shows, sent once
    void updateLamps();
    bool m_blink = false;
    QColor m_loopPadSent[8];
    qint64 m_loopPadDown[8] = {};          // when each pad 9-16 was pressed (ms)
    SurfaceView* m_surface = nullptr;
    Updater* m_updater = nullptr;
    QPointer<DiagnosticDialog> m_diagnostic;
    QTimer* m_home = nullptr;

    QLabel* m_title = nullptr;
    QLabel* m_status = nullptr;
    QLabel* m_hint = nullptr;
    QPushButton* m_reconnect = nullptr;
    QString m_problem;

    QMenu* m_fileMenu = nullptr;
    QMenu* m_keyboardMenu = nullptr;
    QMenu* m_languageMenu = nullptr;
    QMenu* m_loopMenu = nullptr;
    QAction* m_loopRecord = nullptr;
    QAction* m_loopPlay = nullptr;
    QAction* m_loopUndo = nullptr;
    QAction* m_loopRedo = nullptr;
    QAction* m_loopQuantize = nullptr;
    QAction* m_loopClear = nullptr;
    QAction* m_loopCopy = nullptr;
    QAction* m_loopPaste = nullptr;
    QAction* m_loopDuplicate = nullptr;
    QAction* m_loopRemoveBlock = nullptr;
    QMenu* m_helpMenu = nullptr;
    QAction* m_quit = nullptr;
    QAction* m_audioOutput = nullptr;
    QAction* m_sfzInstruments = nullptr;
    QAction* m_sfzLibraryAction = nullptr;
    SfzLibraryDialog* m_sfzLibrary = nullptr;   // kept: it can go on working once closed
    QAction* m_takeAction = nullptr;
    QAction* m_newProject = nullptr;
    QAction* m_openProject = nullptr;
    QAction* m_saveProject = nullptr;
    QAction* m_saveProjectAs = nullptr;
    QString m_projectPath;                 // the file the project was opened from or saved to, or empty
    QTimer* m_autosave = nullptr;
    QAction* m_exportTake = nullptr;
    QAction* m_exportLoop = nullptr;
    QAction* m_reconnectAction = nullptr;
    QAction* m_diagnosticAction = nullptr;
    QAction* m_showNames = nullptr;
    QAction* m_fixedVelocity = nullptr;
    std::array<int, 9> m_endlessKnob{64, 64, 64, 64, 64, 64, 64, 64, 64};   // knobs with no setting of their own
    QMenu* m_controllerMenu = nullptr;     // which keyboard to take when several are plugged in
    QActionGroup* m_controllers = nullptr;
    QAction* m_controllerAuto = nullptr;
    QAction* m_controllerMiniLab = nullptr;
    QAction* m_controllerKeyLab = nullptr;
    QAction* m_controllerKeyLabMk3 = nullptr;
    QAction* m_controllerMiniLab37 = nullptr;
    QAction* m_systemLanguage = nullptr;
    QActionGroup* m_languages = nullptr;
    QAction* m_checkUpdates = nullptr;
    QAction* m_autoUpdates = nullptr;
    QAction* m_translate = nullptr;
    QAction* m_site = nullptr;
    QAction* m_report = nullptr;
    QAction* m_about = nullptr;
};
