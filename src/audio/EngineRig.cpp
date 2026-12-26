// SPDX-License-Identifier: GPL-3.0-or-later
// The input side of the engine: the guitar through the rig, the tuner's samples, the recording.
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <cmath>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#define ENABLE_SNDFILE_WINDOWS_PROTOTYPES 1
#endif
#include <sndfile.h>

#include "Engine.h"
#include "VinylStudio.h"
#include "rig/Dsp.h"

namespace rt::audio {

struct Engine::RigFile {
    SNDFILE *wet = nullptr, *dry = nullptr;
    size_t frames = 0;
    bool failed = false;
    ~RigFile() {
        if (wet) sf_close(wet);
        if (dry) sf_close(dry);
    }
};

void Engine::setInputChoice(const InputChoice& c) {
    const bool reopen = c.on != m_inputChoice.on || (c.on && c.deviceId != m_inputChoice.deviceId);
    m_inputChoice = c;
    m_inputChannel.store(c.channel);
    m_inputGain.store(rig::dbToGain(c.gainDb));
    if (reopen) setOutputChoice(m_choice);
}

bool Engine::inputOpen() const { return m_output && m_output->isOpen() && m_output->inputOpen(); }
QString Engine::inputName() const { return m_output ? QString::fromStdString(m_output->inputName()) : QString(); }
size_t Engine::readInput(float* to, size_t max) { return m_tunerRing.read(to, max); }

void Engine::onInput(const float* in, unsigned frames) {
    if (frames > m_dry.size()) return;   // never seen: buffers are far smaller
    const int channel = m_inputChannel.load(std::memory_order_relaxed);
    const float gain = m_inputGain.load(std::memory_order_relaxed);
    float peak = 0;
    for (unsigned i = 0; i < frames; ++i) {
        const float x = (channel == 2 ? .5f * (in[2 * i] + in[2 * i + 1]) : in[2 * i + (channel ? 1 : 0)]) * gain;
        m_dry[i] = std::isfinite(x) ? x : 0.0f;
        peak = std::max(peak, std::fabs(m_dry[i]));
    }
    float cur = m_inputPeak.load(std::memory_order_relaxed);
    while (peak > cur && !m_inputPeak.compare_exchange_weak(cur, peak, std::memory_order_relaxed)) {}
    if (m_probe.running()) return m_probe.hear(m_dry.data(), frames);
    if (m_vinyl->listening()) {                // a record: both sides as they come
        if (m_vinyl->hear(in, frames, m_wet.data())) m_wetFrames = frames;
        return;
    }
    m_tunerRing.write(m_dry.data(), frames);   // full when nobody reads it: these samples are dropped
    const int live = m_rigLive.load(std::memory_order_acquire);
    if (live < 0) return;
    m_rigs[static_cast<size_t>(live)].process(m_dry.data(), m_wet.data(), frames);
    m_wetFrames = frames;
    if (m_rigRec.load(std::memory_order_acquire)) {
        qint64 none = kNotYet;
        m_recordedAt.compare_exchange_strong(none, m_arrange.position());   // the first buffer: where it goes
        float block[3 * 64];
        for (unsigned at = 0; at < frames; at += 64) {
            const unsigned n = std::min(64u, frames - at);
            for (unsigned i = 0; i < n; ++i) {
                block[3 * i] = m_wet[2 * (at + i)];
                block[3 * i + 1] = m_wet[2 * (at + i) + 1];
                block[3 * i + 2] = m_dry[at + i];
            }
            if (!m_rigRing.write(block, 3 * n)) m_rigLost.store(true);
        }
    }
}

void Engine::playRig(int i) { m_rigLive.store(i, std::memory_order_release); }

QJsonObject Engine::rigData(rig::Instrument who) const {
    const rig::Rig& r = m_rigs[static_cast<size_t>(who)];
    QJsonArray blocks, cables;
    for (const auto& [id, n] : r.nodes()) {
        QJsonObject b{{QStringLiteral("id"), id}, {QStringLiteral("x"), std::round(n.x)}, {QStringLiteral("y"), std::round(n.y)}};
        if (n.block) {
            b.insert(QStringLiteral("block"), QString::fromLatin1(n.block->spec().id));
            QJsonObject knobs;
            for (size_t i = 0; i < n.block->spec().params.size(); ++i)
                knobs.insert(QString::fromLatin1(n.block->spec().params[i].key), std::round(n.block->value(i) * 1000.0) / 1000.0);
            b.insert(QStringLiteral("knobs"), knobs);
            if (n.block->bypass.load()) b.insert(QStringLiteral("off"), true);
            if (!n.block->file().empty()) b.insert(QStringLiteral("file"), QString::fromStdString(n.block->file()));
        }
        blocks.append(b);
    }
    for (const rig::Rig::Cable& c : r.cables()) cables.append(QJsonArray{c.from, c.to, c.port});
    return {{QStringLiteral("blocks"), blocks}, {QStringLiteral("cables"), cables}};
}

void Engine::loadRig(rig::Instrument who, const QJsonObject& o, QStringList* missing) {
    rig::Rig& r = rig(who);
    r.beginChanges();
    r.clear();
    for (const QJsonValue& v : o.value(QStringLiteral("blocks")).toArray()) {
        const QJsonObject b = v.toObject();
        const int id = b.value(QStringLiteral("id")).toInt();
        const float x = static_cast<float>(b.value(QStringLiteral("x")).toDouble()), y = static_cast<float>(b.value(QStringLiteral("y")).toDouble());
        if (id == rig::Rig::kInput || id == rig::Rig::kOutput) { r.move(id, x, y); continue; }
        const QString spec = b.value(QStringLiteral("block")).toString();
        if (!r.restore(id, spec.toStdString(), x, y)) {   // a block of a newer version
            if (missing) *missing << spec;
            continue;
        }
        const QString file = b.value(QStringLiteral("file")).toString();
        std::string error;
        if (!file.isEmpty() && !r.loadFile(id, file.toStdString(), error) && missing) *missing << QDir::toNativeSeparators(file);
        rig::Block& block = *r.nodes().at(id).block;
        const QJsonObject knobs = b.value(QStringLiteral("knobs")).toObject();
        for (auto it = knobs.begin(); it != knobs.end(); ++it) {
            const int i = block.indexOf(it.key().toStdString());
            if (i >= 0) block.setValue(static_cast<size_t>(i), static_cast<float>(it.value().toDouble()));
        }
        block.bypass.store(b.value(QStringLiteral("off")).toBool());
    }
    for (const QJsonValue& v : o.value(QStringLiteral("cables")).toArray()) r.connect(v[0].toInt(), v[1].toInt(), v[2].toInt());
    r.endChanges();
    emit rigLoaded(static_cast<int>(who));
}

bool Engine::startRigRecording(const QString& wet, const QString& dry, QString& error) {
    if (rigRecording()) return false;
    if (!inputOpen()) { error = QStringLiteral("no input"); return false; }
    auto f = std::make_shared<RigFile>();
    const auto open = [&](const QString& path, int channels) -> SNDFILE* {
        QDir().mkpath(QFileInfo(path).absolutePath());
        SF_INFO info{};
        info.samplerate = static_cast<int>(sampleRate());
        info.channels = channels;
        info.format = SF_FORMAT_FLAC | SF_FORMAT_PCM_24;
#ifdef _WIN32
        SNDFILE* s = sf_wchar_open(reinterpret_cast<const wchar_t*>(path.utf16()), SFM_WRITE, &info);
#else
        SNDFILE* s = sf_open(QFile::encodeName(path).constData(), SFM_WRITE, &info);
#endif
        if (!s) error = QString::fromUtf8(sf_strerror(nullptr));
        else sf_command(s, SFC_SET_CLIPPING, nullptr, SF_TRUE);   // over full scale: held, not wrapped around
        return s;
    };
    if (!(f->wet = open(wet, 2)) || !(f->dry = open(dry, 1))) return false;
    std::vector<float> old(4096);
    while (m_rigRing.read(old.data(), old.size())) {}
    m_rigLost.store(false);
    m_recordedAt.store(kNotYet);
    m_rigFile = std::move(f);
    m_rigDrain.setInterval(50);
    m_rigDrain.disconnect(this);
    connect(&m_rigDrain, &QTimer::timeout, this, [this] {
        drainRig();
        if (m_rigFile && m_rigFile->failed) { stopRigRecording(); emit rigRecordingStopped(QStringLiteral("the file could not be written")); }
    });
    m_rigDrain.start();
    m_rigRec.store(true, std::memory_order_release);
    return true;
}

void Engine::drainRig() {
    if (!m_rigFile) return;
    float block[3 * 1024], wet[2 * 1024], dry[1024];
    while (const size_t got = m_rigRing.read(block, 3 * 1024) / 3) {
        for (size_t i = 0; i < got; ++i) {
            wet[2 * i] = block[3 * i];
            wet[2 * i + 1] = block[3 * i + 1];
            dry[i] = block[3 * i + 2];
        }
        const auto n = static_cast<sf_count_t>(got);
        if (sf_writef_float(m_rigFile->wet, wet, n) != n || sf_writef_float(m_rigFile->dry, dry, n) != n) { m_rigFile->failed = true; return; }
        m_rigFile->frames += got;
    }
}

double Engine::stopRigRecording() {
    if (!m_rigFile) return 0;
    m_rigRec.store(false);
    m_rigDrain.stop();
    drainRig();
    const double s = m_rigFile->failed ? 0 : rigSeconds();
    m_rigFile.reset();
    return s;
}

double Engine::rigSeconds() const { return m_rigFile && sampleRate() ? static_cast<double>(m_rigFile->frames) / sampleRate() : 0; }

} // namespace rt::audio
