// SPDX-License-Identifier: GPL-3.0-or-later
#include "rig/Rig.h"
#include "rig/Eq.h"

#include <algorithm>
#include <cmath>

namespace rt::rig {

const std::vector<Spec>& catalogue() {
    static const std::vector<Spec> list = [] {
        std::vector<Spec> l;
        addAmps(l);
        addCabs(l);
        addPedals(l);
        addTune(l);
        addVoice(l);
        addStudio(l);
        return l;
    }();
    return list;
}

bool fits(const Spec& s, Instrument who) {
    const std::string id = s.id;
    if (id.rfind("studio.", 0) == 0) return false;      // for the tracks of the mixing desk
    const auto in = [&id](std::initializer_list<const char*> l) { return std::any_of(l.begin(), l.end(), [&id](const char* x) { return id == x; }); };
    const bool bassOnly = id.rfind("bass.", 0) == 0 || id.rfind("amp.bass-", 0) == 0 || (s.kind == Kind::Cab && id.find("bass") != std::string::npos) || in({"cab.1x15", "cab.8x10"});
    const bool voiceOnly = id.rfind("voice.", 0) == 0;
    switch (who) {
    case Instrument::Guitar: return !bassOnly && !voiceOnly;
    case Instrument::Bass:
        return bassOnly || in({"nam", "ir", "gate", "comp", "eq", "drive.fuzz", "wah", "octaver", "chorus", "flanger", "phaser", "delay", "reverb", "mixer"});
    case Instrument::Voice:
        return voiceOnly || in({"nam", "gate", "comp", "eq", "chorus", "delay", "tape", "reverb", "mixer"});
    }
    return false;
}

const Spec* findSpec(const std::string& id) {
    for (const Spec& s : catalogue()) if (id == s.id) return &s;
    return nullptr;
}

// One step: a block, which buffers go into each of its inputs, its own buffer.
struct Rig::Plan {
    struct Step {
        std::shared_ptr<Block> block;
        std::vector<int> sources[2];
        float wet = 1;                     // 0 when bypassed, with a short slope
    };
    std::vector<Step> steps;               // buffer 0 is the guitar, buffer i + 1 what step i gives
    std::vector<std::vector<float>> buffers;
    std::vector<int> output;               // buffers added up into the output
    std::vector<float> mix[2];
    Plan* next = nullptr;                  // in the list of retired plans
    Plan() { for (auto& m : mix) m.assign(2 * kMaxFrames, 0.0f); }
};

Rig::Rig() {
    m_nodes[kInput] = {kInput, nullptr, 0, 0};
    m_nodes[kOutput] = {kOutput, nullptr, 600, 0};
    publish();
}

Rig::~Rig() {
    delete m_pending.exchange(nullptr);
    collect();
    delete m_plan;
}

void Rig::setRate(double rate) {
    if (rate == m_rate) return;
    m_rate = rate;
    for (auto& [id, n] : m_nodes) if (n.block) n.block->prepare(rate);
    m_fade = 0;
}

int Rig::add(const std::string& specId, float x, float y) { return restore(m_next, specId, x, y); }

int Rig::restore(int id, const std::string& specId, float x, float y) {
    const Spec* s = findSpec(specId);
    if (!s || id <= kOutput || m_nodes.count(id)) return 0;
    std::shared_ptr<Block> b = s->make(*s);
    b->prepare(m_rate);
    m_nodes[id] = {id, std::move(b), x, y};
    m_next = std::max(m_next, id + 1);
    return id;   // no cable yet: nothing to publish
}

bool Rig::remove(int id) {
    if (id <= kOutput || !m_nodes.erase(id)) return false;
    std::erase_if(m_cables, [id](const Cable& c) { return c.from == id || c.to == id; });
    publish();
    return true;
}

void Rig::move(int id, float x, float y) {
    const auto it = m_nodes.find(id);
    if (it != m_nodes.end()) { it->second.x = x; it->second.y = y; }
}

bool Rig::leadsTo(int from, int to) const {
    if (from == to) return true;
    for (const Cable& c : m_cables) if (c.from == from && leadsTo(c.to, to)) return true;
    return false;
}

bool Rig::connect(int from, int to, int port) {
    if (!m_nodes.count(from) || !m_nodes.count(to) || from == kOutput || to == kInput) return false;
    const int ports = to == kOutput ? 1 : m_nodes[to].block->spec().inputs;
    const Cable c{from, to, port};
    if (port < 0 || port >= ports || std::find(m_cables.begin(), m_cables.end(), c) != m_cables.end() || leadsTo(to, from)) return false;
    m_cables.push_back(c);
    publish();
    return true;
}

bool Rig::disconnect(const Cable& c) {
    if (!std::erase(m_cables, c)) return false;
    publish();
    return true;
}

bool Rig::removeAndJoin(int id) {
    if (id <= kOutput || !m_nodes.count(id)) return false;
    beginChanges();
    const std::vector<Cable> before = m_cables;
    remove(id);
    for (const Cable& a : before) if (a.to == id)
        for (const Cable& b : before) if (b.from == id) connect(a.from, b.to, b.port);
    endChanges();
    return true;
}

bool Rig::insertOn(const Cable& c, int id) {
    if (id <= kOutput || !m_nodes.count(id) || std::find(m_cables.begin(), m_cables.end(), c) == m_cables.end()) return false;
    if (leadsTo(id, c.from) || leadsTo(c.to, id)) return false;
    beginChanges();
    std::erase(m_cables, c);
    connect(c.from, id);
    connect(id, c.to, c.port);
    endChanges();
    return true;
}

bool Rig::replace(int id, const std::string& specId) {
    const Spec* s = findSpec(specId);
    const auto it = m_nodes.find(id);
    if (!s || it == m_nodes.end() || !it->second.block) return false;
    std::shared_ptr<Block> b = s->make(*s);
    b->prepare(m_rate);
    // The knobs both have keep their place (an amplifier compared to another).
    const Block& old = *it->second.block;
    if (old.spec().kind == s->kind && !s->file && !old.spec().file)
        for (size_t i = 0; i < s->params.size(); ++i) {
            const int j = old.indexOf(s->params[i].key);
            if (j >= 0) b->setValue(i, old.value(static_cast<size_t>(j)));
        }
    it->second.block = std::move(b);
    std::erase_if(m_cables, [&](const Cable& c) { return c.to == id && c.port >= s->inputs; });
    publish();
    return true;
}

bool Rig::loadFile(int id, const std::string& path, std::string& error) {
    const auto it = m_nodes.find(id);
    if (it == m_nodes.end() || !it->second.block) { error = "no such block"; return false; }
    // Into a new block, so that the one being played is not touched.
    const Block& old = *it->second.block;
    std::shared_ptr<Block> b = old.spec().make(old.spec());
    b->prepare(m_rate);
    if (!b->load(path, error)) return false;
    for (size_t i = 0; i < old.spec().params.size(); ++i) b->setValue(i, old.value(i));
    b->bypass.store(old.bypass.load());
    it->second.block = std::move(b);
    publish();
    return true;
}

void Rig::clear() {
    std::erase_if(m_nodes, [](const auto& n) { return n.first > kOutput; });
    m_cables.clear();
    m_next = 10;
    publish();
}

int Rig::latency() const {
    int n = 0;
    for (const auto& [id, node] : m_nodes)
        if (node.block && !node.block->bypass.load() && (id == kInput || leadsTo(kInput, id)) && leadsTo(id, kOutput)) n += node.block->latency();
    return n;
}

bool Rig::reachesOutput() const { return leadsTo(kInput, kOutput); }

void Rig::collect() {
    Plan* p = m_retired.exchange(nullptr, std::memory_order_acquire);
    while (p) { Plan* n = p->next; delete p; p = n; }
}

void Rig::publish() {
    if (m_batch > 0) return;
    collect();
    auto plan = std::make_unique<Plan>();
    // In order: a block once all those before it are there. Only those the guitar reaches and that are heard.
    std::map<int, int> buffer{{kInput, 0}};
    std::vector<int> todo;
    for (const auto& [id, n] : m_nodes) if (n.block && leadsTo(kInput, id) && leadsTo(id, kOutput)) todo.push_back(id);
    const auto useful = [&](int id) { return buffer.count(id) || std::find(todo.begin(), todo.end(), id) != todo.end(); };
    while (!todo.empty()) {
        const auto it = std::find_if(todo.begin(), todo.end(), [&](int id) {
            return std::all_of(m_cables.begin(), m_cables.end(), [&](const Cable& c) { return c.to != id || buffer.count(c.from) || !useful(c.from); });
        });
        if (it == todo.end()) break;   // cannot happen: loops are refused
        const int id = *it;
        todo.erase(it);
        Plan::Step s;
        s.block = m_nodes[id].block;
        s.wet = s.block->bypass.load() ? 0.0f : 1.0f;
        for (const Cable& c : m_cables) if (c.to == id && buffer.count(c.from)) s.sources[c.port].push_back(buffer[c.from]);
        plan->steps.push_back(std::move(s));
        buffer[id] = static_cast<int>(plan->steps.size());
    }
    for (const Cable& c : m_cables) if (c.to == kOutput && buffer.count(c.from)) plan->output.push_back(buffer[c.from]);
    plan->buffers.assign(plan->steps.size() + 1, std::vector<float>(2 * kMaxFrames));
    delete m_pending.exchange(plan.release(), std::memory_order_acq_rel);   // one the audio thread never took
}

void Rig::process(const float* in, float* out, unsigned frames) {
    if (Plan* p = m_pending.exchange(nullptr, std::memory_order_acq_rel)) {
        if (m_plan) {
            Plan* head = m_retired.load(std::memory_order_relaxed);
            do m_plan->next = head;
            while (!m_retired.compare_exchange_weak(head, m_plan, std::memory_order_release, std::memory_order_relaxed));
        }
        m_plan = p;
        m_fade = 0;
    }
    for (unsigned done = 0; done < frames;) {
        const int n = static_cast<int>(std::min<unsigned>(kMaxFrames, frames - done));
        Plan& p = *m_plan;
        for (int i = 0; i < n; ++i) p.buffers[0][2 * i] = p.buffers[0][2 * i + 1] = in ? in[done + i] : 0.0f;
        for (size_t k = 0; k < p.steps.size(); ++k) {
            Plan::Step& s = p.steps[k];
            const float* ports[2];
            for (int q = 0; q < 2; ++q) {
                if (s.sources[q].size() == 1) { ports[q] = p.buffers[s.sources[q][0]].data(); continue; }
                std::fill_n(p.mix[q].begin(), 2 * n, 0.0f);
                for (int b : s.sources[q]) for (int i = 0; i < 2 * n; ++i) p.mix[q][i] += p.buffers[b][i];
                ports[q] = p.mix[q].data();
            }
            float* o = p.buffers[k + 1].data();
            const float target = s.block->bypass.load(std::memory_order_relaxed) ? 0.0f : 1.0f;
            s.block->process(ports, o, n);   // bypassed too: its echoes and filters stay up to date
            if (s.wet != 1.0f || target != 1.0f)
                for (int i = 0; i < n; ++i) {
                    s.wet += std::clamp(target - s.wet, -.005f, .005f);
                    for (int c = 0; c < 2; ++c) o[2 * i + c] = o[2 * i + c] * s.wet + ports[0][2 * i + c] * (1 - s.wet);
                }
        }
        for (int i = 0; i < n; ++i) {
            m_fade = std::min(1.0f, m_fade + .004f);
            for (int c = 0; c < 2; ++c) {
                float x = 0;
                for (int b : p.output) x += p.buffers[b][2 * i + c];
                out[2 * (done + i) + c] = std::isfinite(x) ? x * m_fade : 0.0f;
            }
        }
        done += static_cast<unsigned>(n);
    }
}

} // namespace rt::rig
