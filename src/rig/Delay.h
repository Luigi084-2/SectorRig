// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <atomic>
#include <vector>

namespace rt::rig {

// Measures the time from the program's output, out of the computer, back in and to its input: short sounds are sent,
// what comes in is kept, and they are looked for in it. A cable from the output to the input, or a microphone in front
// of a loudspeaker. render() and hear() on the audio thread, the rest on one other thread.
class DelayProbe {
public:
    static constexpr int kSounds = 6, kLongest = 400;                 // how many; the longest delay found (ms)
    DelayProbe();
    void start(unsigned rate);
    void stop() { m_running.store(false, std::memory_order_release); }
    bool running() const { return m_running.load(std::memory_order_acquire); }
    bool done() const { return m_done.load(std::memory_order_acquire); }
    double progress() const;
    // The delay in frames, once done; below 0: not heard, or not the same each time.
    double result() const;

    void hear(const float* mono, unsigned frames);                     // for each buffer: this first,
    void render(float* stereo, unsigned frames);                       // then this one (added)

private:
    size_t place(int sound) const { return m_rate * 3 / 10 + static_cast<size_t>(sound) * m_rate / 2; }
    std::vector<float> m_sound, m_heard;
    size_t m_rate = 48000, m_total = 0;
    std::atomic<size_t> m_at{0};
    std::atomic<bool> m_running{false}, m_done{false};
};

} // namespace rt::rig
