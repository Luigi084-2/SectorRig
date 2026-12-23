// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <QDialog>

namespace rt::audio {
class Engine;
}
class QCheckBox;
class QComboBox;
class QLabel;
class QPushButton;

// The sound output: which device (the system's default or one chosen), the size of a buffer (the delay between
// a key and its sound), and on Windows the exclusive mode. Applied at once, kept in the settings, and the delay
// really obtained shown with the period measured on the audio thread.
class AudioOutputDialog : public QDialog {
    Q_OBJECT
public:
    explicit AudioOutputDialog(rt::audio::Engine* engine, QWidget* parent = nullptr);

    // The choice kept in the settings, given to the engine (at start, before the sound opens).
    static void applySaved(rt::audio::Engine* engine);

private:
    void fillDevices();
    void fillBuffers();
    void apply();
    bool asioChosen() const;
    class QPushButton* m_panel = nullptr;
    void showKind();                      // what makes sense for this output
    void showResult();

    rt::audio::Engine* m_engine;
    QComboBox* m_device = nullptr;
    QComboBox* m_buffer = nullptr;
    QCheckBox* m_exclusive = nullptr;
    QLabel* m_result = nullptr;
    QLabel* m_verdict = nullptr;
    QPushButton* m_apply = nullptr;
};
