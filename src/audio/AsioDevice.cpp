// SPDX-License-Identifier: GPL-3.0-or-later
// The host side of ASIO, written against the interface of Steinberg's ASIO SDK 2.3.4 (third_party/asio, used under
// the GPL version 3). ASIO is a trademark and software of Steinberg Media Technologies GmbH.
#include "audio/AsioDevice.h"

#ifdef _WIN32

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <objbase.h>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <cwchar>

#include "asiosys.h"
#include "asio.h"
#include "iasiodrv.h"

#include "audio/AsioSamples.h"

namespace rt::audio {

bool AsioDevice::s_active = false;

namespace {

std::string utf8(const wchar_t* w) {
    const int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
    std::string s(static_cast<size_t>(std::max(1, n)), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w, -1, s.data(), n, nullptr, nullptr);
    s.resize(std::strlen(s.c_str()));
    return s;
}
std::wstring wide(const std::string& s) {
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
    std::wstring w(static_cast<size_t>(std::max(1, n)), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, w.data(), n);
    w.resize(std::wcslen(w.c_str()));
    return w;
}
std::string ansi(const char* s) {   // what drivers write
    wchar_t w[256]{};
    MultiByteToWideChar(CP_ACP, 0, s, -1, w, 255);
    return utf8(w);
}
std::string value(HKEY key, const wchar_t* name) {
    wchar_t text[256]{};
    DWORD size = sizeof text - sizeof(wchar_t), type = 0;
    return RegQueryValueExW(key, name, nullptr, &type, reinterpret_cast<BYTE*>(text), &size) == ERROR_SUCCESS && type == REG_SZ ? utf8(text) : std::string();
}

} // namespace

struct AsioDevice::Impl {
    DataFn data;
    ResetFn reset;
    IASIO* driver = nullptr;
    bool com = false, made = false, running = false, post = false;
    std::string name;
    std::vector<std::string> inputs;
    ASIOBufferInfo buffers[4]{};
    long formats[4]{};
    int ins = 0, outs = 0;
    long frames = 0, latencyIn = 0, latencyOut = 0;
    std::vector<float> in, out;
    ASIOCallbacks calls{};
    std::atomic<bool> closing{false}, asked{false};
    static std::atomic<Impl*> s_live;   // the callbacks of ASIO know nothing of who asked for them
    static std::atomic<int> s_inside;   // calls under way

    void askReset(const char* why) {
        if (!closing.load() && !asked.exchange(true) && reset) reset(why);
    }
    void turn(long index) {
        if (closing.load(std::memory_order_acquire)) return;
        const auto n = static_cast<int>(frames);
        if (ins) {
            asio::read(formats[0], buffers[0].buffers[index], in.data(), n);
            asio::read(formats[ins - 1], buffers[ins - 1].buffers[index], in.data() + 1, n);   // a single input comes on both
        }
        data(ins ? in.data() : nullptr, out.data(), static_cast<unsigned>(n));
        if (outs == 1) for (int i = 0; i < n; ++i) out[static_cast<size_t>(2 * i)] = .5f * (out[static_cast<size_t>(2 * i)] + out[static_cast<size_t>(2 * i + 1)]);
        for (int c = 0; c < outs; ++c) asio::write(formats[ins + c], out.data() + c, buffers[ins + c].buffers[index], n);
        if (post) driver->outputReady();
    }

    struct Guard {
        Impl* live;
        Guard() { s_inside.fetch_add(1); live = s_live.load(); }
        ~Guard() { s_inside.fetch_sub(1); }
    };
    static void onSwitch(long index, ASIOBool) { const Guard g; if (g.live) g.live->turn(index); }
    static ASIOTime* onSwitchTime(ASIOTime* t, long index, ASIOBool) { const Guard g; if (g.live) g.live->turn(index); return t; }
    static void onRate(ASIOSampleRate rate) {
        const Guard g;
        if (g.live && rate > 0 && (rate < 47990 || rate > 48010)) g.live->askReset("The sample rate of the ASIO driver changed");
    }
    static long onMessage(long selector, long what, void*, double*) {
        const Guard g;
        switch (selector) {
        case kAsioSelectorSupported:
            return what == kAsioResetRequest || what == kAsioEngineVersion || what == kAsioResyncRequest || what == kAsioLatenciesChanged || what == kAsioSupportsTimeInfo || what == kAsioBufferSizeChange;
        case kAsioEngineVersion: return 2;
        case kAsioResetRequest: if (g.live) g.live->askReset("The ASIO driver asks to start again"); return 1;
        case kAsioBufferSizeChange: if (g.live) g.live->askReset("The buffer of the ASIO driver changed"); return 1;
        case kAsioResyncRequest: return 1;
        case kAsioLatenciesChanged: if (g.live) g.live->driver->getLatencies(&g.live->latencyIn, &g.live->latencyOut); return 1;
        case kAsioSupportsTimeInfo: return 1;
        default: return 0;
        }
    }
    std::string why(const char* what, ASIOError e) const {
        char text[256]{};
        if (driver) driver->getErrorMessage(text);
        text[255] = 0;
        const std::string said = ansi(text);
        return std::string(what) + " (" + (said.empty() ? "ASIO error " + std::to_string(e) : said) + ")";
    }
};
std::atomic<AsioDevice::Impl*> AsioDevice::Impl::s_live{nullptr};
std::atomic<int> AsioDevice::Impl::s_inside{0};

bool AsioDevice::available() { return true; }

std::vector<AsioDevice::Driver> AsioDevice::drivers() {
    std::vector<Driver> out;
    HKEY list = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\ASIO", 0, KEY_READ, &list) != ERROR_SUCCESS) return out;
    for (DWORD i = 0;; ++i) {
        wchar_t key[256];
        DWORD size = 256;
        if (RegEnumKeyExW(list, i, key, &size, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) break;
        HKEY one = nullptr;
        if (RegOpenKeyExW(list, key, 0, KEY_READ, &one) != ERROR_SUCCESS) continue;
        Driver d;
        d.id = value(one, L"CLSID");
        d.name = value(one, L"Description");
        if (d.name.empty()) d.name = utf8(key);
        RegCloseKey(one);
        CLSID c;
        if (SUCCEEDED(CLSIDFromString(wide(d.id).c_str(), &c))) out.push_back(d);
    }
    RegCloseKey(list);
    return out;
}

AsioDevice::AsioDevice(DataFn data, ResetFn reset) : m(std::make_unique<Impl>()) {
    m->data = std::move(data);
    m->reset = std::move(reset);
}
AsioDevice::~AsioDevice() { close(); }

bool AsioDevice::open(const std::string& id, unsigned wished, int firstInput, std::string& error) {
    close();
    if (s_active) { error = "Another ASIO driver is open"; return false; }
    const auto fail = [&](const std::string& why) { error = why; close(); return false; };
    CLSID c;
    if (FAILED(CLSIDFromString(wide(id).c_str(), &c))) return fail("Not an ASIO driver");
    m->com = SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED));
    void* made = nullptr;
    // ASIO drivers give their own class as the name of the interface.
    const HRESULT h = CoCreateInstance(c, nullptr, CLSCTX_INPROC_SERVER, c, &made);
    if (FAILED(h) || !made) return fail("The ASIO driver cannot be loaded (its card may be unplugged)");
    m->driver = static_cast<IASIO*>(made);
    if (m->driver->init(GetDesktopWindow()) != ASIOTrue) return fail(m->why("The ASIO driver does not start", 0));
    for (const Driver& d : drivers()) if (d.id == id) m->name = d.name;
    if (m->name.empty()) { char n[128]{}; m->driver->getDriverName(n); n[127] = 0; m->name = ansi(n); }
    long ins = 0, outs = 0;
    if (const ASIOError e = m->driver->getChannels(&ins, &outs); e != ASE_OK) return fail(m->why("No channel", e));
    if (outs < 1) return fail("This ASIO driver has no output");
    // 48 kHz: the rate of the amplifiers, their captures and the arrangement.
    ASIOSampleRate rate = 0;
    m->driver->getSampleRate(&rate);
    if (rate < 47990 || rate > 48010) {
        const ASIOError e = m->driver->setSampleRate(48000);
        m->driver->getSampleRate(&rate);
        if (e != ASE_OK || rate < 47990 || rate > 48010) return fail(m->why("The ASIO driver refuses 48 kHz", e));
    }
    long least = 0, most = 0, preferred = 0, step = 0;
    if (const ASIOError e = m->driver->getBufferSize(&least, &most, &preferred, &step); e != ASE_OK) return fail(m->why("No buffer size", e));
    for (long i = 0; i < ins; ++i) {
        ASIOChannelInfo info{};
        info.channel = i;
        info.isInput = ASIOTrue;
        m->inputs.push_back(m->driver->getChannelInfo(&info) == ASE_OK ? ansi(info.name) : std::string());
    }
    if (firstInput >= ins) firstInput = 0;
    m->ins = firstInput < 0 ? 0 : static_cast<int>(std::min(2L, ins - firstInput));
    m->outs = static_cast<int>(std::min(2L, outs));
    m->calls.bufferSwitch = &Impl::onSwitch;
    m->calls.sampleRateDidChange = &Impl::onRate;
    m->calls.asioMessage = &Impl::onMessage;
    m->calls.bufferSwitchTimeInfo = &Impl::onSwitchTime;
    m->closing.store(true);   // no sound before everything is ready; questions are answered
    m->asked.store(false);
    s_active = true;
    Impl::s_live.store(m.get());
    ASIOError e = ASE_OK;
    for (const long size : {asio::bufferSize(static_cast<long>(wished), least, most, preferred, step), preferred}) {
        for (int i = 0; i < m->ins + m->outs; ++i) {
            m->buffers[i] = {};
            m->buffers[i].isInput = static_cast<ASIOBool>(i < m->ins ? ASIOTrue : ASIOFalse);
            m->buffers[i].channelNum = i < m->ins ? firstInput + i : i - m->ins;
        }
        m->frames = size;
        e = size > 0 && size <= 8192 ? m->driver->createBuffers(m->buffers, m->ins + m->outs, size, &m->calls) : ASE_InvalidMode;
        if (e == ASE_OK) break;
    }
    if (e != ASE_OK) return fail(m->why("The ASIO driver gives no buffers", e));
    m->made = true;
    for (int i = 0; i < m->ins + m->outs; ++i) {
        ASIOChannelInfo info{};
        info.channel = m->buffers[i].channelNum;
        info.isInput = i < m->ins ? ASIOTrue : ASIOFalse;
        if ((e = m->driver->getChannelInfo(&info)) != ASE_OK) return fail(m->why("No channel", e));
        if (!asio::bytesOf(info.type)) return fail("This ASIO driver uses a format of samples that is not known (" + std::to_string(info.type) + ")");
        m->formats[i] = info.type;
        for (void* b : m->buffers[i].buffers) if (b) std::memset(b, 0, static_cast<size_t>(asio::bytesOf(info.type)) * static_cast<size_t>(m->frames));
    }
    m->driver->getLatencies(&m->latencyIn, &m->latencyOut);
    m->in.assign(static_cast<size_t>(2 * m->frames), 0.0f);
    m->out.assign(static_cast<size_t>(2 * m->frames), 0.0f);
    m->post = m->driver->outputReady() == ASE_OK;
    m->closing.store(false, std::memory_order_release);
    if ((e = m->driver->start()) != ASE_OK) return fail(m->why("The ASIO driver does not start", e));
    m->running = true;
    return true;
}

void AsioDevice::close() {
    m->closing.store(true);
    if (m->running) m->driver->stop();
    if (Impl::s_live.load() == m.get()) {
        Impl::s_live.store(nullptr);
        while (Impl::s_inside.load() > 0) Sleep(1);   // a last buffer under way
        s_active = false;
    }
    if (m->made) m->driver->disposeBuffers();
    if (m->driver) m->driver->Release();
    if (m->com) CoUninitialize();
    m->driver = nullptr;
    m->running = m->made = m->com = m->post = false;
    m->ins = m->outs = 0;
    m->frames = m->latencyIn = m->latencyOut = 0;
    m->inputs.clear();
    m->name.clear();
}

bool AsioDevice::controlPanel() {
    Impl* live = Impl::s_live.load();
    return live && live->driver && live->driver->controlPanel() == ASE_OK;
}
bool AsioDevice::inputOpen() const { return m->ins > 0; }
const std::string& AsioDevice::name() const { return m->name; }
const std::vector<std::string>& AsioDevice::inputs() const { return m->inputs; }
unsigned AsioDevice::frames() const { return static_cast<unsigned>(m->frames); }
double AsioDevice::latencyMs() const {
    const long both = m->ins ? (m->latencyIn + m->latencyOut + 1) / 2 : m->latencyOut;
    return std::max(both, m->frames) / 48.0;
}

} // namespace rt::audio

#else

namespace rt::audio {
struct AsioDevice::Impl { std::string name; std::vector<std::string> inputs; };
bool AsioDevice::s_active = false;
bool AsioDevice::available() { return false; }
std::vector<AsioDevice::Driver> AsioDevice::drivers() { return {}; }
bool AsioDevice::controlPanel() { return false; }
AsioDevice::AsioDevice(DataFn, ResetFn) : m(std::make_unique<Impl>()) {}
AsioDevice::~AsioDevice() = default;
bool AsioDevice::open(const std::string&, unsigned, int, std::string& error) { error = "ASIO exists on Windows only"; return false; }
void AsioDevice::close() {}
bool AsioDevice::inputOpen() const { return false; }
const std::string& AsioDevice::name() const { return m->name; }
const std::vector<std::string>& AsioDevice::inputs() const { return m->inputs; }
unsigned AsioDevice::frames() const { return 0; }
double AsioDevice::latencyMs() const { return 0; }
} // namespace rt::audio

#endif
