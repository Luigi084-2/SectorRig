// sfizz, built from third_party/sfizz (cmake/Sfizz.cmake), from a C++20 program as Ritournelle is: an instrument
// made of one sample written here, played and rendered off line; then SfzSynth (one instrument per channel,
// volume and pan, loading on its own thread, messages from other threads, an instrument replaced while a note
// sounds) and Synth (FluidSynth and sfizz on the same output).
#include <sfizz.hpp>

#include "audio/Exporter.h"
#include "audio/Performance.h"
#include "audio/SfzLibrary.h"
#include "audio/SfzSynth.h"
#include "audio/Sounds.h"
#include "audio/Synth.h"

#include <sndfile.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <thread>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

static int checks = 0, failures = 0;
#define CHECK(c)                                                                \
    do {                                                                        \
        ++checks;                                                               \
        if (!(c)) {                                                             \
            ++failures;                                                         \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c);            \
        }                                                                       \
    } while (0)

namespace {

const double kPi = 3.14159265358979323846;

// A mono 16-bit WAV file: a sine wave of FREQ Hz, SECONDS long, at RATE.
void writeWav(const std::filesystem::path& path, int rate, double freq, double seconds) {
    const uint32_t frames = static_cast<uint32_t>(rate * seconds);
    std::ofstream f(path, std::ios::binary);
    const auto u32 = [&f](uint32_t v) { f.put(char(v)).put(char(v >> 8)).put(char(v >> 16)).put(char(v >> 24)); };
    const auto u16 = [&f](uint16_t v) { f.put(char(v)).put(char(v >> 8)); };
    f.write("RIFF", 4);
    u32(36 + frames * 2);
    f.write("WAVEfmt ", 8);
    u32(16);
    u16(1);   // PCM
    u16(1);   // mono
    u32(static_cast<uint32_t>(rate));
    u32(static_cast<uint32_t>(rate) * 2);
    u16(2);
    u16(16);
    f.write("data", 4);
    u32(frames * 2);
    for (uint32_t i = 0; i < frames; ++i)
        u16(static_cast<uint16_t>(static_cast<int16_t>(std::lround(16000 * std::sin(2 * kPi * freq * i / rate)))));
}

// The frequency of a signal, from its rising zero crossings.
double frequency(const std::vector<float>& x, int rate) {
    long first = -1, last = -1, n = 0;
    for (size_t i = 1; i < x.size(); ++i)
        if (x[i - 1] < 0 && x[i] >= 0) {
            if (first < 0) first = static_cast<long>(i);
            last = static_cast<long>(i);
            ++n;
        }
    return n > 1 ? (n - 1) * double(rate) / double(last - first) : 0;
}

struct Rendered {
    std::vector<float> left, right;
};

Rendered render(sfz::Sfizz& s, int frames, int block) {
    Rendered r;
    r.left.assign(static_cast<size_t>(frames), 0.f);
    r.right.assign(static_cast<size_t>(frames), 0.f);
    for (int f = 0; f < frames; f += block) {
        const int n = std::min(block, frames - f);
        float* b[2] = {r.left.data() + f, r.right.data() + f};
        s.renderBlock(b, static_cast<size_t>(n));
    }
    return r;
}

float peak(const std::vector<float>& x) {
    float p = 0;
    for (float v : x) p = std::max(p, std::fabs(v));
    return p;
}

// Interleaved stereo, FRAMES frames, rendered by SfzSynth onto silence.
std::vector<float> renderSfz(rt::audio::SfzSynth& s, int frames) {
    std::vector<float> out(static_cast<size_t>(frames) * 2, 0.f);
    for (int f = 0; f < frames; f += 256) {
        const int n = std::min(256, frames - f);
        s.render(out.data() + 2 * static_cast<size_t>(f), static_cast<unsigned>(n));
    }
    return out;
}

std::vector<float> side(const std::vector<float>& stereo, int which, size_t skip = 0) {
    std::vector<float> v;
    for (size_t i = 2 * skip + static_cast<size_t>(which); i < stereo.size(); i += 2) v.push_back(stereo[i]);
    return v;
}

// The same at the pace of a sound card: live, sfizz reads the end of each sample in the background while the
// sound plays (its start is read in advance), so a test rendering faster than real time would outrun it.
std::vector<float> renderLive(rt::audio::SfzSynth& s, int frames, int rate) {
    std::vector<float> out(static_cast<size_t>(frames) * 2, 0.f);
    const auto start = std::chrono::steady_clock::now();
    for (int f = 0; f < frames; f += 256) {
        const int n = std::min(256, frames - f);
        std::this_thread::sleep_until(start + std::chrono::microseconds(int64_t(f) * 1000000 / rate));
        s.render(out.data() + 2 * static_cast<size_t>(f), static_cast<unsigned>(n));
    }
    return out;
}

template <class F>
bool until(F done, rt::audio::SfzSynth& s, int seconds = 20) {   // renders (as the audio thread) until DONE
    const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(seconds);
    while (!done()) {
        if (std::chrono::steady_clock::now() > end) return false;
        renderSfz(s, 256);
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    return true;
}

void sfzSynthTests(const std::filesystem::path& dir) {
    using rt::audio::SfzSynth;
    const int rate = 48000;
    writeWav(dir / "a660.wav", 48000, 660.0, 2.0);
    const std::string a440 = (dir / "a440.sfz").string(), a660 = (dir / "a660.sfz").string();
    {
        std::ofstream(a440) << "<region> sample=a440.wav pitch_keycenter=69 ampeg_release=0.05\n";
        std::ofstream(a660) << "<region> sample=a660.wav pitch_keycenter=69 ampeg_release=0.05\n";
    }

    // Off line, as the exporter: loaded at once; volume, pan, two channels mixed, release.
    {
        SfzSynth s(rate, true);
        s.select(0, a440);
        s.select(1, a660);
        CHECK(s.status(0) == SfzSynth::Status::Ready && s.active(0) && s.active(1));
        s.controlChange(0, 10, 0);     // channel 0 hard left
        s.controlChange(1, 10, 127);   // channel 1 hard right
        s.noteOn(0, 69, 100);
        s.noteOn(1, 69, 100);
        const std::vector<float> out = renderSfz(s, rate / 2);
        const std::vector<float> left = side(out, 0, 2000), right = side(out, 1, 2000);
        std::printf("SfzSynth: left %.2f Hz, right %.2f Hz, peaks %.3f %.3f\n", frequency(left, rate),
                    frequency(right, rate), peak(left), peak(right));
        CHECK(std::fabs(frequency(left, rate) - 440.0) < 1.0);
        CHECK(std::fabs(frequency(right, rate) - 660.0) < 1.5);
        const float full = peak(left);
        // Volume: CC 7 at 64 is a quarter of 127 (squared), at 0 silence.
        s.controlChange(0, 7, 127);
        renderSfz(s, 512);
        const float at127 = peak(side(renderSfz(s, 4800), 0));
        s.controlChange(0, 7, 64);
        renderSfz(s, 512);
        const float at64 = peak(side(renderSfz(s, 4800), 0));
        s.controlChange(0, 7, 0);
        renderSfz(s, 512);
        const float at0 = peak(side(renderSfz(s, 4800), 0));
        std::printf("volume 100: %.3f, 127: %.3f, 64: %.3f, 0: %.4f\n", full, at127, at64, at0);
        CHECK(std::fabs(at64 / at127 - (64.0f / 127.0f) * (64.0f / 127.0f)) < 0.02f);
        CHECK(at0 == 0.f);
        // Release: channelOff ends the notes of channel 0 only.
        s.controlChange(0, 7, 100);
        s.channelOff(0);
        renderSfz(s, rate / 4);
        const std::vector<float> after = renderSfz(s, 4800);
        CHECK(peak(side(after, 0)) == 0.f);
        CHECK(peak(side(after, 1)) > 0.01f);
        s.allNotesOff();
        renderSfz(s, rate / 4);
        CHECK(peak(renderSfz(s, 4800)) == 0.f);
        CHECK(s.dropped() == 0);
    }

    // Each instrument's own gain (sfzGainDb): +6 dB doubles it, changed while it plays; an instrument loaded
    // after takes its own; the one leaving keeps its gain while it finishes.
    {
        SfzSynth s(rate, true);
        s.select(0, a440);
        s.noteOn(0, 69, 100);
        renderSfz(s, 2048);
        const float plain = peak(side(renderSfz(s, 4800), 0));
        rt::audio::setSfzGainDb(a440, 6.0206f);
        s.updateGains();
        renderSfz(s, 512);   // the ramp
        const float louder = peak(side(renderSfz(s, 4800), 0));
        std::printf("gain: 0 dB %.3f, +6 dB %.3f\n", plain, louder);
        CHECK(std::fabs(louder / plain - 2.0f) < 0.02f);
        rt::audio::setSfzGainDb(a660, -6.0206f);
        s.allSoundsOff();
        s.select(0, a660);
        s.noteOn(0, 69, 100);
        renderSfz(s, 2048);
        const float softer = peak(side(renderSfz(s, 4800), 0));
        CHECK(std::fabs(softer / plain - 0.5f) < 0.02f);
        rt::audio::setSfzGainDb(a440, 0);
        rt::audio::setSfzGainDb(a660, 0);
    }

    // Live: loaded by its thread, messages from another thread, an instrument replaced while a note sounds.
    {
        SfzSynth s(rate, false);
        renderSfz(s, 256);   // this thread is now the audio thread
        const auto other = [](auto f) { std::thread(f).join(); };
        other([&] { s.select(0, a440); });
        CHECK(!s.active(0));
        CHECK(until([&] { return s.active(0); }, s));
        CHECK(s.status(0) == SfzSynth::Status::Ready);
        other([&] { s.noteOn(0, 69, 100); });
        std::vector<float> out = renderLive(s, rate / 2, rate);
        CHECK(std::fabs(frequency(side(out, 0, 2000), rate) - 440.0) < 1.0);
        // Replaced while the note is held: the note goes on (the old instrument finishes it), new notes go to
        // the new one.
        other([&] { s.select(0, a660); });
        CHECK(until([&] { return s.status(0) == SfzSynth::Status::Ready; }, s));
        renderSfz(s, 512);
        out = renderLive(s, rate / 4, rate);
        std::printf("held through the change: %.2f Hz, peak %.3f\n", frequency(side(out, 0), rate), peak(side(out, 0)));
        CHECK(std::fabs(frequency(side(out, 0), rate) - 440.0) < 1.5);
        CHECK(peak(side(out, 0)) > 0.01f);
        other([&] { s.noteOff(0, 69); });
        renderLive(s, rate / 4, rate);
        CHECK(peak(renderLive(s, 4800, rate)) == 0.f);
        other([&] { s.noteOn(0, 69, 100); });
        out = renderLive(s, rate / 4, rate);
        std::printf("after the change: %.2f Hz, peak %.3f\n", frequency(side(out, 0, 2000), rate), peak(side(out, 0, 2000)));
        CHECK(std::fabs(frequency(side(out, 0, 2000), rate) - 660.0) < 1.5);
        // A sustain pedal held before the change reaches the new instrument.
        other([&] {
            s.noteOff(0, 69);
            s.controlChange(0, 64, 127);
            s.select(0, a440);
        });
        CHECK(until([&] { return s.status(0) == SfzSynth::Status::Ready; }, s));
        renderSfz(s, 512);
        other([&] {
            s.noteOn(0, 69, 100);
            s.noteOff(0, 69);
        });
        renderLive(s, rate / 4, rate);
        CHECK(peak(side(renderLive(s, 4800, rate), 0)) > 0.01f);   // sustained
        other([&] { s.controlChange(0, 64, 0); });
        renderLive(s, rate / 4, rate);
        CHECK(peak(renderLive(s, 4800, rate)) == 0.f);
        // Back to none: the channel is FluidSynth's again.
        other([&] { s.select(0, std::string()); });
        CHECK(until([&] { return !s.active(0); }, s));
        // A file that is not there: Failed, the channel unchanged.
        other([&] { s.select(1, (dir / "nothing.sfz").string()); });
        CHECK(until([&] { return s.status(1) == SfzSynth::Status::Failed; }, s));
        CHECK(!s.active(1) && !s.error(1).empty());
        // Chosen quickly one after the other: only the last counts.
        other([&] {
            s.select(2, a440);
            s.select(2, a660);
            s.select(2, a440);
        });
        CHECK(until([&] { return s.status(2) == SfzSynth::Status::Ready && s.active(2); }, s));
        other([&] { s.noteOn(2, 69, 100); });
        out = renderLive(s, rate / 4, rate);
        CHECK(std::fabs(frequency(side(out, 0, 2000), rate) - 440.0) < 1.0);
        CHECK(s.dropped() == 0);
    }

    // Synth: FluidSynth (no bank here) and sfizz on the same output; a General MIDI sound gives the channel back.
    {
        rt::audio::Synth synth(rate, true);
        rt::audio::Sound piano;
        piano.sfz = a440;
        piano.family = 0;
        CHECK(piano.isSfz() && !piano.isDrumKit() && piano.category() == 0);
        synth.select(0, piano);
        CHECK(synth.sfz().active(0));
        synth.setGain(1.0f);
        synth.send(0x90, 69, 100);
        std::vector<float> out(static_cast<size_t>(rate / 2) * 2);
        for (int f = 0; f < rate / 2; f += 256)
            synth.render(out.data() + 2 * static_cast<size_t>(f), static_cast<unsigned>(std::min(256, rate / 2 - f)));
        CHECK(std::fabs(frequency(side(out, 0, 4000), rate) - 440.0) < 1.0);
        synth.send(0x80, 69, 0);
        rt::audio::Sound gm;   // General MIDI piano
        synth.select(0, gm);
        CHECK(!synth.sfz().active(0));
    }

    // An SFZ drum kit (family kDrumKitCategory): offered for the pads at the head of drumKits(), and played through
    // its note map: here the kit's key 48 plays General MIDI note 36 (the kick), and 48 itself plays nothing.
    {
        const std::string kit = (dir / "kit48.sfz").string();
        std::ofstream(kit) << "<region> sample=a440.wav key=48 pitch_keycenter=48 ampeg_release=0.05\n";
        std::vector<int> map(128, -1);
        map[36] = 48;
        rt::audio::setSfzNoteMap(kit, map);
        CHECK(rt::audio::sfzNoteMap(kit) && rt::audio::sfzNoteMap(kit)[36] == 48 && rt::audio::sfzNoteMap(kit)[48] == -1);
        rt::audio::Synth synth(rate, true);
        rt::audio::Sound k;
        k.sfz = kit;
        k.name = "Kit";
        k.family = rt::audio::Sound::kDrumKitCategory;
        CHECK(k.isKit() && !k.isDrumKit() && k.category() == rt::audio::Sound::kDrumKitCategory);
        synth.setSfzInstruments({k});
        CHECK(!synth.drumKits().empty() && synth.drumKits().front() == k);
        CHECK(std::find(synth.sounds().begin(), synth.sounds().end(), k) != synth.sounds().end());   // on the keys too
        synth.select(9, k);
        synth.setGain(1.0f);
        const auto play = [&](int note) {
            synth.send(0x99, static_cast<uint8_t>(note), 100);
            std::vector<float> out(static_cast<size_t>(4800) * 2);
            for (int f = 0; f < 4800; f += 256) synth.render(out.data() + 2 * static_cast<size_t>(f), static_cast<unsigned>(std::min(256, 4800 - f)));
            synth.send(0x89, static_cast<uint8_t>(note), 0);
            std::vector<float> tail(static_cast<size_t>(9600) * 2);
            for (int f = 0; f < 9600; f += 256) synth.render(tail.data() + 2 * static_cast<size_t>(f), static_cast<unsigned>(std::min(256, 9600 - f)));
            return peak(out);
        };
        const float kick = play(36), none = play(48);
        std::printf("SFZ kit: note 36 %.3f, note 48 %.4f\n", kick, none);
        CHECK(kick > 0.05f);
        CHECK(none == 0.f);
        CHECK(rt::audio::findKit(synth.drumKits(), k) == 0);
        rt::audio::Sound gone = k;
        gone.sfz = "/nowhere/kit.sfz";
        synth.setSfzInstruments({});
        CHECK(rt::audio::findKit(synth.drumKits(), gone) == -1 || !synth.drumKits()[static_cast<size_t>(rt::audio::findKit(synth.drumKits(), gone))].isSfz());
    }
}

// The user's SFZ instruments: family guessed from the names, files found, the list with them, the take table.
void libraryTests(const std::filesystem::path& dir) {
    using rt::audio::guessSfzFamily;
    const struct {
        const char* path;
        int family;
    } guesses[] = {
        {"/x/Salamander Grand Piano V3/SalamanderGrandPianoV3.sfz", 0},
        {"/x/jRhodes3d/jRhodes3d-stereo.sfz", 0},
        {"/x/Harpsichord/Harpsichord.sfz", 0},                  // not the harp
        {"/x/VSCO-2-CE/Strings/Violin Section Sustain.sfz", 5},
        {"/x/VSCO-2-CE/Woodwinds/Bassoon_Sustain.sfz", 8},      // not the bass
        {"/x/Synth_Bass_01.sfz", 4},
        {"/x/Double Bass Pizz.sfz", 5},
        {"/x/AVL_Drumkits/Red Zeppelin Kit.sfz", 17},
        {"/x/Acoustic Drums.sfz", 17},
        {"/x/Snare 14in.sfz", 14},
        {"/x/Bass Drum 22in.sfz", 14},
        {"/x/Grand Organ/B3_Hammond.sfz", 2},
        {"/x/Brass/French Horn.sfz", 7},
        {"/x/English Horn.sfz", 8},
        {"/x/Instruments/Flute/flute-vib.sfz", 9},               // the file name, not "Instruments"
        {"/x/Nylon Guitar.sfz", 3},
        {"/x/Warm Pad.sfz", 11},
        {"/x/Choir/aahs.sfz", 6},
        {"/x/Marimba.sfz", 1},
        {"/x/custom/bottom/atom.sfz", -1},                       // words: no "tom", no "bottle"
        {"/x/Something/else.sfz", -1},
    };
    for (const auto& g : guesses) {
        const int f = guessSfzFamily(g.path);
        if (f != g.family) std::printf("guess %s: %d, want %d\n", g.path, f, g.family);
        CHECK(f == g.family);
    }
    CHECK(rt::audio::sfzDisplayName("/x/Salamander_Grand-Piano  V3.sfz") == "Salamander Grand Piano V3");

    // Files under a folder, its subfolders too, sorted.
    const std::filesystem::path lib = dir / "lib";
    std::filesystem::create_directories(lib / "Pianos" / "Grand");
    std::ofstream(lib / "b.sfz") << "";
    std::ofstream(lib / "Pianos" / "Grand" / "a.SFZ") << "";
    std::ofstream(lib / "notes.txt") << "";
    const std::vector<std::string> found = rt::audio::findSfzFiles(lib.string());
    CHECK(found.size() == 2);
    CHECK(found.size() == 2 && found[0].find("a.SFZ") != std::string::npos && found[1].find("b.sfz") != std::string::npos);
    CHECK(rt::audio::findSfzFiles(lib.string(), 1).size() == 1);
    CHECK(rt::audio::findSfzFiles((dir / "nowhere").string()).empty());

    // In the list: at the head of their family, by name; found again, or one of their family.
    using rt::audio::Sound;
    std::vector<Sound> bank;
    for (int p : {0, 1, 24, 25, 40}) {
        Sound s;
        s.program = p;
        s.name = "GM " + std::to_string(p);
        bank.push_back(s);
    }
    Sound zPiano, aPiano, guitar, synth;
    zPiano.sfz = "/z.sfz", zPiano.name = "Z piano", zPiano.family = 0;
    aPiano.sfz = "/a.sfz", aPiano.name = "A piano", aPiano.family = 0;
    guitar.sfz = "/g.sfz", guitar.name = "Guitar", guitar.family = 3;
    synth.sfz = "/s.sfz", synth.name = "Synth", synth.family = 16;
    std::vector<Sound> list = bank;
    rt::audio::insertSfz(list, {zPiano, guitar, synth, aPiano});
    CHECK(list.size() == 9);
    std::string order;
    for (const Sound& s : list) order += s.name + "|";
    std::printf("list: %s\n", order.c_str());
    CHECK(order == "A piano|Z piano|GM 0|GM 1|Guitar|GM 24|GM 25|GM 40|Synth|");
    CHECK(rt::audio::nextCategoryStart(list, 0) == 4);       // the next family starts with its SFZ instrument
    CHECK(rt::audio::findSound(list, guitar) == 4);
    Sound gone = guitar;
    gone.sfz = "/removed.sfz";
    CHECK(rt::audio::findSound(list, gone) == 4);            // one of its family: the guitars
    Sound gm40;
    gm40.program = 40;
    CHECK(rt::audio::findSound(list, gm40) == 7);
    CHECK(rt::audio::findSound({}, gm40) == -1);

    // The take table: one number per file, any number of times.
    const int id = rt::audio::sfzId("/some/file.sfz");
    CHECK(id >= 0 && rt::audio::sfzId("/some/file.sfz") == id && rt::audio::sfzPath(id) == "/some/file.sfz");
    CHECK(rt::audio::sfzId("") == -1 && rt::audio::sfzPath(-1).empty() && rt::audio::sfzPath(1 << 20).empty());
}

// A take played on an SFZ instrument, written as a file by the exporter (off line, at another rate).
void exportTest(const std::filesystem::path& dir, const std::string& bank) {
    using namespace rt::audio;
    Performance take;
    take.rate = 48000;
    take.length = 48000;
    PerfEvent sel;
    sel.kind = PerfEvent::Select;
    sel.d1 = 0;
    sel.sfz = sfzId((dir / "a440.sfz").string());
    take.setup.push_back(sel);
    PerfEvent on;
    on.frame = 0;
    on.status = 0x90;
    on.d1 = 69;
    on.d2 = 100;
    PerfEvent off = on;
    off.frame = 36000;
    off.status = 0x80;
    off.d2 = 0;
    take.events = {on, off};
    ExportOptions o;
    o.format = ExportOptions::Flac;
    o.rate = 44100;
    o.bits = 24;
    o.path = dir / "sfz-take.flac";
    std::string error;
    const bool ok = Exporter::write(take, {bank}, o, nullptr, nullptr, error);
    if (!ok) std::printf("export: %s\n", error.c_str());
    CHECK(ok);
    SF_INFO info{};
    SNDFILE* f = sf_open(o.path.string().c_str(), SFM_READ, &info);
    CHECK(f != nullptr);
    if (!f) return;
    std::vector<float> all(static_cast<size_t>(info.frames) * static_cast<size_t>(info.channels));
    sf_readf_float(f, all.data(), info.frames);
    sf_close(f);
    std::vector<float> left;
    for (sf_count_t i = 4000; i < 30000 && i < info.frames; ++i) left.push_back(all[static_cast<size_t>(i * info.channels)]);
    std::printf("exported: %d Hz, %.2f Hz, peak %.3f\n", info.samplerate, frequency(left, info.samplerate), peak(left));
    CHECK(info.samplerate == 44100);
    CHECK(std::fabs(frequency(left, info.samplerate) - 440.0) < 1.0);
    CHECK(peak(left) > 0.01f);
}

}  // namespace

int main(int argc, char** argv) {
    const std::filesystem::path dir = std::filesystem::temp_directory_path() / "ritournelle-test-sfz";
    std::filesystem::create_directories(dir);
    // The sample at 48 kHz, played at 44.1 kHz: sfizz converts the rate.
    writeWav(dir / "a440.wav", 48000, 440.0, 2.0);
    const std::string sfz = "<region> sample=a440.wav pitch_keycenter=69 lokey=0 hikey=127 ampeg_release=0.05\n";

    const int rate = 44100, block = 256;
    sfz::Sfizz s;
    s.setSampleRate(rate);
    s.setSamplesPerBlock(block);
    s.enableFreeWheeling();   // off line: every sample read before it is needed
    CHECK(s.loadSfzString((dir / "test.sfz").string(), sfz));
    CHECK(s.getNumRegions() == 1);

    // Each note at its pitch (the sample is A 440), then gone once released.
    for (int note : {69, 81, 57, 76}) {
        s.noteOn(10, note, 100);
        const Rendered r = render(s, rate / 2, block);
        const std::vector<float> mid(r.left.begin() + 2000, r.left.end() - 2000);
        const double want = 440.0 * std::pow(2.0, (note - 69) / 12.0);
        const double got = frequency(mid, rate);
        std::printf("note %d: %.2f Hz (want %.2f), peak %.3f\n", note, got, want, peak(mid));
        CHECK(std::fabs(got - want) < want * 0.002);
        CHECK(peak(mid) > 0.02f && peak(mid) < 1.0f);
        CHECK(s.getNumActiveVoices() == 1);
        s.noteOff(0, note, 0);
        render(s, rate / 4, block);
        CHECK(s.getNumActiveVoices() == 0);
    }

    // A note started inside a block (delay): silent before it, sounding after.
    {
        s.noteOn(100, 69, 127);
        const Rendered r = render(s, block, block);
        float before = 0;
        for (int i = 0; i < 100; ++i) before = std::max(before, std::fabs(r.left[static_cast<size_t>(i)]));
        CHECK(before == 0.f);
        CHECK(peak(r.left) > 0.f);
        s.allSoundOff();
        render(s, block, block);
        CHECK(s.getNumActiveVoices() == 0);
    }

    // A sample that is not there: the instrument still loads, and plays nothing.
    {
        sfz::Sfizz m;
        m.setSampleRate(rate);
        m.setSamplesPerBlock(block);
        m.enableFreeWheeling();
        m.loadSfzString((dir / "missing.sfz").string(), "<region> sample=nothing-here.wav\n");
        m.noteOn(0, 60, 100);
        CHECK(peak(render(m, 4096, block).left) == 0.f);
    }

    sfzSynthTests(dir);
    libraryTests(dir);
    if (argc > 1) exportTest(dir, argv[1]);
    else std::printf("SKIP export: no bank given\n");
    std::filesystem::remove_all(dir);
    std::printf("%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
