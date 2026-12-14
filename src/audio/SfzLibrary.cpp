// SPDX-License-Identifier: GPL-3.0-or-later
#include "SfzLibrary.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <system_error>

namespace rt::audio {
namespace {

namespace fs = std::filesystem;

// Paths in UTF-8 (std::string), as everywhere in Ritournelle's core.
fs::path fromUtf8(const std::string& s) { return fs::path(std::u8string(s.begin(), s.end())); }
std::string toUtf8(const fs::path& p) {
    const std::u8string u = p.u8string();
    return std::string(u.begin(), u.end());
}

// Lower case words separated by single spaces, with a space before and after: "SalamanderGrandPianoV3" gives
// " salamander grand piano v 3 " (a capital after a small letter, and a change between letters and digits,
// start a word).
std::string words(const std::string& text) {
    std::string out = " ";
    char prev = 0;
    for (char c : text) {
        const unsigned char u = static_cast<unsigned char>(c);
        if (!std::isalnum(u)) {
            if (out.back() != ' ') out += ' ';
            prev = 0;
            continue;
        }
        const unsigned char p = static_cast<unsigned char>(prev);
        const bool split = prev && ((std::isupper(u) && std::islower(p)) || (std::isdigit(u) != 0) != (std::isdigit(p) != 0));
        if (split && out.back() != ' ') out += ' ';
        out += static_cast<char>(std::tolower(u));
        prev = c;
    }
    if (out.back() != ' ') out += ' ';
    return out;
}

bool hasWord(const std::string& text, const std::string& word) {
    return text.find(' ' + word + ' ') != std::string::npos || text.find(' ' + word + "s ") != std::string::npos;
}

struct Rule {
    int family;
    std::vector<std::string> words;
};

// In order: the first rule with a word found wins, so the narrower ones come first ("bassoon" before "bass",
// "harpsichord" before "harp", "bass drum" before "bass", "violin" before "strings").
const std::vector<Rule>& rules() {
    static const std::vector<Rule> r = {
        {0, {"harpsichord", "cembalo", "clavinet", "clavichord"}},
        // A whole kit (for the pads, Sound::kDrumKitCategory) before a single drum.
        {17, {"drumkit", "drum kit", "drumkits", "drum kits", "kit", "kits", "drums"}},
        {14, {"bass drum", "bassdrum", "kick", "drum", "snare", "tom", "toms", "cymbal", "hihat",
              "hi hat", "conga", "bongo", "taiko", "cajon", "tabla", "timbale", "cowbell", "tambourine", "shaker",
              "woodblock", "wood block", "djembe", "perc", "percussion", "steelpan", "steel pan"}},
        {8, {"sax", "saxophone", "alto sax", "tenor sax", "oboe", "clarinet", "bassoon", "contrabassoon",
             "english horn", "cor anglais"}},
        {13, {"sitar", "banjo", "shamisen", "koto", "kalimba", "bagpipe", "fiddle", "shanai", "shehnai", "oud",
              "bouzouki", "erhu", "guzheng", "santoor"}},
        {5, {"violin", "viola", "cello", "violoncello", "contrabass", "double bass", "doublebass", "harp", "pizz",
             "pizzicato", "timpani", "tremolo"}},
        {6, {"string", "ensemble", "choir", "choral", "voice", "vocal", "vox", "aah", "ooh", "orchestra", "section"}},
        {1, {"celesta", "glockenspiel", "glock", "music box", "musicbox", "vibraphone", "vibes", "marimba",
             "xylophone", "tubular", "bell", "chime", "dulcimer", "carillon"}},
        {2, {"organ", "hammond", "b 3", "accordion", "harmonica", "harmonium", "bandoneon", "melodica"}},
        {0, {"piano", "pianoforte", "grand", "rhodes", "wurli", "wurlitzer", "epiano", "e piano", "fortepiano"}},
        {7, {"trumpet", "trombone", "tuba", "horn", "brass", "flugelhorn", "flugel", "cornet", "euphonium", "sousaphone"}},
        {9, {"flute", "piccolo", "recorder", "panflute", "pan flute", "whistle", "ocarina", "shakuhachi", "bottle", "fife"}},
        {4, {"bass", "upright bass", "fretless"}},
        {3, {"guitar", "gtr", "nylon", "strat", "telecaster", "ukulele", "mandolin", "dobro"}},
        {11, {"pad", "atmosphere", "texture"}},
        {10, {"lead", "saw", "sawtooth", "square", "synth"}},
        {15, {"fx", "sfx", "effect", "noise", "rain", "wind", "thunder"}},
    };
    return r;
}

int familyOf(const std::string& text) {
    const std::string w = words(text);
    for (const Rule& r : rules())
        for (const std::string& word : r.words)
            if (hasWord(w, word)) return r.family;
    return -1;
}

} // namespace

int guessSfzFamily(const std::string& path) {
    const fs::path p = fromUtf8(path);
    // The file name first, then each folder going up (three at most: further up is the user's own tree).
    int f = familyOf(toUtf8(p.stem()));
    fs::path dir = p.parent_path();
    for (int up = 0; f < 0 && up < 3 && !dir.empty() && dir != dir.parent_path(); ++up) {
        f = familyOf(toUtf8(dir.filename()));
        dir = dir.parent_path();
    }
    return f;
}

std::string sfzDisplayName(const std::string& path) {
    std::string name = toUtf8(fromUtf8(path).stem());
    std::replace(name.begin(), name.end(), '_', ' ');
    std::replace(name.begin(), name.end(), '-', ' ');
    std::string out;
    for (char c : name)
        if (c != ' ' || (!out.empty() && out.back() != ' ')) out += c;
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out.empty() ? toUtf8(fromUtf8(path).filename()) : out;
}

std::vector<std::string> findSfzFiles(const std::string& folder, std::size_t max) {
    std::vector<std::string> out;
    std::error_code ec;
    fs::recursive_directory_iterator it(fromUtf8(folder), fs::directory_options::skip_permission_denied, ec);
    for (; !ec && it != fs::recursive_directory_iterator() && out.size() < max; it.increment(ec)) {
        std::error_code e2;
        if (!it->is_regular_file(e2)) continue;
        std::string ext = toUtf8(it->path().extension());
        std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (ext == ".sfz") out.push_back(toUtf8(it->path()));
    }
    std::sort(out.begin(), out.end());
    return out;
}

} // namespace rt::audio
