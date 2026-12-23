// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <QObject>
#include <QTimer>
#include <vector>

#include "arrange/Arrange.h"

class Knob;

// Every knob and fader of the mix goes through here: one in the hand stops following its automation, and with "Write"
// what it does is kept. Turned by the wheel or the keys, it is let go a moment after.
class MixHand : public QObject {
    Q_OBJECT
public:
    explicit MixHand(rt::arrange::Arrange& a, QObject* parent = nullptr);
    void setWrite(bool on) { m_write = on; }
    bool write() const { return m_write; }
    void bind(Knob* knob, int track, int fx, int param);
    void grab(int track, int fx, int param);
    void move(int track, int fx, int param, double value);
    void let();
    void tick() { m_arrange.follow(); }

signals:
    void changed();                                  // a value
    void wrote(int track, int fx, int param);        // an automation

private:
    struct Held { int track, fx, param; };
    rt::arrange::Arrange& m_arrange;
    std::vector<Held> m_held;
    QTimer m_idle;
    bool m_write = false, m_firm = false, m_noted = false;
};
