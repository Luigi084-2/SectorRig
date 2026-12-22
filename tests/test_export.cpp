// SPDX-License-Identifier: GPL-3.0-or-later
// Takes and their files: the recorder (GUI and audio messages put in order), the upsampler, and, with the
// sound bank, takes written as FLAC (16 / 24 bits, 44.1 to 192 kHz), Ogg Opus and MP3, then read back.
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include <sndfile.h>

#include "audio/Exporter.h"
#include "audio/Performance.h"

using namespace rt::audio;

static int g_failures = 0;
static int g_checks = 0;
#define CHECK(cond)                                                                    \
    do {                                                                               \
        ++g_checks;                                                                    \
        if (!(cond)) {                                                                 \
            ++g_failures;                                                              \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                \
        }                                                                              \
    } while (0)

static PerfEvent midi(uint8_t status, uint8_t d1, uint8_t d2) {
    PerfEvent e;
    e.kind = PerfEvent::Midi;
    e.status = status;
    e.d1 = d1;
    e.d2 = d2;
    return e;
}

static void recorder() {
    PerformanceRecorder r;
    r.beginSetup();
    PerfEvent sel;
    sel.kind = PerfEvent::Select;
    sel.d1 = 0;
    r.log(sel, 0);
    CHECK(r.capturingSetup());
    r.start(48000, 1000);
    CHECK(r.recording());
    r.log(midi(0x90, 60, 100), 1500);       // GUI: 500 frames into the take
    PerfEvent a = midi(0x91, 40, 90);
    a.frame = 1200;                          // audio: 200 frames in, logged later
    r.logAudio(a);
    a.frame = 900;                           // before the take: dropped
    r.logAudio(a);
    r.drain();
    r.log(midi(0x80, 60, 0), 49000);
    const Performance p = r.stop(49000);
    CHECK(!r.recording());
    CHECK(p.length == 48000);
    CHECK(p.setup.size() == 1);
    CHECK(p.events.size() == 3);
    if (p.events.size() == 3) {
        CHECK(p.events[0].frame == 200 && p.events[0].status == 0x91);   // in time order
        CHECK(p.events[1].frame == 500);
        CHECK(p.events[2].frame == 48000);
    }
    CHECK(!p.overflow);
}

static void upsampler() {
    Upsampler2x up;
    // A 1 kHz sine at 48 kHz becomes the same sine at 96 kHz.
    const int n = 4800;
    std::vector<float> in(2 * n), out;
    for (int i = 0; i < n; ++i) in[2 * i] = in[2 * i + 1] = static_cast<float>(0.5 * std::sin(2 * 3.14159265358979 * 1000.0 * i / 48000.0));
    up.process(in.data(), n, out);
    CHECK(out.size() == static_cast<size_t>(4 * n));
    double err = 0;
    const int delay = 95;   // the filter's delay in output samples ((191 - 1) / 2)
    for (int j = 1000; j < 2 * n - 200; ++j) {
        const double want = 0.5 * std::sin(2 * 3.14159265358979 * 1000.0 * (j - delay) / 96000.0);
        err = std::max(err, std::fabs(out[2 * j] - want));
    }
    std::printf("upsampler: max error %.6f\n", err);
    CHECK(err < 1e-3);
}

static void files(const char* bank) {
    if (!bank || !std::ifstream(bank).good()) {
        std::printf("SKIP files: no sound bank\n");
        return;
    }
    Performance take;
    take.rate = 48000;
    take.length = 48000;   // one second
    PerfEvent sel;
    sel.kind = PerfEvent::Select;
    sel.d1 = 0;
    take.setup.push_back(sel);
    PerfEvent kit = sel;
    kit.d1 = 9;
    kit.bank = 128;
    take.setup.push_back(kit);
    PerfEvent gain;
    gain.kind = PerfEvent::Gain;
    gain.gain = 0.6f;
    take.setup.push_back(gain);
    PerfEvent e = midi(0x90, 60, 100);
    take.events.push_back(e);
    e = midi(0x99, 36, 120);
    e.frame = 12000;
    take.events.push_back(e);
    e = midi(0x80, 60, 0);
    e.frame = 36000;
    take.events.push_back(e);

    const auto dir = std::filesystem::temp_directory_path() / "sectorrig-test-export";
    std::filesystem::create_directories(dir);
    struct Case {
        ExportOptions::Format f;
        int bits, rate;
        const char* name;
    };
    const Case cases[] = {{ExportOptions::Flac, 24, 48000, "a.flac"},   {ExportOptions::Flac, 16, 44100, "b.flac"},
                          {ExportOptions::Flac, 24, 192000, "c.flac"},  {ExportOptions::OggOpus, 24, 96000, "d.opus"},
                          {ExportOptions::Mp3, 16, 96000, "e.mp3"}};
    for (const Case& c : cases) {
        if (!Exporter::available(c.f)) {
            std::printf("SKIP %s: format not in this libsndfile\n", c.name);
            continue;
        }
        ExportOptions o;
        o.format = c.f;
        o.bits = c.bits;
        o.rate = c.rate;
        o.path = dir / c.name;
        o.title = "Test";
        std::atomic<double> progress{0};
        std::string error;
        const bool ok = Exporter::write(take, {bank}, o, &progress, nullptr, error);
        if (!ok) std::printf("%s: %s\n", c.name, error.c_str());
        CHECK(ok);
        CHECK(progress.load() == 1.0);
        SF_INFO info{};
        SNDFILE* f = sf_open(o.path.string().c_str(), SFM_READ, &info);
        CHECK(f != nullptr);
        if (!f) continue;
        const ExportOptions want = Exporter::normalized(o);
        std::vector<float> data(static_cast<size_t>(info.frames) * 2);
        const sf_count_t got = sf_readf_float(f, data.data(), info.frames);
        sf_close(f);
        float peak = 0;
        for (float v : data) peak = std::max(peak, std::fabs(v));
        const double secs = static_cast<double>(info.frames) / info.samplerate;
        std::printf("%s: %d Hz, %d ch, %.2f s, peak %.3f, %ju bytes\n", c.name, info.samplerate, info.channels, secs, peak,
                    static_cast<uintmax_t>(std::filesystem::file_size(o.path)));
        CHECK(info.samplerate == want.rate);
        CHECK(info.channels == 2);
        CHECK(got == info.frames);
        CHECK(secs > 1.0 && secs < 1.0 + 8.5);   // the take, then the sound dying out
        CHECK(peak > 0.02 && peak <= 1.0);
        if (c.f == ExportOptions::Flac) CHECK((info.format & SF_FORMAT_SUBMASK) == (c.bits == 16 ? SF_FORMAT_PCM_16 : SF_FORMAT_PCM_24));
    }

    // A seamless loop: a turn played first, not written, and no tail: exactly the take's length.
    ExportOptions o;
    o.format = ExportOptions::Flac;
    o.path = dir / "loop.flac";
    o.tail = false;
    o.skip = 24000;
    std::string error;
    CHECK(Exporter::write(take, {bank}, o, nullptr, nullptr, error));
    SF_INFO info{};
    if (SNDFILE* f = sf_open(o.path.string().c_str(), SFM_READ, &info)) {
        CHECK(info.frames == 24000);
        sf_close(f);
    }
    // Cancelled: false, with a reason.
    std::atomic<bool> cancel{true};
    CHECK(!Exporter::write(take, {bank}, o, nullptr, &cancel, error));
    CHECK(error == "Cancelled");
    std::filesystem::remove_all(dir);
}

int main(int argc, char** argv) {
    recorder();
    upsampler();
    files(argc > 1 ? argv[1] : nullptr);
    for (auto f : {ExportOptions::Flac, ExportOptions::OggOpus, ExportOptions::Mp3})
        std::printf("%s: %s\n", Exporter::extension(f), Exporter::available(f) ? "available" : "NOT available");
    std::printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
