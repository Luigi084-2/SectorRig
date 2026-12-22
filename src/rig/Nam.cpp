// SPDX-License-Identifier: GPL-3.0-or-later
// Files made from real equipment: Neural Amp Modeler captures (.nam) and impulse responses of cabinets (.wav),
// both read by NeuralAmpModelerCore (Steven Atkinson, MIT).
#include <filesystem>

#include "NAM/get_dsp.h"
#include "rig/Block.h"
#include "rig/Dsp.h"

namespace rt::rig {
namespace {

class NamBlock : public Block {
public:
    using Block::Block;
    bool load(const std::string& path, std::string& error) override {
        try {
            const std::filesystem::path p(std::u8string(path.begin(), path.end()));
            auto m = nam::get_dsp(p);
            if (!m) { error = "not a model"; return false; }
            if (m->NumInputChannels() != 1 || m->NumOutputChannels() < 1 || m->NumOutputChannels() > 2) {
                error = "unsupported number of channels";
                return false;
            }
            const std::string ext = p.extension().string();
            m_ir = ext == ".wav" || ext == ".WAV" || ext == ".Wav";
            m_level = 1;
            if (!m_ir && m->HasLoudness()) m_level = dbToGain(static_cast<float>(std::clamp(-18.0 - m->GetLoudness(), -30.0, 30.0)));
            m_model = std::move(m);
            m_file = path;
            if (m_rate > 0) prepare(m_rate);
            return true;
        } catch (const std::exception& e) {
            error = e.what();
            return false;
        }
    }
    void prepare(double rate) override {
        m_rate = rate;
        if (!m_model) return;
        m_model->ResetAndPrewarm(rate, kMaxFrames);
        if (m_ir) {   // as loud as what goes in, whatever the level of the file: measured on a burst of noise
            unsigned seed = 1;
            double in = 0, out = 0, last = 0;
            m_level = 1;
            for (int b = 0; b < 100; ++b) {
                for (int i = 0; i < kMaxFrames; ++i) {
                    seed = seed * 1664525u + 1013904223u;
                    last += 0.15 * ((seed >> 8) / 8388608.0 - 1 - last);   // darker than white, like a guitar
                    m_in[i] = last;
                    in += last * last;
                }
                run(kMaxFrames);
                for (int i = 0; i < kMaxFrames; ++i) out += m_l[i] * m_l[i];
            }
            if (out > 1e-12) m_level = static_cast<float>(std::clamp(std::sqrt(in / out), 1e-4, 1e4));
            m_model->ResetAndPrewarm(rate, kMaxFrames);
        }
    }
    void process(const float* const* in, float* out, int n) override {
        if (!m_model) { std::copy_n(in[0], 2 * n, out); return; }   // no file yet: as a cable
        const float g = dbToGain(value(0)), o = dbToGain(value(1)) * m_level;
        for (int i = 0; i < n; ++i) m_in[i] = 0.5 * (in[0][2 * i] + in[0][2 * i + 1]) * g;
        run(n);
        const bool stereo = m_model->NumOutputChannels() == 2;
        for (int i = 0; i < n; ++i) {
            out[2 * i] = static_cast<float>(m_l[i]) * o;
            out[2 * i + 1] = static_cast<float>(stereo ? m_r[i] : m_l[i]) * o;
        }
    }
private:
    void run(int n) {
        NAM_SAMPLE* i[1] = {m_in};
        NAM_SAMPLE* o[2] = {m_l, m_r};
        m_model->process(i, o, n);
    }
    std::unique_ptr<nam::DSP> m_model;
    bool m_ir = false;
    float m_level = 1;
    double m_rate = 0;
    NAM_SAMPLE m_in[kMaxFrames]{}, m_l[kMaxFrames]{}, m_r[kMaxFrames]{};
};

} // namespace

std::unique_ptr<Block> makeNam(const Spec& s) { return std::make_unique<NamBlock>(s); }

} // namespace rt::rig
