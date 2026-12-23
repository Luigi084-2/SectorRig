// SPDX-License-Identifier: GPL-3.0-or-later
#include "rig/Tuner.h"

#include <algorithm>
#include <cmath>

namespace rt::rig {

double pitch(const std::vector<float>& x, double rate) {
    if (rate <= 0) return 0;
    const int lagMax = static_cast<int>(rate / 22), lagMin = static_cast<int>(rate / 1300);
    const int window = static_cast<int>(x.size()) - lagMax - 2;
    if (window < lagMax) return 0;
    double energy = 0;
    for (float v : x) energy += static_cast<double>(v) * v;
    if (energy / static_cast<double>(x.size()) < 1e-6) return 0;   // -60 dB
    // Every second sample of the window: enough under 1200 Hz, half the work.
    std::vector<double> d(static_cast<size_t>(lagMax) + 2, 1.0);
    double sum = 0;
    for (int lag = 1; lag <= lagMax + 1; ++lag) {
        float s = 0;
        const float *a = x.data(), *b = a + lag;
        for (int i = 0; i < window; i += 2) { const float e = a[i] - b[i]; s += e * e; }
        sum += s;
        d[static_cast<size_t>(lag)] = sum > 0 ? s * lag / sum : 1;
    }
    for (int lag = lagMin; lag <= lagMax; ++lag) {
        const auto l = static_cast<size_t>(lag);
        if (d[l] >= .12) continue;
        size_t m = l;
        while (static_cast<int>(m) < lagMax && d[m + 1] < d[m]) ++m;
        // A strong second harmonic looks like half the period: the whole one is then much clearer.
        if (2 * m + 3 < static_cast<size_t>(lagMax) && d[m] > .01) {
            size_t t = 2 * m;
            for (size_t k = 2 * m > 3 ? 2 * m - 3 : 1; k <= 2 * m + 3; ++k) if (d[k] < d[t]) t = k;
            if (d[t] < .4 * d[m]) m = t;
        }
        const double c = d[m - 1] - 2 * d[m] + d[m + 1];
        return rate / (static_cast<double>(m) + (c != 0 ? .5 * (d[m - 1] - d[m + 1]) / c : 0));
    }
    return 0;
}

} // namespace rt::rig
