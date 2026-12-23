// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <atomic>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "rig/Block.h"

namespace rt::rig {

// Blocks joined by cables, from the guitar (node kInput) to the output (node kOutput). An output feeds as many
// cables as wanted (the sound is copied), several cables into one input are added up; loops are refused.
//
// Everything but process() is called on one thread (the interface). Each change makes a new plan, the list of
// blocks to run in order, handed to the audio thread without any wait; blocks live as long as a plan has them.
class Rig {
public:
    static constexpr int kInput = 1, kOutput = 2;
    struct Node { int id = 0; std::shared_ptr<Block> block; float x = 0, y = 0; };   // no block: the two ends
    struct Cable {
        int from = 0, to = 0, port = 0;
        bool operator==(const Cable&) const = default;
    };

    Rig();
    ~Rig();
    void setRate(double rate);                       // the audio thread must be stopped
    double rate() const { return m_rate; }

    const std::map<int, Node>& nodes() const { return m_nodes; }
    const std::vector<Cable>& cables() const { return m_cables; }
    int add(const std::string& specId, float x, float y);   // 0: unknown block
    int restore(int id, const std::string& specId, float x, float y);   // with its number (files)
    bool remove(int id);
    void move(int id, float x, float y);
    bool connect(int from, int to, int port = 0);    // false: impossible, already there or a loop
    bool disconnect(const Cable& c);
    // Takes a block out and joins its neighbours, or puts it in the middle of a cable.
    bool removeAndJoin(int id);
    bool insertOn(const Cable& c, int id);
    bool replace(int id, const std::string& specId); // another block in its place, on the same cables
    bool loadFile(int id, const std::string& path, std::string& error);
    void clear();                                    // the two ends stay, not joined
    void beginChanges() { ++m_batch; }               // several changes, one plan
    void endChanges() { if (--m_batch == 0) publish(); }
    int latency() const;                             // frames, of the blocks that hold the sound back (pitch correction)
    bool reachesOutput() const;                      // the guitar is heard

    // Audio thread: in is mono; out (interleaved stereo) is written.
    void process(const float* in, float* out, unsigned frames);

private:
    struct Plan;
    void publish();
    void collect();
    bool leadsTo(int from, int to) const;
    double m_rate = 48000;
    std::map<int, Node> m_nodes;
    std::vector<Cable> m_cables;
    int m_next = 10, m_batch = 0;
    std::atomic<Plan*> m_pending{nullptr}, m_retired{nullptr};
    Plan* m_plan = nullptr;      // audio thread
    float m_fade = 0;            // audio thread: 0 to 1 after a change of plan
};

} // namespace rt::rig
