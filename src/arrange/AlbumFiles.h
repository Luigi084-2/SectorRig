// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <atomic>
#include <cstdint>
#include <memory>
#include <random>
#include <string>
#include <vector>

namespace rt::arrange {

// 48 kHz to 44.1 kHz, exactly 147 for 160, piece after piece: a file cut in tracks has no seam.
class ToCdRate {
public:
    ToCdRate();
    void push(const float* stereo, int frames, std::vector<float>& out);     // added to OUT
    void finish(std::vector<float>& out);                                     // the last ones: as long as what came in
private:
    static constexpr int kUp = 147, kDown = 160, kHalf = 48;                  // frames of 48 kHz each side of a point
    std::vector<float> m_table, m_x;                                          // M_X: the last frames in, interleaved
    int64_t m_in = 0, m_out = 0, m_base = 0;
    void make(std::vector<float>& out);
};

struct Tags { std::string title, artist, album, albumArtist, year, genre, isrc; int track = 0, tracks = 0; std::vector<uint8_t> cover; std::string coverType; };

enum class FileKind { Wav24, Wav16, Flac24, Flac16, Mp3 };
const char* ending(FileKind k);

// A stereo sound file written piece by piece. 16 bits are dithered (triangular), so that fades stay clean.
class SoundWriter {
public:
    SoundWriter();
    ~SoundWriter();
    bool open(const std::string& utf8Path, FileKind kind, int rate, std::string& error);
    bool write(const float* stereo, int frames);
    void keep();                                                              // readable as it is now, should the program stop
    bool close(std::string& error);
    int64_t frames() const { return m_frames; }
private:
    void* m_file = nullptr;
    FileKind m_kind = FileKind::Wav24;
    int64_t m_frames = 0;
    std::minstd_rand m_noise{1};
    float m_last[2] = {0, 0};
    std::vector<int> m_ints;
};

// Title, artist, cover... in a FLAC or MP3 file already written; nothing for a WAV.
bool writeTags(const std::string& utf8Path, FileKind kind, const Tags& t, std::string& error);

// The master written in one go to several sets of files: for each, a file a song or one for all, of a kind and a rate.
class Mastered;
struct Output {
    FileKind kind = FileKind::Wav24;
    int rate = 48000;                                      // or 44100
    bool tails = true;                                     // the silence before the next song belongs to the end of the file
    std::vector<std::string> files;                        // UTF-8, one a song, or a single one
    std::vector<Tags> tags;                                // one a song, or none
};
struct Checked { double lufs = -120, peak = -120; double seconds = 0; };   // measured on what was written
bool deliver(const Mastered& m, const std::vector<Output>& outputs, std::vector<Checked>& checked, std::atomic<double>* progress, const std::atomic<bool>* cancel, std::string& error);

// The sheet of a CD, for the programs that burn them. Places in frames of 44.1 kHz, multiples of 588.
struct CueTrack { std::string title, artist, isrc; int64_t silence = 0, start = 0; };   // SILENCE: where the one before it begins
std::string cueSheet(const std::string& wavName, const std::string& title, const std::string& artist, const std::vector<CueTrack>& tracks);

// "fr-abc-26-00012" or "FRABC2600012": the twelve signs, capitals; empty: not a code.
std::string cleanIsrc(const std::string& text);
std::string nextIsrc(const std::string& code, int by);     // the numbers after it

} // namespace rt::arrange
