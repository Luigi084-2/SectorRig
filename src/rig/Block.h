// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <algorithm>
#include <atomic>
#include <memory>
#include <string>
#include <vector>

namespace rt::rig {

// A box of the rig: pedal, amplifier, cabinet... Every cable is stereo. The interface sets the knobs (atomics);
// process() runs on the audio thread and never waits.
enum class Kind { Input, Output, Amp, Cab, Drive, Dynamics, Filter, Modulation, Time, Tool };

struct Param {
    const char* key;    // in the files: never changed
    const char* name;   // English, translated by the interface
    float min, max, def;
    const char* unit;   // "", "dB", "ms", "Hz", "%", "st"
    const char* const* labels = nullptr;   // a choice: the name of each whole value from min
};

class Block;
struct Spec {
    const char* id;     // in the files: never changed
    const char* name;
    const char* info;   // one line about what it is
    Kind kind;
    unsigned color;     // 0xRRGGBB
    int inputs;
    std::vector<Param> params;
    std::unique_ptr<Block> (*make)(const Spec&);
    bool file = false;  // loads a file (NAM capture, impulse response)
};

constexpr int kMaxFrames = 128;   // of one call of process()

class Block {
public:
    explicit Block(const Spec& s) : m_spec(s), m_values(new std::atomic<float>[s.params.size()]) {
        for (size_t i = 0; i < s.params.size(); ++i) m_values[i].store(s.params[i].def);
    }
    virtual ~Block() = default;
    const Spec& spec() const { return m_spec; }
    float value(size_t i) const { return m_values[i].load(std::memory_order_relaxed); }
    void setValue(size_t i, float v) { m_values[i].store(std::min(std::max(v, m_spec.params[i].min), m_spec.params[i].max)); }
    int indexOf(const std::string& key) const {
        for (size_t i = 0; i < m_spec.params.size(); ++i) if (key == m_spec.params[i].key) return static_cast<int>(i);
        return -1;
    }
    std::atomic<bool> bypass{false};

    virtual void prepare(double rate) = 0;   // not on the audio thread
    // in: one buffer of 2 * frames per input (interleaved, silence when nothing is plugged); out: the same size.
    virtual void process(const float* const* in, float* out, int frames) = 0;

    // How late its sound comes out (frames), beyond what cannot be heard.
    virtual int latency() const { return 0; }

    // Loads a file (interface thread, before the block is in a rig that plays). False with a reason in English.
    virtual bool load(const std::string& /*utf8 path*/, std::string& error) { error = "this block takes no file"; return false; }
    const std::string& file() const { return m_file; }

protected:
    const Spec& m_spec;
    std::unique_ptr<std::atomic<float>[]> m_values;
    std::string m_file;
};

// Every block there is, in the order of the menus.
const std::vector<Spec>& catalogue();
const Spec* findSpec(const std::string& id);

std::unique_ptr<Block> makeNam(const Spec&);    // Nam.cpp
std::unique_ptr<Block> makeAmp(const Spec&);    // Amps.cpp
std::unique_ptr<Block> makeCab(const Spec&);
void addAmps(std::vector<Spec>& out);
void addCabs(std::vector<Spec>& out);
void addPedals(std::vector<Spec>& out);         // Pedals.cpp
void addVoice(std::vector<Spec>& out);          // Voice.cpp
void addTune(std::vector<Spec>& out);           // Tune.cpp

// Each instrument has its own equipment.
enum class Instrument { Guitar, Bass, Voice };
constexpr int kInstruments = 3;
bool fits(const Spec& s, Instrument i);

} // namespace rt::rig
