// SPDX-License-Identifier: GPL-3.0-or-later
// ASIO without any card. Everywhere: the formats of samples, the sizes of buffers. On Windows: a driver made here,
// loaded as a real one through its class, played and recorded through AudioOutput; a driver that asks to start again,
// refuses, or gives a size of its own.
#include <chrono>
#include <cmath>
#include <cstdio>
#include <thread>
#include <vector>

#include "audio/AsioSamples.h"
#include "audio/AudioOutput.h"

using namespace rt::audio;
static int failures = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAILED line %d: %s\n", __LINE__, #c); ++failures; } } while (0)

static void samples() {
    for (const long f : {16L, 17L, 18L, 19L, 20L, 24L, 25L, 26L, 27L}) {
        const int bytes = asio::bytesOf(f);
        CHECK(bytes > 0);
        std::vector<float> x, y(16, 9.0f);
        for (int i = 0; i < 8; ++i) { x.push_back(static_cast<float>(i - 4) / 4.01f); x.push_back(7); }
        std::vector<unsigned char> raw(static_cast<size_t>(8 * bytes + 4), 0xAB);
        asio::write(f, x.data(), raw.data(), 8);
        CHECK(raw[static_cast<size_t>(8 * bytes)] == 0xAB);
        asio::read(f, raw.data(), y.data(), 8);
        double worst = 0;
        for (size_t i = 0; i < 16; i += 2) { worst = std::max<double>(worst, std::fabs(x[i] - y[i])); CHECK(y[i + 1] == 9); }
        CHECK(worst < 2.5e-5);
        const float over[4] = {3, 0, -3, 0};
        float back[4]{};
        asio::write(f, over, raw.data(), 2);
        asio::read(f, raw.data(), back, 2);
        CHECK(back[0] > .99f && back[2] < -.99f);   // too loud: held, never turned over
    }
    CHECK(asio::bytesOf(0) == 0 && asio::bytesOf(40) == 0);
    CHECK(asio::bufferSize(0, 64, 2048, 512, -1) == 512);
    CHECK(asio::bufferSize(200, 64, 2048, 512, -1) == 256 && asio::bufferSize(16, 64, 2048, 512, -1) == 64 && asio::bufferSize(9000, 64, 2048, 512, -1) == 2048);
    CHECK(asio::bufferSize(100, 48, 480, 240, 48) == 144 && asio::bufferSize(128, 192, 192, 192, 0) == 192 && asio::bufferSize(128, 64, 1024, 256, 0) == 256);
}

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <objbase.h>
#include <atomic>
#include <cstring>
#include "asiosys.h"
#include "asio.h"
#include "iasiodrv.h"

static const CLSID kFake = {0x5ec70a51, 0x0a51, 0x4f1b, {0x9a, 0x51, 0x05, 0xec, 0x70, 0x88, 0x16, 0x01}};
static const char* const kFakeText = "{5EC70A51-0A51-4F1B-9A51-05EC70881601}";
enum Mode { Good, NoStart, NoRate, FixedSize };
static Mode g_mode = Good;
static long g_type = ASIOSTInt32LSB, g_ins = 4, g_firstIn = -1, g_size = 0;
static std::atomic<int> g_alive{0}, g_made{0};
static std::atomic<float> g_peakOut{0};
static ASIOCallbacks* g_calls = nullptr;

class Fake : public IASIO {
public:
    Fake() { ++g_alive; }
    virtual ~Fake() { --g_alive; }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** p) override {
        *p = id == kFake || id == IID_IUnknown ? this : nullptr;
        if (!*p) return E_NOINTERFACE;
        AddRef();
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++m_refs; }
    ULONG STDMETHODCALLTYPE Release() override { const ULONG n = --m_refs; if (!n) delete this; return n; }
    ASIOBool init(void*) override { return g_mode == NoStart ? ASIOFalse : ASIOTrue; }
    void getDriverName(char* n) override { std::strcpy(n, "Fake"); }
    long getDriverVersion() override { return 1; }
    void getErrorMessage(char* s) override { std::strcpy(s, "card unplugged"); }
    ASIOError start() override {
        m_on = true;
        m_thread = std::thread([this] {
            long half = 0;
            double phase = 0;
            while (m_on) {
                std::vector<float> x(static_cast<size_t>(2 * m_size));
                for (long c = 0; c < m_count; ++c) if (m_info[c].isInput) {   // input n: a sine of 0.1 x (n + 1)
                    for (long i = 0; i < m_size; ++i) x[static_cast<size_t>(2 * i)] = .1f * static_cast<float>(m_info[c].channelNum + 1) * static_cast<float>(std::sin(phase + i * .05));
                    asio::write(m_type, x.data(), m_buf[c][half].data(), static_cast<int>(m_size));
                }
                phase += static_cast<double>(m_size) * .05;
                m_calls->bufferSwitch(half, ASIOTrue);
                for (long c = 0; c < m_count; ++c) if (!m_info[c].isInput) {
                    asio::read(m_type, m_buf[c][half].data(), x.data(), static_cast<int>(m_size));
                    for (long i = 0; i < m_size; ++i) if (std::fabs(x[static_cast<size_t>(2 * i)]) > g_peakOut) g_peakOut = std::fabs(x[static_cast<size_t>(2 * i)]);
                }
                half = 1 - half;
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
            }
        });
        return ASE_OK;
    }
    ASIOError stop() override { m_on = false; if (m_thread.joinable()) m_thread.join(); return ASE_OK; }
    ASIOError getChannels(long* i, long* o) override { *i = g_ins; *o = 2; return ASE_OK; }
    ASIOError getLatencies(long* i, long* o) override { *i = 200; *o = 280; return ASE_OK; }
    ASIOError getBufferSize(long* a, long* b, long* p, long* g) override {
        if (g_mode == FixedSize) { *a = *b = *p = 192; *g = 0; } else { *a = 32; *b = 2048; *p = 256; *g = -1; }
        return ASE_OK;
    }
    ASIOError canSampleRate(ASIOSampleRate r) override { return r == 44100 || g_mode != NoRate ? ASE_OK : ASE_NoClock; }
    ASIOError getSampleRate(ASIOSampleRate* r) override { *r = m_rate; return ASE_OK; }
    ASIOError setSampleRate(ASIOSampleRate r) override { if (g_mode == NoRate) return ASE_NoClock; m_rate = r; return ASE_OK; }
    ASIOError getClockSources(ASIOClockSource*, long* n) override { *n = 0; return ASE_OK; }
    ASIOError setClockSource(long) override { return ASE_OK; }
    ASIOError getSamplePosition(ASIOSamples*, ASIOTimeStamp*) override { return ASE_NotPresent; }
    ASIOError getChannelInfo(ASIOChannelInfo* i) override { i->type = m_type; i->isActive = ASIOFalse; i->channelGroup = 0; std::strcpy(i->name, i->isInput ? "Mic" : "Out"); return ASE_OK; }
    ASIOError createBuffers(ASIOBufferInfo* infos, long n, long size, ASIOCallbacks* c) override {
        m_calls = g_calls = c;
        m_count = n;
        m_size = g_size = size;
        for (long k = 0; k < n; ++k) {
            m_info[k] = infos[k];
            if (infos[k].isInput && g_firstIn < 0) g_firstIn = infos[k].channelNum;
            for (int h = 0; h < 2; ++h) { m_buf[k][h].assign(static_cast<size_t>(size * 8), 0); infos[k].buffers[h] = m_buf[k][h].data(); }
        }
        ++g_made;
        return ASE_OK;
    }
    ASIOError disposeBuffers() override { --g_made; return ASE_OK; }
    ASIOError controlPanel() override { return ASE_OK; }
    ASIOError future(long, void*) override { return ASE_InvalidParameter; }
    ASIOError outputReady() override { return ASE_OK; }

private:
    std::atomic<ULONG> m_refs{0};
    std::atomic<bool> m_on{false};
    std::thread m_thread;
    double m_rate = 44100;
    const long m_type = g_type;           // the test chooses the next one while this one still plays
    long m_count = 0, m_size = 0;
    ASIOBufferInfo m_info[4]{};
    std::vector<unsigned char> m_buf[4][2];
    ASIOCallbacks* m_calls = nullptr;
};
class Factory : public IClassFactory {
public:
    // Windows also asks a factory whether it is agile, how it is marshalled...: "no", or it would call what is not there.
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** p) override {
        *p = id == IID_IClassFactory || id == IID_IUnknown ? this : nullptr;
        return *p ? S_OK : E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return 2; }
    ULONG STDMETHODCALLTYPE Release() override { return 1; }
    HRESULT STDMETHODCALLTYPE CreateInstance(IUnknown*, REFIID id, void** p) override {
        auto* f = new Fake;
        f->AddRef();
        const HRESULT h = f->QueryInterface(id, p);
        f->Release();
        return h;
    }
    HRESULT STDMETHODCALLTYPE LockServer(BOOL) override { return S_OK; }
};

static void driver() {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    static Factory factory;
    DWORD token = 0;
    CHECK(SUCCEEDED(CoRegisterClassObject(kFake, &factory, CLSCTX_INPROC_SERVER, REGCLS_MULTIPLEUSE, &token)));
    // In the registry when that is allowed, as an installer does.
    HKEY key = nullptr;
    const bool listed = RegCreateKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\ASIO\\SectorRig test", 0, nullptr, 0, KEY_WRITE, nullptr, &key, nullptr) == ERROR_SUCCESS;
    if (listed) {
        const wchar_t id[] = L"{5EC70A51-0A51-4F1B-9A51-05EC70881601}", name[] = L"SectorRig test \u00e9";
        RegSetValueExW(key, L"CLSID", 0, REG_SZ, reinterpret_cast<const BYTE*>(id), sizeof id);
        RegSetValueExW(key, L"Description", 0, REG_SZ, reinterpret_cast<const BYTE*>(name), sizeof name);
        RegCloseKey(key);
        bool seen = false;
        for (const auto& d : AudioOutput::devices()) seen = seen || (d.id == std::string("asio:") + kFakeText && d.name == "ASIO: SectorRig test \xc3\xa9");
        CHECK(seen);
    } else std::printf("no right to write the registry: the list is not checked\n");

    std::atomic<int> problems{0};
    std::atomic<float> left{0}, right{0};
    std::atomic<unsigned> frames{0};
    AudioOutput out([&](float* o, unsigned n) { frames = n; for (unsigned i = 0; i < 2 * n; ++i) o[i] = .5f; }, [&](const std::string&) { ++problems; });
    out.setInput([&](const float* in, unsigned n) {
        for (unsigned i = 0; i < n; ++i) { if (std::fabs(in[2 * i]) > left) left = std::fabs(in[2 * i]); if (std::fabs(in[2 * i + 1]) > right) right = std::fabs(in[2 * i + 1]); }
    });
    AudioOutput::Choice c;
    c.deviceId = std::string("asio:") + kFakeText;
    c.input = true;
    std::string error, notes;
    // Until a dozen buffers have gone by, however slow the clock of the machine is (a pause of 2 ms lasts 16 on Windows).
    const auto wait = [&out] {
        for (int i = 0; i < 1000 && out.stats().buffers <= 12; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(5));
    };
    for (const long type : {long(ASIOSTInt16LSB), long(ASIOSTInt24LSB), long(ASIOSTInt32LSB), long(ASIOSTFloat32LSB), long(ASIOSTInt32LSB24)}) {
        g_type = type;
        out.close();   // or the one before would still be heard
        left = right = 0;
        g_peakOut = 0;
        c.bufferFrames = 128;
        std::printf("format %ld\n", type);
        CHECK(out.open(error, c, notes) && notes.empty());
        CHECK(out.asio() && out.apiName() == "ASIO" && out.sampleRate() == 48000 && out.inputOpen());
        wait();
        CHECK(frames == 128 && out.periodFrames() == 128 && out.stats().buffers > 10);
        CHECK(std::fabs(left - .1f) < .002 && std::fabs(right - .2f) < .002 && std::fabs(g_peakOut - .5f) < .002);
        CHECK(std::fabs(out.latencyMs() - 5) < .01);
    }
    CHECK(out.asioInputs().size() == 2 && out.asioInputs()[1].id == "asio:2" && out.asioInputs()[1].name == "3 + 4: Mic, Mic");
    std::printf("pairs of inputs\n");
    c.inputId = "asio:2";                       // the second pair
    out.close();   // or the one before would still be heard
    left = right = 0;
    CHECK(out.open(error, c, notes));
    wait();
    CHECK(std::fabs(left - .3f) < .002 && std::fabs(right - .4f) < .002);
    g_ins = 1;                                  // one input: heard on both sides, and no second pair any more
    out.close();   // or the one before would still be heard
    left = right = 0;
    CHECK(out.open(error, c, notes));
    wait();
    CHECK(std::fabs(left - .1f) < .002 && std::fabs(right - .1f) < .002);
    c.input = false;
    CHECK(out.open(error, c, notes) && !out.inputOpen());
    g_mode = FixedSize;
    CHECK(out.open(error, c, notes) && out.periodFrames() == 192);
    CHECK(AsioDevice::active() && AsioDevice::controlPanel());
    std::printf("asks to start again\n");
    // Its settings were changed: it asks to start again, once.
    CHECK(problems == 0 && g_calls->asioMessage(kAsioSelectorSupported, kAsioResetRequest, nullptr, nullptr) == 1);
    g_calls->asioMessage(kAsioResetRequest, 0, nullptr, nullptr);
    g_calls->asioMessage(kAsioResetRequest, 0, nullptr, nullptr);
    CHECK(problems == 1);
    out.close();
    CHECK(!out.isOpen() && !AsioDevice::active() && g_alive == 0 && g_made == 0);
    std::printf("closed\n");
    // Refusals: the reason is told, nothing stays behind, and the system's output is tried (there may be none here).
    for (const auto& [mode, word] : {std::pair{NoStart, "card unplugged"}, {NoRate, "48 kHz"}}) {
        g_mode = mode;
        out.open(error, c, notes);
        std::printf("refused: %s\n", notes.c_str());
        CHECK(!out.asio() && notes.find(word) != std::string::npos && g_alive == 0 && g_made == 0);
        out.close();
    }
    c.deviceId = "asio:{00000000-1111-2222-3333-444444444444}";
    out.open(error, c, notes);
    CHECK(!out.asio() && notes.find("cannot be loaded") != std::string::npos);
    out.close();
    std::printf("unknown driver: refused\n");
    if (listed) RegDeleteKeyW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\ASIO\\SectorRig test");
    CoRevokeClassObject(token);
    CoUninitialize();
}
#else
static void driver() { CHECK(AsioDevice::drivers().empty() && !AsioDevice::available()); }
#endif

int main() {
    std::setvbuf(stdout, nullptr, _IONBF, 0);   // what was done is known even after a crash
    samples();
    std::printf("samples: done\n");
    driver();
    std::printf(failures ? "%d FAILED\n" : "all good\n", failures);
    return failures ? 1 : 0;
}
