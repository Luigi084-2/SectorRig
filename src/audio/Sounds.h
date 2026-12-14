// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace rt::audio {

// One preset of a SoundFont bank: a sound to play.
struct Sound {
    int bank = 0;           // MIDI bank (0 = General MIDI; 128 = drum kits)
    int program = 0;        // 0..127
    std::string name;       // as written in the bank (ASCII, up to 20 characters)
    int sfont = 0;          // which bank file: 0 = the main one (General MIDI), 1 = Ritournelle 80s
    std::string sfz;        // an SFZ instrument (its .sfz file) instead of a SoundFont preset, played by sfizz
    int family = -1;        // its family (category()), for an SFZ instrument
    float gainDb = 0;       // an SFZ instrument's own gain, to sit level with the others (not part of ==)

    bool isDrumKit() const { return sfz.empty() && bank >= 128; }   // a drum kit of the SoundFont bank
    bool isSfz() const { return !sfz.empty(); }
    // A drum kit, of the bank or SFZ (family kDrumKitCategory): offered for the pads, and on the keys one drum
    // per key. Its notes are General MIDI drum notes (an SFZ kit laid out otherwise has a note map, sfzNoteMap).
    bool isKit() const { return isDrumKit() || (isSfz() && family == kDrumKitCategory); }
    // Family: the General MIDI ones, 0 = Pianos... 15 = Sound effects (program / 8), then 16 = 80s synths
    // (everything of the Ritournelle 80s bank).
    int category() const {
        if (isSfz()) return family >= 0 && family <= kDrumKitCategory ? family : 0;
        if (isDrumKit()) return kDrumKitCategory;
        return sfont == kSynth80Bank ? kSynth80Category : program / 8;
    }
    bool operator==(const Sound& o) const {
        return bank == o.bank && program == o.program && sfont == o.sfont && sfz == o.sfz;
    }

    static constexpr int kSynth80Bank = 1;
    static constexpr int kSynth80Category = 16;
    static constexpr int kDrumKitCategory = 17;     // a drum kit on the keys: one drum per key
};

// The 16 General MIDI families, the 80s synths and the drum kits, in English (the interface translates them).
constexpr int kCategoryCount = 18;
// Keys playing a drum kit: the key played minus this is the General MIDI drum note (C3, the MiniLab's lowest
// key at rest, plays the kick, C2 = 36).
constexpr int kKitKeyOffset = 12;
const char* categoryName(int category);

// Splits the presets of a bank: melodic sounds ordered by program then bank (each General MIDI sound
// followed by its variations, so the families stay together), and drum kits ordered by program. The drum
// kits are also at the end of the melodic list: a kit can be played on the keys too.
void sortSounds(const std::vector<Sound>& all, std::vector<Sound>& melodic, std::vector<Sound>& kits);

// Puts SFZ instruments into a sorted list: each at the head of its family, before the SoundFont sounds of that
// family, the instruments of a family in the order of their names.
void insertSfz(std::vector<Sound>& sounds, std::vector<Sound> sfz);

// WANTED in LIST; if it is not there (an instrument removed, another bank), the first sound of its family;
// else the first sound; -1 for an empty list.
int findSound(const std::vector<Sound>& list, const Sound& wanted);
// A drum kit in KITS: WANTED itself, else the first kit of the bank (an SFZ kit gone), else the first; -1 if none.
int findKit(const std::vector<Sound>& kits, const Sound& wanted);

// The SFZ files, numbered for the events of a take (PerfEvent::sfz), which hold no text: one number per path
// for the life of the program. Any thread.
int sfzId(const std::string& path);         // -1 for ""
std::string sfzPath(int id);                // "" for an unknown number
// The gain of each SFZ instrument (dB), wherever it plays (keys, loop, export): set from the list of instruments.
void setSfzGainDb(const std::string& path, float db);
float sfzGainDb(const std::string& path);   // 0 for one never set
// An SFZ drum kit's note map: for each General MIDI note (0..127) the key of the kit that plays it (-1: none).
// For kits not laid out as General MIDI (the catalogue gives their map). nullptr for none (notes as they are);
// the pointer stays valid for the life of the program.
void setSfzNoteMap(const std::string& path, const std::vector<int>& map);   // empty: none
const int8_t* sfzNoteMap(const std::string& path);

// Index of the next sound in the list after `from` (wrapping) whose family differs: the first sound of
// the next family. -1 for an empty list.
int nextCategoryStart(const std::vector<Sound>& sounds, int from);
// The first sound of the family before the one of FROM (wraps); -1 for an empty list.
int previousCategoryStart(const std::vector<Sound>& sounds, int from);

// Pads of the MiniLab 3: the General MIDI drum note each one plays (bank A: pads 1-8, bank B: 9-16).
// Bank A is a basic kit (kick, snare, hi-hats, clap, toms, crash), bank B its extras.
int padDrumNote(int pad);
const char* drumNoteName(int note);   // English name of a General MIDI drum note ("Kick"...), or nullptr

} // namespace rt::audio
