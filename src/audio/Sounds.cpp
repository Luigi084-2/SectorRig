// SPDX-License-Identifier: GPL-3.0-or-later
#include "Sounds.h"

#include <algorithm>
#include <map>
#include <mutex>

namespace rt::audio {

const char* categoryName(int category) {
    static const char* names[] = {
        "Pianos", "Chromatic percussion", "Organs", "Guitars", "Basses", "Strings", "Ensembles", "Brass",
        "Reeds", "Pipes and flutes", "Synth leads", "Synth pads", "Synth effects", "World", "Percussion",
        "Sound effects", "80s synths", "Drum kits"};
    static_assert(sizeof names / sizeof names[0] == kCategoryCount, "one name per family");
    return category >= 0 && category < kCategoryCount ? names[category] : "";
}

void sortSounds(const std::vector<Sound>& all, std::vector<Sound>& melodic, std::vector<Sound>& kits) {
    melodic.clear();
    kits.clear();
    for (const Sound& s : all) (s.isDrumKit() ? kits : melodic).push_back(s);
    std::stable_sort(melodic.begin(), melodic.end(), [](const Sound& a, const Sound& b) {
        if (a.sfont != b.sfont) return a.sfont < b.sfont;   // the 80s synths after the General MIDI sounds
        return a.program != b.program ? a.program < b.program : a.bank < b.bank;
    });
    std::stable_sort(kits.begin(), kits.end(), [](const Sound& a, const Sound& b) {
        return a.program != b.program ? a.program < b.program : a.bank < b.bank;
    });
    melodic.insert(melodic.end(), kits.begin(), kits.end());
}

void insertSfz(std::vector<Sound>& sounds, std::vector<Sound> sfz) {
    std::stable_sort(sfz.begin(), sfz.end(), [](const Sound& a, const Sound& b) {
        return a.category() != b.category() ? a.category() < b.category() : a.name < b.name;
    });
    std::vector<Sound> out;
    out.reserve(sounds.size() + sfz.size());
    size_t j = 0;
    for (const Sound& s : sounds) {
        while (j < sfz.size() && sfz[j].category() <= s.category()) out.push_back(sfz[j++]);
        out.push_back(s);
    }
    while (j < sfz.size()) out.push_back(sfz[j++]);
    sounds = std::move(out);
}

int findKit(const std::vector<Sound>& kits, const Sound& wanted) {
    for (size_t i = 0; i < kits.size(); ++i)
        if (kits[i] == wanted) return static_cast<int>(i);
    for (size_t i = 0; i < kits.size(); ++i)
        if (!kits[i].isSfz()) return static_cast<int>(i);
    return kits.empty() ? -1 : 0;
}

int findSound(const std::vector<Sound>& list, const Sound& wanted) {
    if (list.empty()) return -1;
    for (size_t i = 0; i < list.size(); ++i)
        if (list[i] == wanted) return static_cast<int>(i);
    for (size_t i = 0; i < list.size(); ++i)
        if (list[i].category() == wanted.category()) return static_cast<int>(i);
    return 0;
}

namespace {
std::mutex g_sfzLock;
std::vector<std::string>& sfzTable() {
    static std::vector<std::string> t;
    return t;
}
} // namespace

int sfzId(const std::string& path) {
    if (path.empty()) return -1;
    std::lock_guard<std::mutex> lock(g_sfzLock);
    auto& t = sfzTable();
    for (size_t i = 0; i < t.size(); ++i)
        if (t[i] == path) return static_cast<int>(i);
    t.push_back(path);
    return static_cast<int>(t.size()) - 1;
}

std::string sfzPath(int id) {
    std::lock_guard<std::mutex> lock(g_sfzLock);
    const auto& t = sfzTable();
    return id >= 0 && id < static_cast<int>(t.size()) ? t[static_cast<size_t>(id)] : std::string();
}

namespace {
std::map<std::string, float>& gainTable() {
    static std::map<std::string, float> t;
    return t;
}
} // namespace

void setSfzGainDb(const std::string& path, float db) {
    std::lock_guard<std::mutex> lock(g_sfzLock);
    gainTable()[path] = db;
}

namespace {
struct NoteMap {
    bool set = false;
    int8_t key[128];
};
std::map<std::string, NoteMap>& mapTable() {
    static std::map<std::string, NoteMap> t;   // never shrinks: pointers handed out stay valid
    return t;
}
} // namespace

void setSfzNoteMap(const std::string& path, const std::vector<int>& map) {
    std::lock_guard<std::mutex> lock(g_sfzLock);
    NoteMap& m = mapTable()[path];
    if (map.empty()) {
        m.set = false;
        return;
    }
    int8_t key[128];
    for (int k = 0; k < 128; ++k) key[k] = static_cast<int8_t>(k < static_cast<int>(map.size()) && map[static_cast<size_t>(k)] >= 0 && map[static_cast<size_t>(k)] < 128 ? map[static_cast<size_t>(k)] : -1);
    if (m.set && std::equal(key, key + 128, m.key)) return;   // the audio thread may be reading it
    std::copy(key, key + 128, m.key);
    m.set = true;
}

const int8_t* sfzNoteMap(const std::string& path) {
    std::lock_guard<std::mutex> lock(g_sfzLock);
    auto& t = mapTable();
    const auto it = t.find(path);
    return it != t.end() && it->second.set ? it->second.key : nullptr;
}

float sfzGainDb(const std::string& path) {
    std::lock_guard<std::mutex> lock(g_sfzLock);
    const auto& t = gainTable();
    const auto it = t.find(path);
    return it == t.end() ? 0.0f : it->second;
}

int nextCategoryStart(const std::vector<Sound>& sounds, int from) {
    const int n = static_cast<int>(sounds.size());
    if (n == 0) return -1;
    if (from < 0 || from >= n) return 0;
    const int cat = sounds[from].category();
    for (int k = 1; k < n; ++k) {
        const int i = (from + k) % n;
        if (sounds[i].category() != cat) return i;
    }
    return from;
}

int previousCategoryStart(const std::vector<Sound>& sounds, int from) {
    const int n = static_cast<int>(sounds.size());
    if (n == 0) return -1;
    if (from < 0 || from >= n) return 0;
    // Back to the last sound of another family, then to the first of that family.
    const int cat = sounds[from].category();
    int i = from;
    int k = 1;
    for (; k < n; ++k) {
        i = (from - k + n) % n;
        if (sounds[i].category() != cat) break;
    }
    if (k == n) return from;   // one family only
    const int prev = sounds[i].category();
    for (int j = 1; j < n; ++j) {
        const int before = (i - 1 + n) % n;
        if (sounds[before].category() != prev) break;
        i = before;
    }
    return i;
}

int padDrumNote(int pad) {
    static const int notes[16] = {
        36, 38, 42, 46, 39, 45, 50, 49,    // kick, snare, closed hi-hat, open hi-hat, clap, low tom, high tom, crash
        37, 40, 44, 51, 53, 54, 56, 57,    // side stick, snare 2, pedal hi-hat, ride, ride bell, tambourine, cowbell, crash 2
    };
    return pad >= 0 && pad < 16 ? notes[pad] : 36 + pad;
}

const char* drumNoteName(int note) {
    switch (note) {
    case 35: return "Kick 2";
    case 36: return "Kick";
    case 37: return "Side stick";
    case 38: return "Snare";
    case 39: return "Hand clap";
    case 40: return "Snare 2";
    case 41: return "Low floor tom";
    case 42: return "Closed hi-hat";
    case 43: return "High floor tom";
    case 44: return "Pedal hi-hat";
    case 45: return "Low tom";
    case 46: return "Open hi-hat";
    case 47: return "Low-mid tom";
    case 48: return "High-mid tom";
    case 49: return "Crash cymbal";
    case 50: return "High tom";
    case 51: return "Ride cymbal";
    case 52: return "Chinese cymbal";
    case 53: return "Ride bell";
    case 54: return "Tambourine";
    case 55: return "Splash cymbal";
    case 56: return "Cowbell";
    case 57: return "Crash cymbal 2";
    case 58: return "Vibraslap";
    case 59: return "Ride cymbal 2";
    case 60: return "High bongo";
    case 61: return "Low bongo";
    case 62: return "Mute high conga";
    case 63: return "Open high conga";
    case 64: return "Low conga";
    case 65: return "High timbale";
    case 66: return "Low timbale";
    case 67: return "High agogo";
    case 68: return "Low agogo";
    case 69: return "Cabasa";
    case 70: return "Maracas";
    case 71: return "Short whistle";
    case 72: return "Long whistle";
    case 73: return "Short guiro";
    case 74: return "Long guiro";
    case 75: return "Claves";
    case 76: return "High wood block";
    case 77: return "Low wood block";
    case 78: return "Mute cuica";
    case 79: return "Open cuica";
    case 80: return "Mute triangle";
    case 81: return "Open triangle";
    default: return nullptr;
    }
}

} // namespace rt::audio
