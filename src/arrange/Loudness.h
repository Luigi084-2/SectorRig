// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <vector>

#include "rig/Dsp.h"

// Measures of a finished sound, all at 48 kHz: its loudness, its true peak; and the limiter that keeps it under one.
namespace rt::arrange {

// Loudness as ITU-R BS.1770-4 measures it (K weighting at 48 kHz).
struct KWeight {
    rig::Biquad a[2], b[2];
    KWeight() {
        for (int c = 0; c < 2; ++c) {
            a[c].b0 = 1.53512485958697; a[c].b1 = -2.69169618940638; a[c].b2 = 1.19839281085285; a[c].a1 = -1.69065929318241; a[c].a2 = 0.73248077421585;
            b[c].b0 = 1; b[c].b1 = -2; b[c].b2 = 1; b[c].a1 = -1.99004745483398; b[c].a2 = 0.99007225036621;
        }
    }
    double run(float l, float r) { const double x = b[0].run(a[0].run(l)), y = b[1].run(a[1].run(r)); return x * x + y * y; }
};
inline double toLufs(double power) { return power > 1e-12 ? -.691 + 10 * std::log10(power) : -120; }

// The integrated loudness of all it was given.
class LoudnessMeter {
public:
    void push(const float* stereo, size_t frames) {
        for (size_t i = 0; i < frames; ++i) {
            m_sum += m_k.run(stereo[2 * i], stereo[2 * i + 1]);
            if (++m_count == 4800) { m_tenth.push_back(m_sum / 4800); m_sum = 0; m_count = 0; }
        }
    }
    double integrated() const {
        std::vector<double> blocks;
        for (size_t b = 0; b + 4 <= m_tenth.size(); ++b) blocks.push_back((m_tenth[b] + m_tenth[b + 1] + m_tenth[b + 2] + m_tenth[b + 3]) / 4);
        const auto mean = [&](double gate) { double s = 0; int n = 0; for (double b : blocks) if (toLufs(b) > gate) { s += b; ++n; } return n ? s / n : 0.0; };
        const double first = mean(-70);
        return first > 0 ? toLufs(mean(toLufs(first) - 10)) : -120;
    }
private:
    KWeight m_k;
    std::vector<double> m_tenth;   // the power of each 100 ms
    double m_sum = 0;
    int m_count = 0;
};

// The highest the wave goes between the samples too: eight points for each, by a filter long enough for the highest
// notes a cymbal has (BS.1770-4 asks for four, with a shorter one, and misses up to 0.8 dB there).
class PeakBetween {
public:
    static constexpr int kTaps = 64, kDelay = kTaps / 2;
    // The highest near the frame given kDelay calls before.
    float run(float x) {
        m_i = (m_i + kTaps - 1) % kTaps;
        m_x[static_cast<size_t>(m_i)] = m_x[static_cast<size_t>(m_i + kTaps)] = x;
        const float* z = &m_x[static_cast<size_t>(m_i)];
        float s[kPoints]{};
        const Table& h = *m_table;
        for (size_t k = 0; k < kTaps; k += 8)              // the eight points side by side: what processors do well
            for (size_t p = 0; p < kPoints; ++p)
                s[p] += (h[k][p] * z[k] + h[k + 1][p] * z[k + 1]) + (h[k + 2][p] * z[k + 2] + h[k + 3][p] * z[k + 3])
                      + ((h[k + 4][p] * z[k + 4] + h[k + 5][p] * z[k + 5]) + (h[k + 6][p] * z[k + 6] + h[k + 7][p] * z[k + 7]));
        float top = 0;
        for (float v : s) top = std::max(top, std::fabs(v));
        return top;
    }
private:
    static constexpr int kPoints = 8;
    using Table = std::array<std::array<float, kPoints>, kTaps>;
    static const Table& table() {
        static const Table t = [] {
            Table h{};
            const auto bessel = [](double x) { double s = 1, u = 1; for (int k = 1; k < 30; ++k) { u *= (x / (2 * k)) * (x / (2 * k)); s += u; } return s; };
            for (int p = 0; p < kPoints; ++p) {
                double sum = 0;
                double c[kTaps];
                for (int k = 0; k < kTaps; ++k) {
                    const double d = k - kDelay + static_cast<double>(p) / kPoints, w = 1 - (d / kDelay) * (d / kDelay);
                    c[k] = (std::fabs(d) < 1e-9 ? 1 : std::sin(rig::kPi * d) / (rig::kPi * d)) * (w > 0 ? bessel(5 * std::sqrt(w)) / bessel(5) : 0);
                    sum += c[k];
                }
                for (int k = 0; k < kTaps; ++k) h[static_cast<size_t>(k)][static_cast<size_t>(p)] = static_cast<float>(c[k] / sum);
            }
            return h;
        }();
        return t;
    }
    const Table* m_table = &table();                       // made before any sound
    std::array<float, 2 * kTaps> m_x{};
    int m_i = 0;
};

// Look-ahead limiter: the gain is lowest over the next 1.5 ms, then averaged over as long: the wave itself, not only
// its samples, stays under the ceiling.
struct Limiter {
    static constexpr int N = 72, kLatency = N + PeakBetween::kDelay;
    float delay[2][kLatency]{}, need[N]{}, low[N]{};
    PeakBetween between[2];
    int i = 0, d = 0, calm = N;
    double sum = N;
    float held = 1;
    Limiter() { std::fill_n(need, N, 1.0f); std::fill_n(low, N, 1.0f); }
    float run(float& l, float& r, float ceiling) { return run(l, r, ceiling, std::max(between[0].run(l), between[1].run(r))); }
    // PEAK: known already (measuring again and again at other levels).
    float run(float& l, float& r, float ceiling, float peak) {
        ceiling *= .994f;                            // -0.05 dB, for what the moving gain adds
        need[i] = peak > ceiling ? ceiling / peak : 1.0f;
        float m = 1;
        calm = peak > ceiling ? 0 : std::min(calm + 1, N);
        if (calm < N) for (float v : need) m = std::min(m, v);
        held = std::min(m, held + (1 - held) * .00025f);   // comes back in about 80 ms
        sum += held - low[i];
        low[i] = held;
        const float g = static_cast<float>(sum / N);
        std::swap(l, delay[0][d]);
        std::swap(r, delay[1][d]);
        l *= g;
        r *= g;
        d = (d + 1) % kLatency;
        i = (i + 1) % N;
        if (i == 0) { sum = 0; for (float v : low) sum += v; }   // no drift
        return g;
    }
};

} // namespace rt::arrange
