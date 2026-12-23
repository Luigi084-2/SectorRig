// SPDX-License-Identifier: GPL-3.0-or-later
#include "MixHand.h"

#include <QTimer>
#include <algorithm>
#include <cmath>
#include <cstdlib>

#include "Knob.h"

using namespace rt::arrange;

MixHand::MixHand(Arrange& a, QObject* parent) : QObject(parent), m_arrange(a) {
    m_idle.setSingleShot(true);
    m_idle.setInterval(500);
    connect(&m_idle, &QTimer::timeout, this, &MixHand::let);
}

void MixHand::bind(Knob* knob, int track, int fx, int param) {
    connect(knob, &Knob::grabbed, this, [this, track, fx, param] { grab(track, fx, param); });
    connect(knob, &Knob::turned, this, [this, track, fx, param](double v) { move(track, fx, param, v); });
    connect(knob, &Knob::released, this, &MixHand::let);
}

void MixHand::grab(int track, int fx, int param) {
    if (!m_firm) let();
    m_firm = true;
    m_held.push_back({track, fx, param});
    m_arrange.hold(track, fx, param, m_write);
}

void MixHand::move(int track, int fx, int param, double value) {
    if (!m_arrange.holding(track, fx, param)) {
        if (!m_firm) let();
        m_held.push_back({track, fx, param});
        m_arrange.hold(track, fx, param, m_write);
    }
    if (!m_firm) m_idle.start();
    m_arrange.setKnob(track, fx, param, static_cast<float>(value));
    if (m_write && !m_arrange.playing()) {           // stopped: a point at the playhead
        if (!m_noted) m_arrange.remember();
        m_noted = true;
        Curve c;
        for (const Track& t : m_arrange.tracks()) if (t.id == track) if (const Curve* old = t.curve(fx, param)) c = *old;
        c.fx = fx;
        c.param = param;
        const int64_t at = m_arrange.position();
        std::erase_if(c.points, [at](const Point& p) { return std::llabs(p.at - at) < kRate / 100; });
        c.points.push_back({at, static_cast<float>(value)});
        m_arrange.setCurve(track, c);
    }
    emit changed();
}

void MixHand::let() {
    m_idle.stop();
    m_firm = false;
    if (m_held.empty()) return;
    const std::vector<Held> held = std::move(m_held);
    m_held.clear();
    const bool noted = m_noted;
    m_noted = false;
    const bool played = m_arrange.playing();
    m_arrange.release();
    if (m_write && (noted || played)) for (const Held& h : held) emit wrote(h.track, h.fx, h.param);
}
