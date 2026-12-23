// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace rt::audio {

// A sound card through its ASIO driver (Windows): the shortest delay, the inputs and the outputs on one clock.
// Everything but the callbacks is called on one thread, the interface's (many drivers want a window's thread).
// Elsewhere than on Windows: no driver, open() says so.
class AsioDevice {
public:
    struct Driver { std::string id, name; };          // id: the class of the driver, "{...}"
    static bool available();                          // compiled in
    static std::vector<Driver> drivers();             // those installed, in the registry
    static bool active() { return s_active; }         // one at a time in the program
    static bool controlPanel();                       // of the one that is open: its own window

    // Both interleaved stereo; in is null without an input. On the driver's thread.
    using DataFn = std::function<void(const float* in, float* out, unsigned frames)>;
    // The driver asks to be opened again (its settings changed, another rate). Any thread.
    using ResetFn = std::function<void(const std::string& why)>;

    AsioDevice(DataFn data, ResetFn reset);
    ~AsioDevice();
    AsioDevice(const AsioDevice&) = delete;
    AsioDevice& operator=(const AsioDevice&) = delete;

    // At 48 kHz. firstInput: the pair of inputs begins there (0: inputs 1 and 2), -1: no input.
    bool open(const std::string& id, unsigned bufferFrames, int firstInput, std::string& error);
    void close();
    bool inputOpen() const;
    const std::string& name() const;
    const std::vector<std::string>& inputs() const;   // names of the inputs of the card
    unsigned frames() const;
    double latencyMs() const;                         // from the input to the output, as the driver tells it, halved

private:
    struct Impl;
    std::unique_ptr<Impl> m;
    static bool s_active;
};

} // namespace rt::audio
