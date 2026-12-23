// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace rt::arrange {

constexpr int kRate = 48000;   // of everything in the arrangement (and of the rigs)

// A sound file in memory, as 24-bit samples (three bytes: half the size of what the mixer computes with), with
// its drawing. Never changed once made: clips, undo and the audio thread share it.
struct Wave {
    std::string path;          // UTF-8
    int channels = 1;
    int64_t frames = 0;
    const uint8_t* bytes = nullptr;   // the samples: in DATA, or in the file itself, which the system reads as needed
    std::vector<uint8_t> data;
    std::shared_ptr<const void> map;
    std::vector<float> peaks;  // the highest sample of each group of kPeak frames
    static constexpr int kPeak = 256;

    float at(int64_t frame, int channel) const {
        const uint8_t* p = bytes + (frame * channels + (channels > 1 ? channel : 0)) * 3;
        return static_cast<float>(static_cast<int32_t>((uint32_t(p[0]) << 8) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 24))) * (1.0f / 2147483648.0f);
    }
    static std::shared_ptr<const Wave> make(const std::vector<float>& interleaved, int channels, const std::string& path);
    static int64_t length(const std::string& utf8Path);   // in frames at 48 kHz, without reading it; 0: not a sound
    // Any file libsndfile reads (WAV, FLAC, Ogg, MP3...), brought to 48 kHz. Null with a reason (English).
    static std::shared_ptr<const Wave> load(const std::string& utf8Path, std::string& error);
};

// A WAV of 24 bits at 48 kHz, played from its file: an album of an hour takes no memory. Null: not one of those.
std::shared_ptr<const Wave> openMapped(const std::string& utf8Path, std::string& error);
// Has the system read what is about to be played, so that the sound never waits for the disk. Not on the audio thread.
void readAhead(const Wave& w, int64_t from, int64_t frames);

// Writes interleaved stereo in the format its name says: .flac or .wav (24 bits), .mp3 (320 kbit/s), .opus.
bool saveStereo(const std::string& utf8Path, const std::vector<float>& interleaved, std::string& error, bool floating = false);

} // namespace rt::arrange
