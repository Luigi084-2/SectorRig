// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <atomic>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "audio/AsioDevice.h"

namespace rt::audio {

// The sound card: a stereo output stream, through miniaudio (WASAPI then DirectSound on Windows, Core Audio on
// macOS, PulseAudio / PipeWire then ALSA on Linux) or an ASIO driver (Windows), on the system's default output device or the one chosen.
// On the default device, on Windows and macOS, the stream follows the system when the user changes it. No Qt here.
//
// render is called on the audio thread for every buffer: it must fill frames * 2 interleaved floats and
// never wait (no lock that the GUI may hold for long, no allocation, no file).
class AudioOutput {
public:
    using RenderFn = std::function<void(float* interleaved, unsigned frames)>;
    // The stream stopped by itself (device unplugged, driver error...): called on any thread.
    // What comes in (guitar, microphone), given on the audio thread just before render(), as many frames: stereo,
    // interleaved. Only when Choice::input is on.
    using InputFn = std::function<void(const float* interleaved, unsigned frames)>;
    using ProblemFn = std::function<void(const std::string& text)>;

    // An output device: id is miniaudio's identifier written as text (kept in the settings, the same from one
    // start to the next), name is what the system calls it.
    struct DeviceInfo {
        std::string id, name;
        bool isDefault = false;
    };
    // An ASIO driver among the outputs: "asio:" and its class. It brings its own inputs: "asio:" and the first of a pair.
    static bool isAsio(const std::string& id) { return id.rfind("asio:", 0) == 0; }
    bool asio() const { return m_asio != nullptr; }
    std::vector<DeviceInfo> asioInputs() const;   // of the driver that is open
    static std::vector<DeviceInfo> devices();
    static std::vector<DeviceInfo> inputs();

    // What the user chose: a device (empty: the system's default), the frames of a buffer (0: automatic),
    // the exclusive mode (WASAPI only: the device for SectorRig alone, the shortest delay).
    struct Choice {
        std::string deviceId;
        unsigned bufferFrames = 0;
        bool exclusive = false;
        bool input = false;         // also opens an input (then everything runs at 48 kHz, the rate of amp captures)
        std::string inputId;        // empty: the system's default input
    };
    static unsigned automaticFrames(bool exclusive) { return exclusive ? 128 : 256; }

    AudioOutput(RenderFn render, ProblemFn problem);
    ~AudioOutput();
    void setInput(InputFn f) { m_input = std::move(f); }   // before open()
    bool inputOpen() const { return m_inputOpen; }
    const std::string& inputName() const { return m_inputName; }
    AudioOutput(const AudioOutput&) = delete;
    AudioOutput& operator=(const AudioOutput&) = delete;

    // Opens and starts the default output device. bufferFrames: wished size of a buffer (the system
    // may choose another). On failure, error says why (English, technical) and noDevice() tells whether
    // there was simply no output device.
    bool open(std::string& error, unsigned bufferFrames = 256);
    // The same with a choice. A device that is not there any more, or an exclusive mode the system refuses,
    // falls back to the default device or the shared mode: notes says so (English), empty when all was granted.
    bool open(std::string& error, const Choice& choice, std::string& notes);
    void close();
    bool isOpen() const;
    bool noDevice() const { return m_noDevice; }

    unsigned sampleRate() const { return m_rate; }
    double latencyMs() const;              // what the system really uses: period x periods
    unsigned periodFrames() const;         // the frames of a period the system granted
    unsigned periods() const;
    bool exclusive() const { return m_exclusive; }
    const std::string& deviceName() const { return m_device; }
    std::string apiName() const { return m_api; }

    // What the audio thread did, for the diagnostic: buffers rendered, longest time spent rendering one
    // (ms), and the longest gap between two (ms). The gap should stay close to a period.
    struct Stats {
        unsigned long long buffers = 0;
        double maxRenderMs = 0;
        double maxGapMs = 0;
        unsigned lastFrames = 0;
        double meanGapMs = 0;   // the time between two buffers, measured on the audio thread (the real period)
    };
    Stats stats() const;
    void resetStats();

    // Audio systems compiled into the application ("WASAPI", "PulseAudio"...), for the self-test.
    static std::vector<std::string> compiledApis();

    struct Device;   // miniaudio's device (opaque here)

private:
    friend struct Callbacks;
    RenderFn m_render;
    ProblemFn m_problem;
    InputFn m_input;
    bool m_inputOpen = false;
    std::string m_inputName;
    std::unique_ptr<Device> m_dev;
    std::unique_ptr<AsioDevice> m_asio;
    unsigned m_rate = 0;
    std::string m_device;
    std::string m_api;
    bool m_noDevice = false;
    std::atomic<bool> m_closing{false};
    // Written by the audio thread only.
    std::atomic<unsigned long long> m_buffers{0};
    std::atomic<double> m_maxRender{0};
    std::atomic<double> m_maxGap{0};
    std::atomic<unsigned> m_lastFrames{0};
    std::atomic<double> m_meanGap{0};
    bool m_exclusive = false;
    long long m_lastStart = 0;            // audio thread only
};

} // namespace rt::audio
