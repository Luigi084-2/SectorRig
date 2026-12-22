// SPDX-License-Identifier: GPL-3.0-or-later
#include "Exporter.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>
#include <random>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#define ENABLE_SNDFILE_WINDOWS_PROTOTYPES 1
#endif
#include <sndfile.h>

#include "audio/Synth.h"

namespace rt::audio {
namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr int kChunk = 2048;            // frames rendered at a time
constexpr double kTailMax = 8.0;        // seconds after the end of the take, at most (reverb tails)
constexpr double kTailQuiet = 0.5;      // ...until this long below -90 dB

int sfFormat(const ExportOptions& o) {
    switch (o.format) {
    case ExportOptions::Flac: return SF_FORMAT_FLAC | (o.bits == 16 ? SF_FORMAT_PCM_16 : SF_FORMAT_PCM_24);
    case ExportOptions::OggOpus: return SF_FORMAT_OGG | SF_FORMAT_OPUS;
    case ExportOptions::Mp3: return SF_FORMAT_MPEG | SF_FORMAT_MPEG_LAYER_III;
    }
    return 0;
}

struct SndCloser {
    void operator()(SNDFILE* f) const {
        if (f) sf_close(f);
    }
};

void apply(Synth& s, const PerfEvent& e) {
    switch (e.kind) {
    case PerfEvent::Midi: s.send(e.status, e.d1, e.d2); break;
    case PerfEvent::Select: {
        Sound snd;
        snd.bank = e.bank;
        snd.program = e.program;
        snd.sfont = e.sfont;
        snd.sfz = sfzPath(e.sfz);
        s.select(e.d1, snd);
        break;
    }
    case PerfEvent::Gain: s.setGain(e.gain); break;
    case PerfEvent::ChannelOff: s.channelOff(e.d1); break;
    case PerfEvent::AllNotesOff: s.allNotesOff(); break;
    case PerfEvent::AllSoundsOff: s.allSoundsOff(); break;
    }
}

double i0(double x) {   // modified Bessel function of the first kind, order 0 (for the Kaiser window)
    double sum = 1.0, term = 1.0;
    for (int k = 1; k < 40; ++k) {
        term *= (x / (2.0 * k)) * (x / (2.0 * k));
        sum += term;
        if (term < 1e-12 * sum) break;
    }
    return sum;
}

} // namespace

const std::vector<int>& Exporter::flacRates() {
    static const std::vector<int> r = {44100, 48000, 88200, 96000, 176400, 192000};
    return r;
}

const char* Exporter::extension(ExportOptions::Format f) {
    switch (f) {
    case ExportOptions::Flac: return "flac";
    case ExportOptions::OggOpus: return "opus";
    case ExportOptions::Mp3: return "mp3";
    }
    return "";
}

ExportOptions Exporter::normalized(ExportOptions o) {
    switch (o.format) {
    case ExportOptions::Flac: {
        o.bits = o.bits <= 16 ? 16 : 24;
        const auto& r = flacRates();
        if (std::find(r.begin(), r.end(), o.rate) == r.end()) o.rate = 48000;
        break;
    }
    case ExportOptions::OggOpus:
        o.rate = 48000;   // Opus works at 48 kHz
        o.bits = 16;
        break;
    case ExportOptions::Mp3:
        o.rate = (o.rate % 44100 == 0) ? 44100 : 48000;   // MPEG-1 layer III: 48 kHz at most
        o.bits = 16;
        break;
    }
    return o;
}

bool Exporter::available(ExportOptions::Format f) {
    ExportOptions o;
    o.format = f;
    o = normalized(o);
    SF_INFO info{};
    info.samplerate = o.rate;
    info.channels = 2;
    info.format = sfFormat(o);
    return sf_format_check(&info) != 0;
}

Upsampler2x::Upsampler2x() {
    // 191 taps, cut at a quarter of the output rate (the input's Nyquist frequency), Kaiser beta 10:
    // about -100 dB of images, flat to 0.1 dB up to 0.45 of the input rate.
    constexpr int n = 191;
    constexpr double beta = 10.0;
    m_taps.resize(n);
    const double mid = (n - 1) / 2.0;
    for (int i = 0; i < n; ++i) {
        const double t = i - mid;
        const double sinc = t == 0 ? 1.0 : std::sin(kPi * t / 2.0) / (kPi * t / 2.0);
        const double w = i0(beta * std::sqrt(std::max(0.0, 1.0 - (t / mid) * (t / mid)))) / i0(beta);
        m_taps[i] = static_cast<float>(sinc * w);   // gain 2 at DC (zero stuffing halves it): sum = 2
    }
    for (auto& h : m_hist) h.assign(n, 0.0f);
}

void Upsampler2x::process(const float* in, size_t frames, std::vector<float>& out) {
    const size_t n = m_taps.size();
    out.resize(frames * 4);
    for (int ch = 0; ch < 2; ++ch) {
        std::vector<float>& h = m_hist[ch];
        for (size_t f = 0; f < frames; ++f) {
            // h holds the zero-stuffed signal; push the input sample then a zero, filtering each time.
            for (int phase = 0; phase < 2; ++phase) {
                std::memmove(h.data(), h.data() + 1, (n - 1) * sizeof(float));
                h[n - 1] = phase == 0 ? in[2 * f + ch] : 0.0f;
                double acc = 0.0;
                // Only every other history sample is non-zero: half the products.
                for (size_t k = (phase == 0 ? 0 : 1); k < n; k += 2) acc += static_cast<double>(h[n - 1 - k]) * m_taps[k];
                out[4 * f + 2 * phase + ch] = static_cast<float>(acc);
            }
        }
    }
}

bool Exporter::write(const Performance& take, const std::vector<std::string>& banks, const ExportOptions& requested,
                     std::atomic<double>* progress, const std::atomic<bool>* cancel, std::string& error) {
    const ExportOptions o = normalized(requested);
    const bool upsample = o.rate > 96000;
    const int synthRate = upsample ? o.rate / 2 : o.rate;

    Synth synth(synthRate, true);   // off line: SFZ instruments loaded at once, every sample read in time
    if (!synth.load(banks, error)) return false;
    for (const PerfEvent& e : take.setup) apply(synth, e);

    SF_INFO info{};
    info.samplerate = o.rate;
    info.channels = 2;
    info.format = sfFormat(o);
    if (!sf_format_check(&info)) {
        error = "This format is not available in this build of libsndfile";
        return false;
    }
#if defined(_WIN32)
    std::unique_ptr<SNDFILE, SndCloser> file(sf_wchar_open(o.path.wstring().c_str(), SFM_WRITE, &info));
#else
    std::unique_ptr<SNDFILE, SndCloser> file(sf_open(o.path.string().c_str(), SFM_WRITE, &info));
#endif
    if (!file) {
        error = sf_strerror(nullptr);
        return false;
    }
    sf_command(file.get(), SFC_SET_CLIPPING, nullptr, SF_TRUE);
    if (o.format == ExportOptions::Mp3) {
        int mode = SF_BITRATE_MODE_CONSTANT;
        sf_command(file.get(), SFC_SET_BITRATE_MODE, &mode, sizeof mode);
        double level = 0.0;   // 320 kbit/s
        sf_command(file.get(), SFC_SET_COMPRESSION_LEVEL, &level, sizeof level);
    } else if (o.format == ExportOptions::OggOpus) {
        double level = 0.5;   // about 131 kbit/s per channel
        sf_command(file.get(), SFC_SET_COMPRESSION_LEVEL, &level, sizeof level);
    } else {
        double level = 0.6;   // FLAC: a good size / speed balance (lossless anyway)
        sf_command(file.get(), SFC_SET_COMPRESSION_LEVEL, &level, sizeof level);
    }
    if (!o.title.empty()) sf_set_string(file.get(), SF_STR_TITLE, o.title.c_str());
    sf_set_string(file.get(), SF_STR_SOFTWARE, "SectorRig");

    const double scale = synthRate / (take.rate > 0 ? take.rate : 48000.0);
    const auto at = [scale](uint64_t frame) { return static_cast<uint64_t>(std::llround(static_cast<double>(frame) * scale)); };
    const uint64_t end = at(take.length);
    const uint64_t maxEnd = o.tail ? end + static_cast<uint64_t>(kTailMax * synthRate) : end;
    const uint64_t skip = std::min(at(o.skip), end);

    std::vector<float> buf(kChunk * 2), up;
    std::vector<short> pcm16;
    Upsampler2x upsampler;
    std::mt19937 rng(12345);
    std::uniform_real_distribution<float> uni(-0.5f, 0.5f);
    uint64_t pos = 0;
    size_t next = 0;
    uint64_t quietFrames = 0;

    const auto put = [&](const float* data, size_t frames) -> bool {
        if (o.format == ExportOptions::Flac && o.bits == 16) {
            // 16 bits: triangular dither of one step, so that fades and tails stay smooth.
            pcm16.resize(frames * 2);
            for (size_t i = 0; i < frames * 2; ++i) {
                const float v = data[i] * 32767.0f + uni(rng) + uni(rng);
                pcm16[i] = static_cast<short>(std::clamp(std::lrint(v), -32768L, 32767L));
            }
            return sf_writef_short(file.get(), pcm16.data(), static_cast<sf_count_t>(frames)) == static_cast<sf_count_t>(frames);
        }
        return sf_writef_float(file.get(), data, static_cast<sf_count_t>(frames)) == static_cast<sf_count_t>(frames);
    };

    while (true) {
        if (cancel && cancel->load()) {
            error = "Cancelled";
            return false;
        }
        // Messages due now.
        while (next < take.events.size() && at(take.events[next].frame) <= pos) apply(synth, take.events[next++]);
        if (pos >= end && (next >= take.events.size() || !o.tail)) {
            if (pos >= maxEnd || quietFrames >= static_cast<uint64_t>(kTailQuiet * synthRate)) break;
        }
        uint64_t n = kChunk;
        if (next < take.events.size()) n = std::min<uint64_t>(n, at(take.events[next].frame) - pos);
        if (pos < end) n = std::min<uint64_t>(n, end - pos);
        if (pos < skip) n = std::min<uint64_t>(n, skip - pos);
        if (n == 0) continue;
        synth.render(buf.data(), static_cast<unsigned>(n));
        if (pos >= end) {
            float peak = 0.0f;
            for (size_t i = 0; i < n * 2; ++i) peak = std::max(peak, std::fabs(buf[i]));
            quietFrames = peak < 3.2e-5f ? quietFrames + n : 0;   // -90 dB
        }
        bool ok = true;
        if (pos < skip) {
            // rendered for its echoes only
        } else if (upsample) {
            upsampler.process(buf.data(), static_cast<size_t>(n), up);
            ok = put(up.data(), static_cast<size_t>(n) * 2);
        } else {
            ok = put(buf.data(), static_cast<size_t>(n));
        }
        if (!ok) {
            error = sf_strerror(file.get());
            return false;
        }
        pos += n;
        if (progress) progress->store(std::min(1.0, static_cast<double>(pos) / static_cast<double>(std::max<uint64_t>(1, end))));
    }
    if (progress) progress->store(1.0);
    sf_write_sync(file.get());
    return true;
}

} // namespace rt::audio
