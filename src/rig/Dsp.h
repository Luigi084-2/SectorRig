// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <vector>

// Small tools of the rig's effects (C++ only, no allocation outside prepare()).
namespace rt::rig {

constexpr double kPi = 3.14159265358979323846;
inline float dbToGain(float db) { return std::pow(10.0f, db / 20.0f); }

// Second-order filter (Audio EQ Cookbook, R. Bristow-Johnson), transposed direct form II.
struct Biquad {
    double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
    void reset() { z1 = z2 = 0; }
    float run(float x) {
        const double y = b0 * x + z1;
        z1 = b1 * x - a1 * y + z2;
        z2 = b2 * x - a2 * y;
        return static_cast<float>(y);
    }
    void set(double B0, double B1, double B2, double A0, double A1, double A2) {
        b0 = B0 / A0; b1 = B1 / A0; b2 = B2 / A0; a1 = A1 / A0; a2 = A2 / A0;
    }
    static double w(double f, double rate) { return 2 * kPi * std::clamp(f, 5.0, rate * 0.48) / rate; }
    void lowpass(double f, double q, double rate) {
        const double c = std::cos(w(f, rate)), al = std::sin(w(f, rate)) / (2 * q);
        set((1 - c) / 2, 1 - c, (1 - c) / 2, 1 + al, -2 * c, 1 - al);
    }
    void highpass(double f, double q, double rate) {
        const double c = std::cos(w(f, rate)), al = std::sin(w(f, rate)) / (2 * q);
        set((1 + c) / 2, -(1 + c), (1 + c) / 2, 1 + al, -2 * c, 1 - al);
    }
    void bandpass(double f, double q, double rate) {
        const double c = std::cos(w(f, rate)), al = std::sin(w(f, rate)) / (2 * q);
        set(al, 0, -al, 1 + al, -2 * c, 1 - al);
    }
    void allpass(double f, double q, double rate) {
        const double c = std::cos(w(f, rate)), al = std::sin(w(f, rate)) / (2 * q);
        set(1 - al, -2 * c, 1 + al, 1 + al, -2 * c, 1 - al);
    }
    void peak(double f, double q, double db, double rate) {
        const double A = std::pow(10, db / 40), c = std::cos(w(f, rate)), al = std::sin(w(f, rate)) / (2 * q);
        set(1 + al * A, -2 * c, 1 - al * A, 1 + al / A, -2 * c, 1 - al / A);
    }
    void shelf(bool high, double f, double db, double rate) {
        const double A = std::pow(10, db / 40), c = std::cos(w(f, rate)), s = high ? -1 : 1;
        const double b = 2 * std::sqrt(A) * std::sin(w(f, rate)) / 2 * std::sqrt(2.0);
        set(A * ((A + 1) - s * (A - 1) * c + b), s * 2 * A * ((A - 1) - s * (A + 1) * c), A * ((A + 1) - s * (A - 1) * c - b),
            (A + 1) + s * (A - 1) * c + b, -s * 2 * ((A - 1) + s * (A + 1) * c), (A + 1) + s * (A - 1) * c - b);
    }
};

// First-order low-pass; x - run(x) is the matching high-pass.
struct OnePole {
    float a = 1, z = 0;
    void set(double f, double rate) { a = static_cast<float>(1 - std::exp(-2 * kPi * std::min(f, rate * 0.49) / rate)); }
    void reset() { z = 0; }
    float run(float x) { return z += a * (x - z); }
};

// Four times oversampling for the distorting stages: what they create above the audible band is filtered out
// instead of folding back. A 64-tap windowed sinc each way (0.33 ms in all at 48 kHz).
class Oversampler {
public:
    static constexpr int kFactor = 4, kTaps = 64;
    Oversampler() {
        double sum = 0;
        std::array<double, kTaps> h{};
        for (int i = 0; i < kTaps; ++i) {
            const double t = i - (kTaps - 1) / 2.0, fc = 0.45 / kFactor;   // 21.6 kHz at 48 kHz
            const double u = 2.0 * i / (kTaps - 1) - 1;
            h[i] = std::sin(2 * kPi * fc * t) / (kPi * t) * bessel(7.0 * std::sqrt(1 - u * u)) / bessel(7.0);
            sum += h[i];
        }
        for (int i = 0; i < kTaps; ++i) m_h[i] = static_cast<float>(h[i] / sum);
    }
    void reset() { m_in.fill(0); m_out.fill(0); m_i = m_o = 0; }
    template <class F> float run(float x, F&& f) {
        constexpr int N = kTaps / kFactor;
        m_i = (m_i + N - 1) % N;
        m_in[m_i] = m_in[m_i + N] = x;
        for (int p = 0; p < kFactor; ++p) {
            float s = 0;
            for (int k = 0; k < N; ++k) s += m_h[k * kFactor + p] * m_in[m_i + k];
            m_o = (m_o + kTaps - 1) % kTaps;
            m_out[m_o] = m_out[m_o + kTaps] = f(s * kFactor);
        }
        float y = 0;
        for (int k = 0; k < kTaps; ++k) y += m_h[k] * m_out[m_o + k];
        return y;
    }
private:
    static double bessel(double x) {
        double s = 1, t = 1;
        for (int k = 1; k < 30; ++k) { t *= (x / (2 * k)) * (x / (2 * k)); s += t; }
        return s;
    }
    std::array<float, kTaps> m_h{};
    std::array<float, 2 * kTaps / kFactor> m_in{};
    std::array<float, 2 * kTaps> m_out{};
    int m_i = 0, m_o = 0;
};

// Passive tone stack of guitar amplifiers (treble, middle and bass on one network): the transfer function of the
// circuit itself, by D. T. Yeh and J. O. Smith (DAFx-06), from its component values; bilinear transform.
// Checked against a nodal solve of the circuit (tests/test_rig.cpp).
struct ToneStackParts { double R1, R2, R3, R4, C1, C2, C3; };
struct ToneStack {
    double b[4]{1, 0, 0, 0}, a[4]{1, 0, 0, 0}, z[3]{};
    void reset() { z[0] = z[1] = z[2] = 0; }
    static void analog(const ToneStackParts& p, double l, double m, double t, double B[4], double A[4]) {
        const auto [R1, R2, R3, R4, C1, C2, C3] = p;
        const double q = C1 * C2 * C3, R33 = R3 * R3;
        B[0] = 0;
        B[1] = t * C1 * R1 + m * C3 * R3 + l * (C1 + C2) * R2 + (C1 + C2) * R3;
        B[2] = t * (C1 * C2 + C1 * C3) * R1 * R4 - m * m * (C1 + C2) * C3 * R33 + m * (C1 * C3 * R1 * R3 + (C1 + C2) * C3 * R33)
             + l * (C1 * C2 * R1 * R2 + C1 * C2 * R2 * R4 + C1 * C3 * R2 * R4) + l * m * (C1 + C2) * C3 * R2 * R3
             + C1 * C2 * R1 * R3 + C1 * C2 * R3 * R4 + C1 * C3 * R3 * R4;
        B[3] = q * (l * m * (R1 + R4) * R2 * R3 + (m - m * m) * (R1 + R4) * R33 + t * (1 - m) * R1 * R3 * R4 + t * l * R1 * R2 * R4);
        A[0] = 1;
        A[1] = C1 * R1 + (C1 + C2) * R3 + (C2 + C3) * R4 + m * C3 * R3 + l * (C1 + C2) * R2;
        A[2] = m * (C1 * C3 * R1 * R3 - C2 * C3 * R3 * R4 + (C1 + C2) * C3 * R33) + l * m * (C1 + C2) * C3 * R2 * R3
             - m * m * (C1 + C2) * C3 * R33 + l * (C1 * C2 * R2 * R4 + C1 * C2 * R1 * R2 + C1 * C3 * R2 * R4 + C2 * C3 * R2 * R4)
             + C1 * C2 * R1 * R4 + C1 * C3 * R1 * R4 + C1 * C2 * R3 * R4 + C1 * C2 * R1 * R3 + C1 * C3 * R3 * R4 + C2 * C3 * R3 * R4;
        A[3] = q * (l * m * (R1 + R4) * R2 * R3 + (m - m * m) * (R1 + R4) * R33 - m * R1 * R3 * R4 + l * R1 * R2 * R4 + R1 * R3 * R4);
    }
    void set(const ToneStackParts& p, double l, double m, double t, double rate) {
        double B[4], A[4];
        analog(p, l, m, t, B, A);
        const double c = 2 * rate, c2 = c * c, c3 = c2 * c;
        const auto digital = [&](const double* s, double* d) {
            d[0] = s[0] + s[1] * c + s[2] * c2 + s[3] * c3;
            d[1] = 3 * s[0] + s[1] * c - s[2] * c2 - 3 * s[3] * c3;
            d[2] = 3 * s[0] - s[1] * c - s[2] * c2 + 3 * s[3] * c3;
            d[3] = s[0] - s[1] * c + s[2] * c2 - s[3] * c3;
        };
        digital(B, b);
        digital(A, a);
        for (int i = 0; i < 4; ++i) b[i] /= a[0];
        for (int i = 3; i >= 0; --i) a[i] /= a[0];
    }
    float run(float x) {
        const double y = b[0] * x + z[0];
        z[0] = b[1] * x - a[1] * y + z[1];
        z[1] = b[2] * x - a[2] * y + z[2];
        z[2] = b[3] * x - a[3] * y;
        return static_cast<float>(y);
    }
};

// Delay line read between samples (linear interpolation).
struct DelayLine {
    std::vector<float> d;
    size_t w = 0;
    void prepare(size_t n) { d.assign(n + 4, 0.0f); w = 0; }
    void write(float x) { d[w] = x; w = w + 1 == d.size() ? 0 : w + 1; }
    float read(float back) const {   // back >= 1: the last sample written
        back = std::clamp(back, 1.0f, static_cast<float>(d.size() - 3));
        const size_t n = static_cast<size_t>(back);
        const float f = back - static_cast<float>(n);
        const size_t i = (w + d.size() - n) % d.size(), j = i == 0 ? d.size() - 1 : i - 1;
        return d[i] + f * (d[j] - d[i]);
    }
};

// Level follower: rises and falls at their own speeds.
struct Envelope {
    float up = 0.1f, down = 0.001f, e = 0;
    void set(double upMs, double downMs, double rate) {
        up = static_cast<float>(1 - std::exp(-1000.0 / (upMs * rate)));
        down = static_cast<float>(1 - std::exp(-1000.0 / (downMs * rate)));
    }
    float run(float x) { x = std::fabs(x); return e += (x > e ? up : down) * (x - e); }
};

} // namespace rt::rig
