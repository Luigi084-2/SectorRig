// SPDX-License-Identifier: GPL-3.0-or-later
// Built like sfzcheck (rt_audio_core). Usage: gmref GENERAL_MIDI_BANK.sf2 < pairs
// For each line "FAMILY NOTE" read, the level of the General MIDI sound that stands for that family, against the
// General MIDI piano, at that note and velocity 100, measured as sfzcheck measures an SFZ instrument (the
// loudest 50 ms). make_catalog.py turns it, with the instrument's own level, into the gain that puts each catalogue
// instrument at the level of the General MIDI sounds of its family. Output: "FAMILY NOTE DB" lines.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "audio/Synth.h"

using namespace rt::audio;

// The General MIDI program standing for each family (-1: the standard drum kit, for drum kits played on keys).
static const int kReference[18] = {
    0,    // pianos: Acoustic Grand Piano
    11,   // chromatic percussion: Vibraphone
    16,   // organs: Drawbar Organ
    24,   // guitars: Nylon Guitar
    33,   // basses: Fingered Bass
    40,   // strings: Violin
    48,   // ensembles: String Ensemble 1
    56,   // brass: Trumpet
    65,   // reeds: Alto Sax
    73,   // pipes: Flute
    80,   // synth leads: Square Lead
    89,   // synth pads: Warm Pad
    98,   // synth effects: Crystal
    109,  // ethnic: Bagpipe
    -1,   // percussive: the standard drum kit (the catalogue's drum kits)
    -1,   // sound effects: idem
    80,   // 80s synths: Square Lead
    -1,   // drum kits (for the pads): the standard drum kit
};

static double rms(Synth& s, int note) {
    const int frames = 48000;
    s.send(0x90, static_cast<uint8_t>(note), 100);
    std::vector<float> b(static_cast<size_t>(frames) * 2);
    for (int f = 0; f < frames; f += 256) s.render(b.data() + 2 * static_cast<size_t>(f), static_cast<unsigned>(std::min(256, frames - f)));
    s.send(0x80, static_cast<uint8_t>(note), 0);
    s.allSoundsOff();
    std::vector<float> tail(512);
    s.render(tail.data(), 256);
    // The loudest 50 ms, as sfzcheck measures.
    const size_t win = 2 * 2400;
    double best = 0;
    for (size_t w = 0; w + win <= b.size(); w += win / 2) {
        double sum = 0;
        for (size_t k = w; k < w + win; ++k) sum += static_cast<double>(b[k]) * b[k];
        best = std::max(best, std::sqrt(sum / static_cast<double>(win)));
    }
    return best;
}

int main(int argc, char** argv) {
    if (argc < 2) return 2;
    Synth s(48000, true);
    std::string err;
    if (!s.load(std::string(argv[1]), err)) {
        std::fprintf(stderr, "bank: %s\n", err.c_str());
        return 1;
    }
    const auto find = [&](int program) -> Sound {
        if (program < 0) return s.drumKits().front();
        for (const Sound& x : s.sounds())
            if (!x.isSfz() && x.bank == 0 && x.program == program && x.sfont == 0) return x;
        return s.sounds().front();
    };
    int family = 0, note = 0;
    while (std::scanf("%d %d", &family, &note) == 2) {
        if (family < 0 || family > 17) continue;
        s.select(0, find(0));
        const double piano = rms(s, note);
        s.select(0, find(kReference[family]));
        const double ref = rms(s, note);
        std::printf("%d %d %+.1f\n", family, note, piano > 0 && ref > 0 ? 20.0 * std::log10(ref / piano) : 0.0);
        std::fflush(stdout);
    }
}
