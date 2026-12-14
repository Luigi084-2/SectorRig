// Built with Ritournelle's audio core (rt_audio_core, sfizz): add_executable(sfzcheck tools/sfz-catalog/sfzcheck.cpp) and
// target_link_libraries(sfzcheck PRIVATE rt_audio_core sfizz::sfizz). Usage: sfzcheck GENERAL_MIDI_BANK.sf2 FILE.sfz...
// Checks SFZ instruments as Ritournelle plays them (Synth: FluidSynth + sfizz, off line): loads each file, counts
// its regions, finds a note that sounds, and compares its level with the General MIDI piano at the same note and
// velocity. Output: one tab-separated line per file.
#include "audio/Synth.h"
#include <chrono>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>
#include <sfizz.hpp>
using namespace rt::audio;
struct Level { float peak = 0, rms = 0; };
static Level play(Synth& s, int note, int vel, int frames) {
    s.send(0x90, uint8_t(note), uint8_t(vel));
    std::vector<float> b(size_t(frames) * 2);
    for (int f = 0; f < frames; f += 256) s.render(b.data() + 2 * size_t(f), unsigned(std::min(256, frames - f)));
    s.send(0x80, uint8_t(note), 0);
    s.allSoundsOff();
    std::vector<float> tail(512); s.render(tail.data(), 256);
    // Loudness: the loudest 50 ms (RMS), so that a plucked or struck sound and a held one compare by how loud
    // they are heard, not by how long they last.
    Level l;
    const size_t win = 2 * 2400;
    for (size_t w = 0; w + win <= b.size(); w += win / 2) {
        double sum = 0;
        for (size_t k = w; k < w + win; ++k) sum += double(b[k]) * b[k];
        l.rms = std::max(l.rms, float(std::sqrt(sum / double(win))));
    }
    for (float v : b) l.peak = std::max(l.peak, std::fabs(v));
    return l;
}
int main(int argc, char** argv) {
    const int rate = 48000, frames = rate;   // one second
    Synth gm(rate, true);
    std::string err;
    if (!gm.load(std::string(argv[1]), err)) { std::fprintf(stderr, "bank: %s\n", err.c_str()); return 1; }
    gm.select(0, Sound{});
    for (int i = 2; i < argc; ++i) {
        const std::string path = argv[i];
        // Regions, and the time to load (sfizz alone, as SfzSynth does).
        sfz::Sfizz raw;
        raw.setSampleRate(rate);
        raw.setSamplesPerBlock(512);
        raw.enableFreeWheeling();
        const auto t0 = std::chrono::steady_clock::now();
        const bool ok = raw.loadSfzFile(path);
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        const int regions = raw.getNumRegions();
        Synth s(rate, true);
        Sound snd; snd.sfz = path; snd.family = 0;
        s.select(0, snd);
        int note = -1; Level l{};
        for (int n : {60, 48, 72, 55, 65, 36, 84, 38, 42, 40, 50, 30, 90, 24, 96}) {
            l = play(s, n, 100, frames);
            if (l.peak > 1e-4f) { note = n; break; }
        }
        double db = 0;
        if (note >= 0) {
            const Level g = play(gm, note, 100, frames);
            db = 20.0 * std::log10(double(l.rms) / double(g.rms));
        }
        std::printf("%s\t%d\t%d\t%.0f\t%d\t%.3f\t%.4f\t%+.1f\n", path.c_str(), ok ? 1 : 0, regions, ms, note, l.peak, l.rms, db);
        std::fflush(stdout);
    }
}
