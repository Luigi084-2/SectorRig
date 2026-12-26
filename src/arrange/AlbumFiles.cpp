// SPDX-License-Identifier: GPL-3.0-or-later
#include "arrange/AlbumFiles.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <memory>
#include <system_error>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#define ENABLE_SNDFILE_WINDOWS_PROTOTYPES 1
#endif
#include <sndfile.h>

#include "arrange/Album.h"
#include "arrange/Loudness.h"

namespace rt::arrange {

namespace {
std::filesystem::path pathOf(const std::string& utf8) { return std::filesystem::path(std::u8string(utf8.begin(), utf8.end())); }
}

// ---------------------------------------------------------------- 44.1 kHz

ToCdRate::ToCdRate() : m_table(static_cast<size_t>(kUp * 2 * kHalf)), m_x(static_cast<size_t>(2 * kHalf * 2), 0.0f), m_base(-2 * kHalf) {
    // For each of the 147 places between two frames, its own filter (windowed sinc, down 100 dB from 22.05 kHz).
    const auto bessel = [](double x) { double s = 1, t = 1; for (int k = 1; k < 40; ++k) { t *= (x / (2 * k)) * (x / (2 * k)); s += t; } return s; };
    const double cut = 20900.0 / 24000, pi = 3.14159265358979323846;
    for (int p = 0; p < kUp; ++p) {
        double sum = 0;
        std::vector<double> h(2 * kHalf);
        for (int k = 0; k < 2 * kHalf; ++k) {
            const double d = k - (kHalf - 1) - static_cast<double>(p) / kUp, w = 1 - (d / kHalf) * (d / kHalf);
            h[static_cast<size_t>(k)] = (std::fabs(d) < 1e-12 ? cut : std::sin(pi * cut * d) / (pi * d)) * (w > 0 ? bessel(10 * std::sqrt(w)) / bessel(10) : 0);
            sum += h[static_cast<size_t>(k)];
        }
        for (int k = 0; k < 2 * kHalf; ++k) m_table[static_cast<size_t>(p * 2 * kHalf + k)] = static_cast<float>(h[static_cast<size_t>(k)] / sum);
    }
}

void ToCdRate::make(std::vector<float>& out) {
    const int64_t have = m_base + static_cast<int64_t>(m_x.size() / 2);
    for (;; ++m_out) {
        const int64_t mid = m_out * kDown / kUp, phase = m_out * kDown % kUp, first = mid - (kHalf - 1);
        if (first + 2 * kHalf > have) break;
        const float *h = &m_table[static_cast<size_t>(phase * 2 * kHalf)], *x = &m_x[static_cast<size_t>(2 * (first - m_base))];
        float l = 0, r = 0;
        for (int k = 0; k < 2 * kHalf; ++k) { l += h[k] * x[2 * k]; r += h[k] * x[2 * k + 1]; }
        out.push_back(l);
        out.push_back(r);
    }
    const int64_t keep = m_out * kDown / kUp - kHalf;             // what the next ones still need
    if (keep > m_base + 8192) {
        m_x.erase(m_x.begin(), m_x.begin() + static_cast<std::ptrdiff_t>(2 * (keep - m_base)));
        m_base = keep;
    }
}
void ToCdRate::push(const float* x, int frames, std::vector<float>& out) {
    m_x.insert(m_x.end(), x, x + 2 * frames);
    m_in += frames;
    make(out);
}
void ToCdRate::finish(std::vector<float>& out) {
    const int64_t wanted = (m_in * kUp + kDown - 1) / kDown, before = m_out;
    const size_t was = out.size();
    m_x.insert(m_x.end(), static_cast<size_t>(4 * kHalf), 0.0f);
    make(out);
    out.resize(was + static_cast<size_t>(2 * std::max<int64_t>(0, wanted - before)), 0.0f);
}

// ---------------------------------------------------------------- files

const char* ending(FileKind k) { return k == FileKind::Mp3 ? "mp3" : k == FileKind::Flac24 || k == FileKind::Flac16 ? "flac" : "wav"; }

SoundWriter::SoundWriter() = default;
SoundWriter::~SoundWriter() { if (m_file) sf_close(static_cast<SNDFILE*>(m_file)); }

bool SoundWriter::open(const std::string& path, FileKind kind, int rate, std::string& error) {
    SF_INFO info{};
    info.samplerate = rate;
    info.channels = 2;
    m_kind = kind;
    m_frames = 0;
    info.format = kind == FileKind::Wav24 ? SF_FORMAT_WAV | SF_FORMAT_PCM_24 : kind == FileKind::Wav16 ? SF_FORMAT_WAV | SF_FORMAT_PCM_16
                : kind == FileKind::Flac24 ? SF_FORMAT_FLAC | SF_FORMAT_PCM_24 : kind == FileKind::Flac16 ? SF_FORMAT_FLAC | SF_FORMAT_PCM_16
                                           : SF_FORMAT_MPEG | SF_FORMAT_MPEG_LAYER_III;
    if (!sf_format_check(&info)) { error = "This format is not available in this build of libsndfile"; return false; }
#ifdef _WIN32
    SNDFILE* f = sf_wchar_open(pathOf(path).c_str(), SFM_WRITE, &info);
#else
    SNDFILE* f = sf_open(pathOf(path).c_str(), SFM_WRITE, &info);
#endif
    if (!f) { error = sf_strerror(nullptr); return false; }
    m_file = f;
    sf_command(f, SFC_SET_CLIPPING, nullptr, SF_TRUE);
    if (kind == FileKind::Mp3) {
        int mode = SF_BITRATE_MODE_CONSTANT;
        double level = 0;                                          // 320 kbit/s
        sf_command(f, SFC_SET_BITRATE_MODE, &mode, sizeof mode);
        sf_command(f, SFC_SET_COMPRESSION_LEVEL, &level, sizeof level);
    }
    return true;
}

bool SoundWriter::write(const float* x, int frames) {
    auto* f = static_cast<SNDFILE*>(m_file);
    if (!f) return false;
    m_frames += frames;
    if (m_kind != FileKind::Wav16 && m_kind != FileKind::Flac16) return sf_writef_float(f, x, frames) == frames;
    m_ints.resize(static_cast<size_t>(2 * frames));
    const float span = 1.0f / static_cast<float>(m_noise.max() - m_noise.min());
    for (size_t i = 0; i < m_ints.size(); ++i) {
        // Two throws, one step of the 16 bits each. The pure silence of a gap stays pure.
        const float n = (static_cast<float>(m_noise()) - static_cast<float>(m_noise())) * span;
        const float v = x[i] == 0 ? 0 : x[i] * 32767.0f + n;
        m_ints[i] = static_cast<int>(std::clamp(std::lround(v), -32768L, 32767L)) * 65536;
    }
    return sf_writef_int(f, m_ints.data(), frames) == frames;
}

void SoundWriter::keep() { if (m_file) sf_command(static_cast<SNDFILE*>(m_file), SFC_UPDATE_HEADER_NOW, nullptr, 0); }
bool SoundWriter::close(std::string& error) {
    auto* f = static_cast<SNDFILE*>(m_file);
    if (!f) return true;
    const bool ok = sf_error(f) == SF_ERR_NO_ERROR;
    if (!ok) error = sf_strerror(f);
    sf_close(f);
    m_file = nullptr;
    return ok;
}

// ---------------------------------------------------------------- tags

namespace {

using Bytes = std::vector<uint8_t>;
void add(Bytes& b, const std::string& s) { b.insert(b.end(), s.begin(), s.end()); }
void big(Bytes& b, uint32_t v, int bytes = 4) { for (int i = bytes - 1; i >= 0; --i) b.push_back(static_cast<uint8_t>(v >> (8 * i))); }
void little(Bytes& b, uint32_t v) { for (int i = 0; i < 4; ++i) b.push_back(static_cast<uint8_t>(v >> (8 * i))); }

bool readAll(const std::string& path, Bytes& b) {
    std::ifstream f(pathOf(path), std::ios::binary);
    if (!f) return false;
    b.assign(std::istreambuf_iterator<char>(f), {});
    return !b.empty();
}
bool writeAll(const std::string& path, const Bytes& head, const Bytes& all, size_t from) {
    std::ofstream f(pathOf(path), std::ios::binary | std::ios::trunc);
    f.write(reinterpret_cast<const char*>(head.data()), static_cast<std::streamsize>(head.size()));
    f.write(reinterpret_cast<const char*>(all.data() + from), static_cast<std::streamsize>(all.size() - from));
    return static_cast<bool>(f.flush());
}

// FLAC: its own comments and picture in place of those there are.
bool tagFlac(const std::string& path, const Tags& t, std::string& error) {
    Bytes all;
    if (!readAll(path, all) || all.size() < 42 || std::string(all.begin(), all.begin() + 4) != "fLaC") { error = "not a FLAC file"; return false; }
    Bytes out;
    add(out, "fLaC");
    size_t i = 4;
    for (bool last = false; !last;) {
        if (i + 4 > all.size()) { error = "damaged FLAC file"; return false; }
        last = all[i] & 0x80;
        const int type = all[i] & 0x7F;
        const size_t n = (size_t(all[i + 1]) << 16) | (size_t(all[i + 2]) << 8) | all[i + 3];
        if (i + 4 + n > all.size()) { error = "damaged FLAC file"; return false; }
        if (type != 1 && type != 4 && type != 6) {                 // padding, comments, pictures: written again below
            out.push_back(static_cast<uint8_t>(type));
            out.insert(out.end(), all.begin() + static_cast<std::ptrdiff_t>(i + 1), all.begin() + static_cast<std::ptrdiff_t>(i + 4 + n));
        }
        i += 4 + n;
    }
    Bytes c;
    const std::string who = "SectorRig";
    little(c, static_cast<uint32_t>(who.size()));
    add(c, who);
    std::vector<std::string> lines;
    const auto line = [&](const char* key, const std::string& v) { if (!v.empty()) lines.push_back(std::string(key) + "=" + v); };
    line("TITLE", t.title); line("ARTIST", t.artist); line("ALBUM", t.album); line("ALBUMARTIST", t.albumArtist); line("DATE", t.year); line("GENRE", t.genre); line("ISRC", t.isrc);
    if (t.track) { line("TRACKNUMBER", std::to_string(t.track)); line("TRACKTOTAL", std::to_string(t.tracks)); }
    little(c, static_cast<uint32_t>(lines.size()));
    for (const std::string& l : lines) { little(c, static_cast<uint32_t>(l.size())); add(c, l); }
    const bool picture = !t.cover.empty() && t.cover.size() < (1u << 24) - 200;
    out.push_back(static_cast<uint8_t>(4 | (picture ? 0 : 0x80)));
    big(out, static_cast<uint32_t>(c.size()), 3);
    out.insert(out.end(), c.begin(), c.end());
    if (picture) {
        Bytes p;
        big(p, 3);                                                 // the front cover
        big(p, static_cast<uint32_t>(t.coverType.size()));
        add(p, t.coverType);
        for (int k = 0; k < 5; ++k) big(p, 0);                     // no text; size and colours left to the reader
        big(p, static_cast<uint32_t>(t.cover.size()));
        p.insert(p.end(), t.cover.begin(), t.cover.end());
        out.push_back(6 | 0x80);
        big(out, static_cast<uint32_t>(p.size()), 3);
        out.insert(out.end(), p.begin(), p.end());
    }
    if (!writeAll(path, out, all, i)) { error = "the file cannot be written"; return false; }
    return true;
}

std::string utf16(const std::string& s) {                          // little endian, with its mark
    std::string o = "\xFF\xFE";
    for (size_t i = 0; i < s.size();) {
        const auto b = static_cast<uint8_t>(s[i]);
        const int n = b < 0x80 ? 1 : b < 0xE0 ? 2 : b < 0xF0 ? 3 : 4;
        uint32_t c = n == 1 ? b : b & (0xFFu >> (n + 1));
        for (int k = 1; k < n && i + static_cast<size_t>(k) < s.size(); ++k) c = (c << 6) | (static_cast<uint8_t>(s[i + static_cast<size_t>(k)]) & 0x3Fu);
        i += static_cast<size_t>(n);
        const auto put = [&](uint32_t v) { o += static_cast<char>(v & 0xFF); o += static_cast<char>(v >> 8); };
        if (c < 0x10000) put(c); else { c -= 0x10000; put(0xD800 | (c >> 10)); put(0xDC00 | (c & 0x3FF)); }
    }
    return o;
}

// MP3: ID3 version 2.3, which everything reads.
bool tagMp3(const std::string& path, const Tags& t, std::string& error) {
    Bytes all;
    if (!readAll(path, all)) { error = "the file cannot be read"; return false; }
    size_t from = 0;
    if (all.size() > 10 && std::string(all.begin(), all.begin() + 3) == "ID3") from = std::min(all.size(), 10 + ((size_t(all[6]) << 21) | (size_t(all[7]) << 14) | (size_t(all[8]) << 7) | all[9]));
    Bytes f;
    const auto frame = [&](const char* id, const Bytes& b) { add(f, id); big(f, static_cast<uint32_t>(b.size())); big(f, 0, 2); f.insert(f.end(), b.begin(), b.end()); };
    const auto text = [&](const char* id, const std::string& v, bool plain = false) {
        if (v.empty()) return;
        Bytes b{static_cast<uint8_t>(plain ? 0 : 1)};
        add(b, plain ? v : utf16(v));
        frame(id, b);
    };
    text("TIT2", t.title); text("TPE1", t.artist); text("TALB", t.album); text("TPE2", t.albumArtist); text("TCON", t.genre); text("TYER", t.year, true); text("TSRC", t.isrc, true);
    if (t.track) text("TRCK", std::to_string(t.track) + "/" + std::to_string(t.tracks), true);
    if (!t.cover.empty()) {
        Bytes b{0};
        add(b, t.coverType);
        b.push_back(0);
        b.push_back(3);
        b.push_back(0);
        b.insert(b.end(), t.cover.begin(), t.cover.end());
        frame("APIC", b);
    }
    Bytes head;
    add(head, "ID3");
    head.insert(head.end(), {3, 0, 0});
    const auto n = static_cast<uint32_t>(f.size());
    for (int k = 3; k >= 0; --k) head.push_back(static_cast<uint8_t>((n >> (7 * k)) & 0x7F));
    head.insert(head.end(), f.begin(), f.end());
    if (!writeAll(path, head, all, from)) { error = "the file cannot be written"; return false; }
    return true;
}

} // namespace

bool writeTags(const std::string& path, FileKind kind, const Tags& t, std::string& error) {
    if (kind == FileKind::Mp3) return tagMp3(path, t, error);
    if (kind == FileKind::Flac24 || kind == FileKind::Flac16) return tagFlac(path, t, error);
    return true;
}

// ---------------------------------------------------------------- the master to its files

bool deliver(const Mastered& m, const std::vector<Output>& outputs, std::vector<Checked>& checked, std::atomic<double>* progress, const std::atomic<bool>* cancel, std::string& error) {
    struct Work {
        const Output& o;
        std::vector<int64_t> from, to;                     // of each file, at its rate
        std::unique_ptr<SoundWriter> writer;
        size_t at = 0;                                     // which file
        int64_t done = 0;
        std::unique_ptr<ToCdRate> rate;
        std::vector<float> x;
    };
    std::vector<Work> work;
    const int n = m.songs();
    for (const Output& o : outputs) {
        Work w{o, {}, {}, nullptr, 0, 0, nullptr, {}};
        const auto at = [&](int64_t f) { return o.rate == 44100 ? (f * 147 + 159) / 160 : f; };
        if (o.files.size() == 1 && n != 1) { w.from = {0}; w.to = {at(m.length())}; }
        else for (int i = 0; i < n; ++i) {
            w.from.push_back(at(m.start(i)));
            w.to.push_back(at(i + 1 == n ? m.end(i) : o.tails ? m.start(i + 1) : std::min(m.end(i), m.start(i + 1))));
        }
        if (w.from.size() != o.files.size()) { error = "a file a song is needed"; return false; }
        if (o.rate == 44100) w.rate = std::make_unique<ToCdRate>();
        work.push_back(std::move(w));
    }
    const auto put = [&](Work& w, const float* x, int64_t frames) {
        for (int64_t i = 0; i < frames && w.at < w.from.size();) {
            const int64_t here = w.done + i;
            if (here < w.from[w.at]) { i += std::min(frames - i, w.from[w.at] - here); continue; }
            if (!w.writer) {
                w.writer = std::make_unique<SoundWriter>();
                if (!w.writer->open(w.o.files[w.at], w.o.kind, w.o.rate, error)) return false;
            }
            const int64_t k = std::min<int64_t>({frames - i, w.to[w.at] - here, 65536});
            if (!w.writer->write(x + 2 * i, static_cast<int>(k))) { std::string why; w.writer->close(why); error = why.empty() ? "the disk is full, or the file cannot be written" : why; return false; }
            i += k;
            if (here + k == w.to[w.at]) {
                if (!w.writer->close(error)) return false;
                w.writer.reset();
                if (w.at < w.o.tags.size() && !writeTags(w.o.files[w.at], w.o.kind, w.o.tags[w.at], error)) return false;
                ++w.at;
            }
        }
        w.done += frames;
        return true;
    };
    checked.assign(static_cast<size_t>(n), {});
    LoudnessMeter loud;
    PeakBetween left, right;
    float peak = 0;
    int song = 0;
    const auto note = [&] {                                // the end of a song: what was measured of it
        Checked& c = checked[static_cast<size_t>(song)];
        c.lufs = loud.integrated();
        c.peak = 20 * std::log10(peak + 1e-9);
        c.seconds = static_cast<double>(m.end(song) - m.start(song)) / kRate;
        loud = LoudnessMeter();
        left = right = PeakBetween();
        peak = 0;
        ++song;
    };
    bool ok = m.run([&](const float* x, int frames, int64_t at) {
        for (int i = 0; i < frames;) {
            if (song >= n) break;
            const int64_t end = song + 1 < n ? std::min(m.end(song), m.start(song + 1)) : m.end(song);
            const int64_t begin = m.start(song);
            if (at + i < begin) { i += static_cast<int>(std::min<int64_t>(frames - i, begin - at - i)); continue; }
            const int k = static_cast<int>(std::min<int64_t>(frames - i, end - at - i));
            loud.push(x + 2 * i, static_cast<size_t>(k));
            for (int j = i; j < i + k; ++j) peak = std::max({peak, left.run(x[2 * j]), right.run(x[2 * j + 1])});
            i += k;
            if (at + i == end) note();
        }
        for (Work& w : work) {
            if (!w.rate) { if (!put(w, x, frames)) return false; continue; }
            w.rate->push(x, frames, w.x);
            if (w.x.size() < 32768) continue;
            if (!put(w, w.x.data(), static_cast<int64_t>(w.x.size() / 2))) return false;
            w.x.clear();
        }
        return true;
    }, progress, cancel);
    for (Work& w : work) if (ok && w.rate) {
        w.rate->finish(w.x);
        ok = put(w, w.x.data(), static_cast<int64_t>(w.x.size() / 2));
    }
    for (Work& w : work) if (!ok) {                        // no half file left behind
        w.writer.reset();
        std::error_code gone;
        for (const std::string& f : w.o.files) std::filesystem::remove(pathOf(f), gone);
    }
    return ok;
}

// ---------------------------------------------------------------- the CD

std::string cueSheet(const std::string& wav, const std::string& title, const std::string& artist, const std::vector<CueTrack>& tracks) {
    const auto quoted = [](std::string s) { std::replace(s.begin(), s.end(), '"', '\''); std::replace(s.begin(), s.end(), '\n', ' '); return "\"" + s + "\""; };
    const auto time = [](int64_t frames) {
        const auto s = static_cast<long long>(frames / 588);
        char b[32];
        std::snprintf(b, sizeof b, "%02lld:%02lld:%02lld", s / 4500, s / 75 % 60, s % 75);
        return std::string(b);
    };
    std::string o;
    if (!artist.empty()) o += "PERFORMER " + quoted(artist) + "\r\n";
    if (!title.empty()) o += "TITLE " + quoted(title) + "\r\n";
    o += "FILE " + quoted(wav) + " WAVE\r\n";
    for (size_t i = 0; i < tracks.size(); ++i) {
        const CueTrack& t = tracks[i];
        char n[32];
        std::snprintf(n, sizeof n, "  TRACK %02d AUDIO\r\n", static_cast<int>(i) + 1);
        o += n;
        if (!t.title.empty()) o += "    TITLE " + quoted(t.title) + "\r\n";
        if (!t.artist.empty()) o += "    PERFORMER " + quoted(t.artist) + "\r\n";
        if (!t.isrc.empty()) o += "    ISRC " + t.isrc + "\r\n";
        if (i && t.silence < t.start) o += "    INDEX 00 " + time(t.silence) + "\r\n";
        o += "    INDEX 01 " + time(t.start) + "\r\n";
    }
    return o;
}

std::string cleanIsrc(const std::string& text) {
    std::string s;
    for (char c : text) {
        if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 32);
        if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) s += c;
        else if (c != '-' && c != ' ') return {};
    }
    if (s.size() != 12) return {};
    for (size_t i = 0; i < 12; ++i) if ((i < 2 && s[i] < 'A') || (i >= 5 && s[i] > '9')) return {};
    return s;
}
std::string nextIsrc(const std::string& code, int by) {
    const std::string s = cleanIsrc(code);
    if (s.empty()) return {};
    const int n = std::stoi(s.substr(7)) + by;
    if (n < 0 || n > 99999) return {};
    char b[8];
    std::snprintf(b, sizeof b, "%05d", n);
    return s.substr(0, 7) + b;
}

} // namespace rt::arrange
