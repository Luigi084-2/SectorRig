// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <vector>

#include "rig/Dsp.h"

namespace rt::rig {

// Pitch correction of a voice ("autotune"). The pitch is measured (YIN), the nearest note of the scale chosen,
// and the voice laid out again period by period at the pitch wanted (TD-PSOLA, E. Moulines and F. Charpentier,
// 1990): the timbre stays, only the pitch moves. Breath and consonants go through untouched.
class PitchCorrector {
public:
    struct Settings {
        int key = 0;            // 0: C to 11: B
        int scale = 1;          // see kScales
        float speed = 5;        // 0: slow, keeps the vibrato; 10: at once, the robot
        float amount = 100;     // %
        float shift = 0;        // semitones
        float timbre = 0;       // semitones: smaller or larger head
        int range = 1;          // 0 high (from 160 Hz), 1 medium (from 100), 2 low (from 65)
    };
    static constexpr int kScaleCount = 6;
    static bool inScale(int scale, int degree);

    void prepare(double rate, int range);
    void set(const Settings& s);                       // audio thread; another range starts again from nothing
    void process(const float* in, float* out, int frames);   // stereo; up to kMaxFrames
    int latency() const { return m_delay; }            // frames
    static int latencyFor(double rate, int range);
    double heard() const { return m_heard; }           // MIDI note measured, 0: none
    double sung() const { return m_target; }           // the one aimed at

private:
    static constexpr int kRing = 1 << 14, kHop = 128, kDecimate = 4;
    struct Mark { double at = 0, period = 0, ratio = 1; bool voiced = false; };
    float in(long long t, int c) const { return m_in[c][static_cast<size_t>(t) & (kRing - 1)]; }
    float mid(long long t) const { return m_mid[static_cast<size_t>(t) & (kRing - 1)]; }
    void estimate();
    void addMarks();
    void nextMark();
    void grain(const Mark& a, double left, double right);
    void lay(long long until);
    double wanted(double period);

    Settings m_s;
    double m_rate = 48000;
    int m_longest = 480, m_delay = 1100;
    std::vector<float> m_in[2], m_mid, m_acc[2], m_sum, m_low;    // m_low: the middle, low-passed, one sample of four
    std::vector<double> m_d;
    Biquad m_lp[2];
    long long m_n = 0, m_lowN = 0, m_done = 0;               // frames received
    struct Estimate { long long at = 0; double period = 0; };
    static constexpr int kEstimates = 64;
    Estimate m_est[kEstimates];
    int m_estN = 0;
    double m_last = 0;
    static constexpr int kMarks = 256;
    Mark m_marks[kMarks];
    long long m_first = 0, m_count = 0;               // marks m_first to m_count - 1 are kept
    Mark& mark(long long i) { return m_marks[static_cast<size_t>(i) % kMarks]; }
    double m_ts = 0;                                  // where the next grain goes
    double m_note = -1, m_mean = 0, m_corr = 0, m_heard = 0, m_target = 0;
};

} // namespace rt::rig
