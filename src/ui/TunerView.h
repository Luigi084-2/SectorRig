// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <QWidget>
#include <vector>

#include "rig/Strings.h"

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;

// The tuner of the guitar and of the bass: how many strings, how they are tuned (standard at first), and a needle for
// the string that is played. A click on a string: only that one; a second click: whichever is played.
class TunerView : public QWidget {
    Q_OBJECT
public:
    explicit TunerView(bool bass, QWidget* parent = nullptr);
    void hear(double hz);                 // 0: nothing clear
    double reference() const;             // A4 (Hz)
    bool muted() const;
    static QString noteName(int midi);
    static QString tuningName(const rt::rig::Tuning& t);

signals:
    void muteChanged();

protected:
    void changeEvent(QEvent* e) override;

private:
    class Dial;
    void retranslate();
    void fillTunings();
    void chosen();
    QString key(const char* name) const;
    bool m_bass;
    QComboBox *m_strings, *m_tuning;
    QDoubleSpinBox* m_a4;
    QCheckBox* m_mute;
    QLabel *m_stringsLabel, *m_tuningLabel, *m_a4Label;
    Dial* m_dial;
    std::vector<rt::rig::Tuning> m_all;
};
