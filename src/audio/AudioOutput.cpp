// SPDX-License-Identifier: GPL-3.0-or-later
#include "AudioOutput.h"

#include <chrono>
#include <cstdlib>
#include <cstring>

#include "miniaudio.h"

namespace rt::audio {

struct AudioOutput::Device {
    ma_context context{};
    bool contextReady = false;
    ma_device device{};
    bool initialised = false;
    ~Device() {
        if (initialised) ma_device_uninit(&device);
        if (contextReady) ma_context_uninit(&context);
    }
};

namespace {

long long nowNs() {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

void raise(std::atomic<double>& a, double v) {
    double cur = a.load(std::memory_order_relaxed);
    while (v > cur && !a.compare_exchange_weak(cur, v, std::memory_order_relaxed)) {}
}

// miniaudio's device id as text and back: its bytes in hex (a union: the bytes the backend fills, the rest 0).
std::string idText(const ma_device_id& id) {
    static const char* hex = "0123456789abcdef";
    const auto* b = reinterpret_cast<const unsigned char*>(&id);
    size_t n = sizeof id;
    while (n > 0 && b[n - 1] == 0) --n;
    std::string out;
    for (size_t i = 0; i < n; ++i) {
        out += hex[b[i] >> 4];
        out += hex[b[i] & 15];
    }
    return out;
}

bool idFromText(const std::string& s, ma_device_id& id) {
    std::memset(&id, 0, sizeof id);
    if (s.empty() || s.size() % 2 || s.size() / 2 > sizeof id) return false;
    auto* b = reinterpret_cast<unsigned char*>(&id);
    const auto v = [](char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; };
    for (size_t i = 0; i < s.size() / 2; ++i) {
        const int hi = v(s[2 * i]), lo = v(s[2 * i + 1]);
        if (hi < 0 || lo < 0) return false;
        b[i] = static_cast<unsigned char>(hi * 16 + lo);
    }
    return true;
}

} // namespace

struct Callbacks {
    static void data(ma_device* d, void* out, const void* in, ma_uint32 frames) {
        turn(static_cast<AudioOutput*>(d->pUserData), static_cast<const float*>(in), static_cast<float*>(out), frames);
    }
    static void turn(AudioOutput* self, const float* in, float* out, unsigned frames) {
        const long long start = nowNs();
        if (self->m_lastStart) {
            const double gap = (start - self->m_lastStart) / 1e6;
            raise(self->m_maxGap, gap);
            const double mean = self->m_meanGap.load(std::memory_order_relaxed);
            self->m_meanGap.store(mean == 0 ? gap : mean * 0.98 + gap * 0.02, std::memory_order_relaxed);   // smoothed
        }
        self->m_lastStart = start;
        if (in && self->m_input) self->m_input(in, frames);
        self->m_render(out, frames);
        raise(self->m_maxRender, (nowNs() - start) / 1e6);
        self->m_lastFrames.store(frames, std::memory_order_relaxed);
        self->m_buffers.fetch_add(1, std::memory_order_relaxed);
    }

    static void notification(const ma_device_notification* n) {
        auto* self = static_cast<AudioOutput*>(n->pDevice->pUserData);
        // A stop that SectorRig did not ask for: the device went away.
        if (n->type == ma_device_notification_type_stopped && !self->m_closing.load() && self->m_problem)
            self->m_problem("The sound output stopped (device unplugged or taken by another program)");
    }
};

AudioOutput::AudioOutput(RenderFn render, ProblemFn problem) : m_render(std::move(render)), m_problem(std::move(problem)) {}

AudioOutput::~AudioOutput() { close(); }

std::vector<std::string> AudioOutput::compiledApis() {
    ma_backend backends[ma_backend_null + 1];
    size_t count = 0;
    std::vector<std::string> out;
    if (ma_get_enabled_backends(backends, sizeof backends / sizeof backends[0], &count) != MA_SUCCESS) return out;
    for (size_t i = 0; i < count; ++i)
        if (backends[i] != ma_backend_null && backends[i] != ma_backend_custom) out.push_back(ma_get_backend_name(backends[i]));
    if (AsioDevice::available()) out.push_back("ASIO");
    return out;
}

bool AudioOutput::isOpen() const { return m_asio || (m_dev && m_dev->initialised); }

double AudioOutput::latencyMs() const {
    if (m_asio) return m_asio->latencyMs();
    if (!isOpen()) return 0.0;
    const auto& p = m_dev->device.playback;
    if (p.internalSampleRate == 0) return 0.0;
    return 1000.0 * p.internalPeriodSizeInFrames * p.internalPeriods / p.internalSampleRate;
}

unsigned AudioOutput::periodFrames() const { return m_asio ? m_asio->frames() : isOpen() ? m_dev->device.playback.internalPeriodSizeInFrames : 0; }
unsigned AudioOutput::periods() const { return m_asio ? 2 : isOpen() ? m_dev->device.playback.internalPeriods : 0; }

static std::vector<AudioOutput::DeviceInfo> listDevices(bool capture) {
    std::vector<AudioOutput::DeviceInfo> out;
    ma_context ctx;
    if (ma_context_init(nullptr, 0, nullptr, &ctx) != MA_SUCCESS) return out;
    ma_device_info* list = nullptr;
    ma_uint32 count = 0;
    if (ma_context_get_devices(&ctx, capture ? nullptr : &list, capture ? nullptr : &count, capture ? &list : nullptr,
                               capture ? &count : nullptr) == MA_SUCCESS) {
        for (ma_uint32 i = 0; i < count; ++i) {
            AudioOutput::DeviceInfo d;
            d.id = idText(list[i].id);
            d.name = list[i].name;
            d.isDefault = list[i].isDefault != 0;
            if (!d.id.empty()) out.push_back(d);
        }
    }
    ma_context_uninit(&ctx);
    return out;
}

std::vector<AudioOutput::DeviceInfo> AudioOutput::devices() {
    auto out = listDevices(false);
    for (const auto& d : AsioDevice::drivers()) out.push_back({"asio:" + d.id, "ASIO: " + d.name, false});
    return out;
}
std::vector<AudioOutput::DeviceInfo> AudioOutput::asioInputs() const {
    std::vector<DeviceInfo> out;
    if (!m_asio) return out;
    const auto& names = m_asio->inputs();
    for (size_t i = 0; i < names.size(); i += 2) {
        std::string n = std::to_string(i + 1);
        if (i + 1 < names.size()) n += " + " + std::to_string(i + 2);
        if (!names[i].empty()) n += ": " + names[i] + (i + 1 < names.size() && !names[i + 1].empty() ? ", " + names[i + 1] : "");
        out.push_back({"asio:" + std::to_string(i), n, i == 0});
    }
    return out;
}
std::vector<AudioOutput::DeviceInfo> AudioOutput::inputs() { return listDevices(true); }

AudioOutput::Stats AudioOutput::stats() const {
    Stats s;
    s.buffers = m_buffers.load();
    s.maxRenderMs = m_maxRender.load();
    s.maxGapMs = m_maxGap.load();
    s.lastFrames = m_lastFrames.load();
    s.meanGapMs = m_meanGap.load();
    return s;
}

void AudioOutput::resetStats() {
    m_maxRender.store(0);
    m_maxGap.store(0);
}

bool AudioOutput::open(std::string& error, unsigned bufferFrames) {
    Choice c;
    c.bufferFrames = bufferFrames;
    std::string notes;
    return open(error, c, notes);
}

bool AudioOutput::open(std::string& error, const Choice& choice, std::string& notes) {
    close();
    notes.clear();
    m_noDevice = false;
    m_exclusive = false;
    m_inputOpen = false;
    m_inputName.clear();
    m_buffers.store(0);
    m_meanGap.store(0);
    resetStats();
    m_lastStart = 0;
    if (isAsio(choice.deviceId)) {
        auto a = std::make_unique<AsioDevice>([this](const float* in, float* out, unsigned frames) { Callbacks::turn(this, in, out, frames); },
                                              [this](const std::string& why) { if (!m_closing.load() && m_problem) m_problem(why); });
        std::string why;
        m_closing.store(false);
        const int first = !choice.input ? -1 : isAsio(choice.inputId) ? std::atoi(choice.inputId.c_str() + 5) : 0;
        if (a->open(choice.deviceId.substr(5), choice.bufferFrames, first, why)) {
            m_inputOpen = a->inputOpen();
            m_device = a->name();
            m_inputName = a->name();
            m_api = "ASIO";
            m_rate = 48000;
            m_asio = std::move(a);
            if (choice.input && !m_inputOpen) notes += "This ASIO driver has no input. ";
            return true;
        }
        notes += "ASIO: " + why + ". The system's default output is used" + (choice.input ? ", the input stays closed. " : ". ");   // no surprise from another microphone
    }
    auto dev = std::make_unique<Device>();
    if (ma_context_init(nullptr, 0, nullptr, &dev->context) != MA_SUCCESS) {
        error = "No audio system";
        return false;
    }
    dev->contextReady = true;

    // The device chosen, if it is still there.
    ma_device_id wanted{};
    bool useWanted = false;
    if (!choice.deviceId.empty() && !isAsio(choice.deviceId) && idFromText(choice.deviceId, wanted)) {
        ma_device_info* list = nullptr;
        ma_uint32 count = 0;
        if (ma_context_get_devices(&dev->context, &list, &count, nullptr, nullptr) == MA_SUCCESS)
            for (ma_uint32 i = 0; i < count && !useWanted; ++i) useWanted = idText(list[i].id) == choice.deviceId;
        if (!useWanted) notes += "The chosen output is not there: the default one is used. ";
    }
    ma_device_id wantedInput{};
    bool useInput = false;
    if (choice.input && !choice.inputId.empty() && !isAsio(choice.inputId) && idFromText(choice.inputId, wantedInput)) {
        ma_device_info* list = nullptr;
        ma_uint32 count = 0;
        if (ma_context_get_devices(&dev->context, nullptr, nullptr, &list, &count) == MA_SUCCESS)
            for (ma_uint32 i = 0; i < count && !useInput; ++i) useInput = idText(list[i].id) == choice.inputId;
        if (!useInput) notes += "The chosen input is not there: the default one is used. ";
    }
    const bool exclusiveWanted = choice.exclusive && dev->context.backend == ma_backend_wasapi;
    if (choice.exclusive && !exclusiveWanted) notes += "Exclusive mode exists with WASAPI only: shared mode used. ";
    const unsigned frames = choice.bufferFrames ? choice.bufferFrames : automaticFrames(exclusiveWanted);

    // Attempts: as chosen; shared mode if exclusive is refused; 48 kHz if the device's own rate is unusable.
    bool exclusive = exclusiveWanted;
    bool input = choice.input && !isAsio(choice.deviceId);
    unsigned rate = 48000;   // of the rigs, their captures and the arrangement: converted for the device if need be
    for (int attempt = 0; attempt < 5; ++attempt) {
        ma_device_config cfg = ma_device_config_init(input ? ma_device_type_duplex : ma_device_type_playback);
        cfg.capture.format = ma_format_f32;
        cfg.capture.channels = 2;                        // a mono input comes on both
        cfg.capture.pDeviceID = useInput ? &wantedInput : nullptr;
        cfg.capture.shareMode = exclusive ? ma_share_mode_exclusive : ma_share_mode_shared;
        cfg.playback.format = ma_format_f32;
        cfg.playback.channels = 2;                       // miniaudio adapts to mono or surround devices
        cfg.playback.pDeviceID = useWanted ? &wanted : nullptr;
        cfg.playback.shareMode = exclusive ? ma_share_mode_exclusive : ma_share_mode_shared;
        cfg.sampleRate = rate;                           // 0: the device's own rate (no conversion)
        cfg.performanceProfile = ma_performance_profile_low_latency;
        cfg.periodSizeInFrames = frames;
        cfg.periods = 2;
        cfg.dataCallback = &Callbacks::data;
        cfg.notificationCallback = &Callbacks::notification;
        cfg.pUserData = this;
        cfg.noPreSilencedOutputBuffer = MA_TRUE;         // render() writes every sample
        cfg.noClip = MA_TRUE;                            // render() limits already
        cfg.wasapi.noAutoConvertSRC = exclusive ? MA_TRUE : MA_FALSE;
        const ma_result r = ma_device_init(&dev->context, &cfg, &dev->device);
        if (r != MA_SUCCESS) {
            if (exclusive) {   // refused (another program has it, or the format): shared mode
                exclusive = false;
                notes += std::string("Exclusive mode refused (") + ma_result_description(r) + "): shared mode used. ";
                continue;
            }
            if (input) {       // no microphone or interface: the output alone
                input = false;
                notes += std::string("The input could not be opened (") + ma_result_description(r) + "). ";
                continue;
            }
            m_noDevice = r == MA_NO_DEVICE || r == MA_DEVICE_NOT_INITIALIZED;
            error = m_noDevice ? std::string("No audio output device") : std::string(ma_result_description(r));
            return false;
        }
        dev->initialised = true;
        // FluidSynth renders up to 96 kHz: above, the device is opened again at 48 kHz (converted).
        if (dev->device.sampleRate <= 96000 && dev->device.sampleRate >= 22050) break;
        ma_device_uninit(&dev->device);
        dev->initialised = false;
        rate = 48000;
    }
    if (!dev->initialised) {
        error = "No usable sample rate";
        return false;
    }
    m_exclusive = exclusive;
    m_inputOpen = input;
    if (input) m_inputName = dev->device.capture.name;
    m_rate = dev->device.sampleRate;
    m_api = ma_get_backend_name(dev->device.pContext->backend);
    ma_device_info info{};
    if (ma_device_get_info(&dev->device, ma_device_type_playback, &info) == MA_SUCCESS) m_device = info.name;
    else m_device = dev->device.playback.name;
    m_closing.store(false);
    m_dev = std::move(dev);
    const ma_result r = ma_device_start(&m_dev->device);
    if (r != MA_SUCCESS) {
        error = ma_result_description(r);
        close();
        return false;
    }
    return true;
}

void AudioOutput::close() {
    if (m_asio) {
        m_closing.store(true);
        m_asio.reset();
    }
    if (!m_dev) return;
    m_closing.store(true);   // the stop that follows is not a problem to report
    m_dev.reset();           // stops the stream, waits for the audio thread, frees the context
}

} // namespace rt::audio
