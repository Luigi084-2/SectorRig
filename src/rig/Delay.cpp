// SPDX-License-Identifier: GPL-3.0-or-later
#include "rig/Delay.h"

#include <algorithm>
#include <cmath>

namespace rt::rig {

DelayProbe::DelayProbe() { m_heard.reserve(192000 * 4); }

void DelayProbe::start(unsigned rate) {
    if (running() || rate < 8000) return;
    m_rate = rate;
    // 20 ms, sliding from 600 to 3000 Hz: unlike itself a little earlier or later, and any loudspeaker plays it.
    m_sound.assign(rate / 50, 0.0f);
    const double n = static_cast<double>(m_sound.size()), pi = 3.14159265358979;
    for (size_t i = 0; i < m_sound.size(); ++i) {
        const double t = static_cast<double>(i) / rate, u = static_cast<double>(i) / n;
        m_sound[i] = static_cast<float>(.4 * .5 * (1 - std::cos(2 * pi * u)) * std::sin(2 * pi * (600 * t + 2400 * t * t * rate / n / 2)));
    }
    m_total = place(kSounds - 1) + rate / 2;
    m_heard.assign(m_total, 0.0f);
    m_at.store(0);
    m_done.store(false);
    m_running.store(true, std::memory_order_release);
}

double DelayProbe::progress() const { return m_total ? static_cast<double>(m_at.load()) / static_cast<double>(m_total) : 0; }

void DelayProbe::hear(const float* x, unsigned frames) {
    if (!running()) return;
    const size_t at = m_at.load(std::memory_order_relaxed);
    for (unsigned i = 0; i < frames && at + i < m_total; ++i) m_heard[at + i] = x[i];
}

void DelayProbe::render(float* out, unsigned frames) {
    if (!running()) return;
    const size_t at = m_at.load(std::memory_order_relaxed);
    for (int s = 0; s < kSounds; ++s) {
        const size_t p = place(s);
        for (size_t i = std::max(at, p); i < std::min(at + frames, p + m_sound.size()); ++i) {
            out[2 * (i - at)] += m_sound[i - p];
            out[2 * (i - at) + 1] += m_sound[i - p];
        }
    }
    m_at.store(at + frames, std::memory_order_release);
    if (at + frames >= m_total) { m_done.store(true, std::memory_order_release); m_running.store(false, std::memory_order_release); }
}

double DelayProbe::result() const {
    if (!done()) return -1;
    const size_t n = m_sound.size(), lags = m_rate * kLongest / 1000;
    double own = 0;
    for (float v : m_sound) own += static_cast<double>(v) * v;
    std::vector<double> found;
    for (int s = 0; s < kSounds; ++s) {
        const float* x = &m_heard[place(s)];
        double power = 0, best = 0;
        size_t where = 0;
        for (size_t i = 0; i < n; ++i) power += static_cast<double>(x[i]) * x[i];
        for (size_t lag = 0; lag < lags && place(s) + lag + n < m_heard.size(); ++lag) {
            double c = 0;
            for (size_t i = 0; i < n; ++i) c += static_cast<double>(x[lag + i]) * m_sound[i];
            // How much it looks like the sound, however loud, either way up. Silence looks like nothing.
            const double like = power > 1e-9 ? std::fabs(c) / std::sqrt(power * own) : 0;
            if (like > best) { best = like; where = lag; }
            power += static_cast<double>(x[lag + n]) * x[lag + n] - static_cast<double>(x[lag]) * x[lag];
        }
        if (best > .5) found.push_back(static_cast<double>(where));
    }
    if (found.size() < 4) return -1;
    std::sort(found.begin(), found.end());
    const double middle = found[found.size() / 2];
    double sum = 0;
    int close = 0;
    for (double f : found) if (std::fabs(f - middle) <= static_cast<double>(m_rate) / 1000) { sum += f; ++close; }
    return close >= 4 ? sum / close : -1;
}

} // namespace rt::rig
