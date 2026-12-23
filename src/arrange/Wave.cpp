// SPDX-License-Identifier: GPL-3.0-or-later
#include "arrange/Wave.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#define ENABLE_SNDFILE_WINDOWS_PROTOTYPES 1
#else
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#endif
#include <sndfile.h>

namespace rt::arrange {

namespace {

SNDFILE* openFile(const std::string& utf8, int mode, SF_INFO* info) {
    const std::filesystem::path p(std::u8string(utf8.begin(), utf8.end()));
#ifdef _WIN32
    return sf_wchar_open(p.c_str(), mode, info);
#else
    return sf_open(p.c_str(), mode, info);
#endif
}

// Another sample rate: windowed sinc (Kaiser), its cut under the lower of the two rates.
std::vector<float> resample(const std::vector<float>& in, int channels, double from) {
    const double step = from / kRate, cut = std::min(1.0, 1 / step) * .96;
    const int half = static_cast<int>(std::ceil(32 / cut));
    const auto bessel = [](double x) { double s = 1, t = 1; for (int k = 1; k < 30; ++k) { t *= (x / (2 * k)) * (x / (2 * k)); s += t; } return s; };
    constexpr int kSteps = 512;
    std::vector<double> table(static_cast<size_t>(half * kSteps + 2));
    for (size_t i = 0; i < table.size(); ++i) {
        const double x = static_cast<double>(i) / kSteps, u = std::min(1.0, x / half), a = 3.14159265358979 * x * cut;
        table[i] = (x == 0 ? cut : cut * std::sin(a) / a) * bessel(8.5 * std::sqrt(1 - u * u)) / bessel(8.5);
    }
    const auto n = static_cast<int64_t>(in.size() / static_cast<size_t>(channels));
    const auto count = static_cast<int64_t>(static_cast<double>(n) / step);
    std::vector<float> out(static_cast<size_t>(count * channels));
    for (int64_t i = 0; i < count; ++i) {
        const double at = static_cast<double>(i) * step;
        const auto mid = static_cast<int64_t>(at);
        double sum[2] = {0, 0};
        for (int64_t k = std::max<int64_t>(0, mid - half + 1); k <= std::min(n - 1, mid + half); ++k) {
            const double d = std::fabs(at - static_cast<double>(k)) * kSteps;
            const auto t = static_cast<size_t>(d);
            if (t + 1 >= table.size()) continue;
            const double w = table[t] + (d - static_cast<double>(t)) * (table[t + 1] - table[t]);
            for (int c = 0; c < channels; ++c) sum[c] += w * in[static_cast<size_t>(k * channels + c)];
        }
        for (int c = 0; c < channels; ++c) out[static_cast<size_t>(i * channels + c)] = static_cast<float>(sum[c]);
    }
    return out;
}

} // namespace

std::shared_ptr<const Wave> Wave::make(const std::vector<float>& x, int channels, const std::string& path) {
    auto w = std::make_shared<Wave>();
    w->path = path;
    w->channels = channels;
    w->frames = static_cast<int64_t>(x.size() / static_cast<size_t>(channels));
    w->data.resize(x.size() * 3);
    w->bytes = w->data.data();
    w->peaks.assign(static_cast<size_t>((w->frames + kPeak - 1) / kPeak), 0.0f);
    for (size_t i = 0; i < x.size(); ++i) {
        const auto v = static_cast<int32_t>(std::lround(std::clamp(x[i], -1.0f, 1.0f) * 8388607.0f));
        w->data[3 * i] = static_cast<uint8_t>(v);
        w->data[3 * i + 1] = static_cast<uint8_t>(v >> 8);
        w->data[3 * i + 2] = static_cast<uint8_t>(v >> 16);
        float& p = w->peaks[i / static_cast<size_t>(channels) / kPeak];
        p = std::max(p, std::fabs(x[i]));
    }
    return w;
}

int64_t Wave::length(const std::string& path) {
    SF_INFO info{};
    SNDFILE* f = openFile(path, SFM_READ, &info);
    if (!f) return 0;
    sf_close(f);
    return info.samplerate > 0 ? static_cast<int64_t>(static_cast<double>(info.frames) * kRate / info.samplerate) : 0;
}

std::shared_ptr<const Wave> Wave::load(const std::string& path, std::string& error) {
    SF_INFO info{};
    SNDFILE* f = openFile(path, SFM_READ, &info);
    if (!f) { error = sf_strerror(nullptr); return nullptr; }
    const auto close = [&] { sf_close(f); };
    if (info.channels < 1 || info.frames < 1 || info.frames > int64_t(kRate) * 3600 * 2) { close(); error = "empty, or longer than two hours"; return nullptr; }
    const int channels = std::min(info.channels, 2);
    std::vector<float> all;
    all.reserve(static_cast<size_t>(info.frames * channels));
    std::vector<float> block(static_cast<size_t>(4096 * info.channels));
    while (const sf_count_t n = sf_readf_float(f, block.data(), 4096))
        for (sf_count_t i = 0; i < n; ++i) for (int c = 0; c < channels; ++c) all.push_back(block[static_cast<size_t>(i * info.channels + c)]);
    close();
    if (all.empty()) { error = "nothing could be read"; return nullptr; }
    if (info.samplerate != kRate) all = resample(all, channels, info.samplerate);
    return make(all, channels, path);
}

namespace {

struct Mapped {                       // a whole file seen as memory
    const uint8_t* p = nullptr;
    size_t size = 0;
#ifdef _WIN32
    HANDLE file = INVALID_HANDLE_VALUE, map = nullptr;
    explicit Mapped(const std::filesystem::path& path) {
        file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        LARGE_INTEGER n{};
        if (file == INVALID_HANDLE_VALUE || !GetFileSizeEx(file, &n) || n.QuadPart < 1) return;
        map = CreateFileMappingW(file, nullptr, PAGE_READONLY, 0, 0, nullptr);
        if (!map) return;
        p = static_cast<const uint8_t*>(MapViewOfFile(map, FILE_MAP_READ, 0, 0, 0));
        size = p ? static_cast<size_t>(n.QuadPart) : 0;
    }
    ~Mapped() {
        if (p) UnmapViewOfFile(p);
        if (map) CloseHandle(map);
        if (file != INVALID_HANDLE_VALUE) CloseHandle(file);
    }
#else
    explicit Mapped(const std::filesystem::path& path) {
        const int f = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
        struct stat s {};
        if (f >= 0 && ::fstat(f, &s) == 0 && s.st_size > 0) {
            void* m = ::mmap(nullptr, static_cast<size_t>(s.st_size), PROT_READ, MAP_PRIVATE, f, 0);
            if (m != MAP_FAILED) { p = static_cast<const uint8_t*>(m); size = static_cast<size_t>(s.st_size); }
        }
        if (f >= 0) ::close(f);
    }
    ~Mapped() { if (p) ::munmap(const_cast<uint8_t*>(p), size); }
#endif
    Mapped(const Mapped&) = delete;
    Mapped& operator=(const Mapped&) = delete;
};

} // namespace

std::shared_ptr<const Wave> openMapped(const std::string& path, std::string& error) {
    const auto m = std::make_shared<const Mapped>(std::filesystem::path(std::u8string(path.begin(), path.end())));
    if (!m->p) { error = "the file cannot be read"; return nullptr; }
    error = "not a WAV of 24 bits at 48 kHz";
    const auto u16 = [&](size_t i) { return static_cast<uint32_t>(m->p[i] | (m->p[i + 1] << 8)); };
    const auto u32 = [&](size_t i) { return u16(i) | (u16(i + 2) << 16); };
    if (m->size < 44 || std::memcmp(m->p, "RIFF", 4) != 0 || std::memcmp(m->p + 8, "WAVE", 4) != 0) return nullptr;
    int channels = 0;
    for (size_t i = 12; i + 8 <= m->size;) {
        const size_t n = u32(i + 4);
        if (std::memcmp(m->p + i, "fmt ", 4) == 0 && n >= 16 && i + 24 <= m->size) {
            const uint32_t kind = u16(i + 8);
            if ((kind != 1 && kind != 0xFFFE) || u32(i + 12) != static_cast<uint32_t>(kRate) || u16(i + 22) != 24) return nullptr;
            channels = static_cast<int>(u16(i + 10));
        }
        if (std::memcmp(m->p + i, "data", 4) == 0) {
            if (channels != 1 && channels != 2) return nullptr;
            const size_t bytes = std::min(n, m->size - i - 8);
            auto w = std::make_shared<Wave>();
            w->path = path;
            w->channels = channels;
            w->frames = static_cast<int64_t>(bytes / static_cast<size_t>(3 * channels));
            if (w->frames < 1) return nullptr;
            w->bytes = m->p + i + 8;
            w->map = m;
            w->peaks.assign(static_cast<size_t>((w->frames + Wave::kPeak - 1) / Wave::kPeak), 0.0f);
            for (int64_t f = 0; f < w->frames; ++f)
                for (int c = 0; c < channels; ++c) { float& p = w->peaks[static_cast<size_t>(f / Wave::kPeak)]; p = std::max(p, std::fabs(w->at(f, c))); }
            error.clear();
            return w;
        }
        i += 8 + n + (n & 1);
    }
    return nullptr;
}

void readAhead(const Wave& w, int64_t from, int64_t frames) {
    if (!w.map) return;
    const int64_t a = std::clamp<int64_t>(from, 0, w.frames), b = std::clamp<int64_t>(from + frames, a, w.frames);
    volatile uint8_t seen = 0;
    for (int64_t i = a * 3 * w.channels; i < b * 3 * w.channels; i += 4096) seen = static_cast<uint8_t>(seen + w.bytes[i]);
}

bool saveStereo(const std::string& path, const std::vector<float>& x, std::string& error, bool floating) {
    std::string end = path.substr(path.find_last_of('.') + 1);
    for (char& c : end) c = static_cast<char>(c >= 'A' && c <= 'Z' ? c + 32 : c);
    SF_INFO info{};
    info.samplerate = kRate;
    info.channels = 2;
    info.format = end == "wav" ? SF_FORMAT_WAV | (floating ? SF_FORMAT_FLOAT : SF_FORMAT_PCM_24)
                : end == "mp3" ? SF_FORMAT_MPEG | SF_FORMAT_MPEG_LAYER_III
                : end == "opus" ? SF_FORMAT_OGG | SF_FORMAT_OPUS : SF_FORMAT_FLAC | SF_FORMAT_PCM_24;
    if (!sf_format_check(&info)) { error = "This format is not available in this build of libsndfile"; return false; }
    SNDFILE* f = openFile(path, SFM_WRITE, &info);
    if (!f) { error = sf_strerror(nullptr); return false; }
    if (!floating) sf_command(f, SFC_SET_CLIPPING, nullptr, SF_TRUE);
    double level = end == "opus" ? .5 : 0;   // about 260 kbit/s; MP3: 320
    if (end == "mp3") { int mode = SF_BITRATE_MODE_CONSTANT; sf_command(f, SFC_SET_BITRATE_MODE, &mode, sizeof mode); }
    if (end == "mp3" || end == "opus") sf_command(f, SFC_SET_COMPRESSION_LEVEL, &level, sizeof level);
    sf_set_string(f, SF_STR_SOFTWARE, "SectorRig");
    const auto frames = static_cast<sf_count_t>(x.size() / 2);
    bool ok = true;
    for (sf_count_t at = 0; ok && at < frames; at += 16384) {   // in blocks: the Opus encoder's stack is small
        const sf_count_t n = std::min<sf_count_t>(16384, frames - at);
        ok = sf_writef_float(f, x.data() + 2 * at, n) == n;
    }
    if (!ok) error = sf_strerror(f);
    sf_close(f);
    return ok;
}

} // namespace rt::arrange
