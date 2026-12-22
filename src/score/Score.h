// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <string>
#include <vector>

#include "audio/MidiFile.h"

namespace rt::score {

// A piece to play or to follow: its notes in beats (quarter notes), on two staves (0: treble, right hand;
// 1: bass, left hand). No Qt here.
struct Note {
    double start = 0;      // beats from the start
    double length = 1;     // beats
    int key = 60;          // MIDI note (60 = C4)
    int velocity = 80;
    int staff = 0;
};

struct Score {
    std::string title;
    std::string composer;
    int level = 0;         // 1 beginner, 2 intermediate, 3 advanced; 0: not known (an imported piece)
    std::string genre;     // "Classical", "Baroque", "Folk", "Christmas"... (English key, see ScoreFiles)
    double bpm = 100;      // quarter notes a minute
    int beatsPerBar = 4;
    int beatUnit = 4;
    int keyFifths = 0;     // -7 (7 flats) .. 7 (7 sharps)
    std::vector<Note> notes;   // by start, then key

    double barBeats() const { return beatsPerBar * 4.0 / beatUnit; }
    double endBeat() const;    // the end of the last note
    int barCount() const;      // whole bars up to the end
    void sort();
};

// SectorRig's own text for the pieces it ships (.rsc), one line per field:
//   title: Au clair de la lune        composer: ...        level: 1        tempo: 100        genre: Folk
//   time: 4/4                          key: 0  (sharps > 0, flats < 0)
//   right: c5/4 c5 c5 d5 | e5/2 d5 |   (several "right:" lines follow each other; also "left:")
// A note: letter, then # or b, then octave (c4 = middle C); r: a rest; notes joined by +: a chord. /4: a quarter
// note (1 whole, 2 half, 4, 8, 16, 32), a dot after it: dotted, t: a triplet; a note without a length keeps
// the one before. ~ at the end: tied to the next one. | (bars) and lines starting with # are for reading only.
// False with a reason (English) when the text cannot be read.
bool parseText(const std::string& text, Score& out, std::string& error);

// A MIDI file as a score: tempo, time and key from the file; staves from the tracks (or from the pitch, for a
// single track); drums left out. Starts and lengths rounded to a 32nd note.
Score fromMidi(const audio::MidiFileData& midi, const std::string& title);

// How a note is written in a key: its line or space (diatonic step: C4 = 28, D4 = 29...) and its sign.
struct Spelling {
    int step = 28;
    int alter = 0;         // -1 flat, 0, 1 sharp
};
Spelling spell(int key, int keyFifths);
int keyAlter(int step, int keyFifths);   // the sign the key gives a step (-1, 0, 1)

// The written notes of a staff: chords and rests, cut at the bar lines (tied over them), in note values.
struct Glyph {
    int bar = 0;
    double start = 0;      // beats from the start of the piece
    double length = 0;     // beats
    int value = 4;         // 1 whole, 2 half, 4 quarter, 8 eighth, 16, 32
    int dots = 0;
    bool rest = false;
    bool tied = false;     // tied to the next glyph (the same notes go on)
    std::vector<int> keys; // the notes of a chord
};
struct Notation {
    std::vector<Glyph> staff[2];
    int bars = 0;
};
Notation layout(const Score& score);

// How hard a piece looks (1 beginner, 2 intermediate, 3 advanced), from the notes a second at its tempo, the
// chords and the jumps: a guess for the pieces that do not say it.
int estimateLevel(const Score& score);

} // namespace rt::score
