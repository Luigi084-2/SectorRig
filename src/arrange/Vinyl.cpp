// SPDX-License-Identifier: GPL-3.0-or-later
#include "arrange/Vinyl.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <system_error>

#include "arrange/Loudness.h"
#include "rig/Dsp.h"

namespace rt::arrange {

// ---------------------------------------------------------------- where the songs are

namespace {

constexpr int kStep = kRate / 20;                            // the level, 20 times a second

// dB, between 120 Hz and 5 kHz: neither the rumble nor the hiss. The middle one of ten small pieces: a click does not count.
// One twentieth of a second after another, from sound that comes in pieces.
struct Level {
    rig::Biquad low[2], high[2];
    std::array<double, 10> part{};
    int n = 0;
    Level() { for (int c = 0; c < 2; ++c) { low[c].highpass(120, .707, kRate); high[c].lowpass(5000, .707, kRate); } }
    bool push(float l, float r, float& db) {
        const float x[2] = {l, r};
        for (int c = 0; c < 2; ++c) { const double v = high[c].run(low[c].run(x[c])); part[static_cast<size_t>(n * 10 / kStep)] += v * v; }
        if (++n < kStep) return false;
        std::nth_element(part.begin(), part.begin() + 5, part.end());
        db = static_cast<float>(10 * std::log10(part[5] / (kStep / 5) + 1e-12));
        part.fill(0);
        n = 0;
        return true;
    }
};

std::vector<float> levels(const Wave& w, const std::atomic<bool>* cancel) {
    std::vector<float> out;
    Level l;
    for (int64_t f = 0; f < w.frames; ++f) {
        if (cancel && f % kRate == 0 && cancel->load()) return {};
        float db;
        if (l.push(w.at(f, 0), w.at(f, 1), db)) out.push_back(db);
    }
    return out;
}

float percentile(std::vector<float> v, double p) {
    const auto i = v.begin() + static_cast<std::ptrdiff_t>(p * static_cast<double>(v.size() - 1));
    std::nth_element(v.begin(), i, v.end());
    return *i;
}

} // namespace

std::vector<VinylTrack> findTracks(const Wave& w, int wanted, const std::atomic<bool>* cancel) {
    const std::vector<float> l = levels(w, cancel);
    const int n = static_cast<int>(l.size());
    if (n < 40) return {};
    // Held high for 0.8 s: only what stays low is low.
    constexpr int kHold = 16;
    std::vector<float> held(static_cast<size_t>(n));
    for (int i = 0; i < n; ++i) { float m = -200; for (int k = std::max(0, i - kHold / 2); k < std::min(n, i + kHold / 2); ++k) m = std::max(m, l[static_cast<size_t>(k)]); held[static_cast<size_t>(i)] = m; }
    const float music = percentile(l, .85);
    // The noise of this record: the lowest that lasts, but not a digital silence (the input before the needle is down).
    std::vector<float> real;
    for (float v : held) if (v > -95) real.push_back(v);
    if (real.size() < 40 || music < -75) return {};
    const float noise = percentile(real, .004), top = music - noise;
    const bool gaps = top > 21;                              // less: a soft passage, no silence on this side
    const float limit = noise + std::clamp(top * .22f, 3.0f, 9.0f);
    struct Part { int a, b; };
    std::vector<Part> parts;
    if (!gaps) parts.push_back({0, n});
    else {
        // Above the limit, silences shorter than a second forgotten.
        for (int i = 0; i < n; ++i) if (l[static_cast<size_t>(i)] > limit) {
            if (!parts.empty() && i - parts.back().b < 20) parts.back().b = i + 1; else parts.push_back({i, i + 1});
        }
        // The needle put down, the ticks of the last groove, a bump between two songs: short. In the middle of the side,
        // something of a few seconds belongs to what is before it.
        const int least = 20 * 8;
        while (!parts.empty() && parts.front().b - parts.front().a < least && (parts.size() == 1 || parts[1].a - parts.front().b >= 20)) parts.erase(parts.begin());
        while (!parts.empty() && parts.back().b - parts.back().a < least) parts.pop_back();
        for (size_t i = 1; i < parts.size();) {
            if (parts[i].b - parts[i].a >= least) { ++i; continue; }
            parts[i - 1].b = parts[i].b;
            parts.erase(parts.begin() + static_cast<std::ptrdiff_t>(i));
        }
    }
    if (parts.empty()) return {};
    if (wanted > 0) {
        // Too many: the shortest silences go. Too few: the lowest places of what is left, not too near one another.
        while (static_cast<int>(parts.size()) > wanted) {
            size_t worst = 1;
            for (size_t i = 2; i < parts.size(); ++i) if (parts[i].a - parts[i - 1].b < parts[worst].a - parts[worst - 1].b) worst = i;
            parts[worst - 1].b = parts[worst].b;
            parts.erase(parts.begin() + static_cast<std::ptrdiff_t>(worst));
        }
        while (static_cast<int>(parts.size()) < wanted) {
            const int away = std::max(20 * 20, n / (wanted * 6));
            int best = -1;
            size_t in = 0;
            for (size_t p = 0; p < parts.size(); ++p)
                for (int i = parts[p].a + away; i < parts[p].b - away; ++i) if (best < 0 || held[static_cast<size_t>(i)] < held[static_cast<size_t>(best)]) { best = i; in = p; }
            if (best < 0) break;
            const Part second{best, parts[in].b};
            parts[in].b = best;
            parts.insert(parts.begin() + static_cast<std::ptrdiff_t>(in) + 1, second);
        }
    }
    std::vector<VinylTrack> out;
    for (size_t i = 0; i < parts.size(); ++i) {
        // A little before the first sound; after the last one, as long as the echo is over the noise.
        const int before = i ? (parts[i].a + parts[i - 1].b) / 2 : 0, after = i + 1 < parts.size() ? (parts[i].b + parts[i + 1].a) / 2 : n;
        int b = parts[i].b;
        while (gaps && b < after && b < parts[i].b + 20 * 6 && held[static_cast<size_t>(b)] > noise + 1.5f) ++b;
        VinylTrack t;
        t.start = std::max<int64_t>(static_cast<int64_t>(before) * kStep, static_cast<int64_t>(parts[i].a) * kStep - (i && parts[i].a == parts[i - 1].b ? 0 : kRate / 6));
        t.end = std::min<int64_t>({static_cast<int64_t>(after) * kStep, static_cast<int64_t>(b) * kStep + (parts[i].b == after ? 0 : kRate / 3), w.frames});
        if (!gaps && i + 1 == parts.size()) t.end = w.frames;
        out.push_back(t);
    }
    return out;
}

struct RunOut::Filters { Level level; };
RunOut::RunOut() : m_f(std::make_shared<Filters>()) {}
bool RunOut::push(const float* x, int frames) {
    bool end = false;
    for (int i = 0; i < frames; ++i) {
        float db;
        if (!m_f->level.push(x[2 * i], x[2 * i + 1], db)) continue;
        m_levels.push_back(db);
        const auto n = static_cast<std::ptrdiff_t>(m_levels.size());
        if (n < 20 * 120 || n % 20) continue;
        const std::vector<float> last(m_levels.end() - 20 * 30, m_levels.end());
        const float top = percentile(last, .97), bottom = percentile(last, .03);
        end = end || (top - bottom < 7 && top < percentile(m_levels, .85) - 24);
    }
    return end;
}

// ---------------------------------------------------------------- clicks

namespace {

constexpr int kOrder = 32, kBlock = 4096, kSide = 512;       // the model of the music; what is cleaned at a time; around it

// X from FROM to TO, drawn again: what makes the model least surprised, before and after.
bool draw(std::vector<double>& x, const std::array<double, kOrder + 1>& b, int from, int to) {
    const int m = to - from;
    std::vector<double> A(static_cast<size_t>(m * m)), v(static_cast<size_t>(m));
    const auto at = [&](int p, int q) -> double& { return A[static_cast<size_t>(p * m + q)]; };
    for (int p = 0; p < m; ++p) {
        for (int q = 0; q <= p; ++q) at(p, q) = p - q <= kOrder ? b[static_cast<size_t>(p - q)] : 0;
        double s = 0;
        for (int l = -kOrder; l <= kOrder; ++l) { const int j = from + p + l; if (j < from || j >= to) s -= b[static_cast<size_t>(std::abs(l))] * x[static_cast<size_t>(j)]; }
        v[static_cast<size_t>(p)] = s;
    }
    for (int p = 0; p < m; ++p) for (int q = std::max(0, p - kOrder); q <= p; ++q) {      // Cholesky
        double s = at(p, q);
        for (int k = std::max(0, p - kOrder); k < q; ++k) s -= at(p, k) * at(q, k);
        if (p != q) at(p, q) = s / at(q, q);
        else if (s > 1e-12) at(p, p) = std::sqrt(s);
        else return false;
    }
    for (int p = 0; p < m; ++p) { double s = v[static_cast<size_t>(p)]; for (int k = std::max(0, p - kOrder); k < p; ++k) s -= at(p, k) * v[static_cast<size_t>(k)]; v[static_cast<size_t>(p)] = s / at(p, p); }
    for (int p = m - 1; p >= 0; --p) { double s = v[static_cast<size_t>(p)]; for (int k = p + 1; k < std::min(m, p + kOrder + 1); ++k) s -= at(k, p) * v[static_cast<size_t>(k)]; v[static_cast<size_t>(p)] = s / at(p, p); }
    for (int p = 0; p < m; ++p) x[static_cast<size_t>(from + p)] = v[static_cast<size_t>(p)];
    return true;
}

// One channel. X: kSide samples already clean, kBlock to clean, kSide to come. Returns how many clicks were repaired.
int repair(std::vector<double>& x, int strength) {
    static constexpr double kOver[4] = {1e9, 17, 11, 7.5};   // times the usual surprise
    static constexpr int kLongest[4] = {0, 60, 70, 80};      // samples: longer, it is music (a drum)
    const int n = static_cast<int>(x.size());
    // How each sample follows from the 32 before it (Levinson).
    std::array<double, kOrder + 1> r{}, a{};
    std::vector<double> y(static_cast<size_t>(n));
    for (int i = 0; i < n; ++i) y[static_cast<size_t>(i)] = x[static_cast<size_t>(i)] * (.5 - .5 * std::cos(2 * rig::kPi * (i + .5) / n));
    for (int k = 0; k <= kOrder; ++k) { double s = 0; for (int i = k; i < n; ++i) s += y[static_cast<size_t>(i)] * y[static_cast<size_t>(i - k)]; r[static_cast<size_t>(k)] = s; }
    if (r[0] < 1e-9) return 0;
    r[0] *= 1 + 1e-7;
    a[0] = 1;
    double err = r[0];
    for (int m = 1; m <= kOrder; ++m) {
        double s = r[static_cast<size_t>(m)];
        for (int i = 1; i < m; ++i) s += a[static_cast<size_t>(i)] * r[static_cast<size_t>(m - i)];
        const double k = -s / err;
        for (int i = 1; i <= m / 2; ++i) { const double p = a[static_cast<size_t>(i)], q = a[static_cast<size_t>(m - i)]; a[static_cast<size_t>(i)] = p + k * q; if (i != m - i) a[static_cast<size_t>(m - i)] = q + k * p; }
        a[static_cast<size_t>(m)] = k;
        err *= 1 - k * k;
        if (!(err > 0)) return 0;
    }
    std::vector<float> e(static_cast<size_t>(n), 0.0f);
    for (int i = kOrder; i < n; ++i) { double s = 0; for (int k = 0; k <= kOrder; ++k) s += a[static_cast<size_t>(k)] * x[static_cast<size_t>(i - k)]; e[static_cast<size_t>(i)] = static_cast<float>(std::fabs(s)); }
    // The usual surprise around each place: a drum raises it, a click does not.
    constexpr int kPart = 128;
    std::vector<float> usual;
    for (int i = 0; i + kPart <= n; i += kPart) { std::array<float, kPart> p; std::copy_n(e.begin() + i, kPart, p.begin()); std::nth_element(p.begin(), p.begin() + kPart / 2, p.end()); usual.push_back(p[kPart / 2] / .6745f + 3e-6f); }
    const auto around = [&](int i) { const int p = i / kPart; float m = 0; for (int k = std::max(0, p - 1); k <= std::min(static_cast<int>(usual.size()) - 1, p + 1); ++k) m = std::max(m, usual[static_cast<size_t>(k)]); return m; };
    // B: the model against itself, for the drawing.
    std::array<double, kOrder + 1> b{};
    for (int l = 0; l <= kOrder; ++l) for (int i = 0; i + l <= kOrder; ++i) b[static_cast<size_t>(l)] += a[static_cast<size_t>(i)] * a[static_cast<size_t>(i + l)];
    int count = 0;
    for (int i = kSide; i < kSide + kBlock; ++i) {
        const double level = around(i);
        if (e[static_cast<size_t>(i)] <= kOver[strength] * level) continue;
        // From the first surprise to the last, however small once it has begun.
        int from = i, to = i + 1;
        const double small1 = 4 * level;
        while (from > kSide && from > i - 12 && e[static_cast<size_t>(from - 1)] > small1) --from;
        for (int k = to, calm = 0; k < n - kOrder - 1 && calm < 20; ++k) { if (e[static_cast<size_t>(k)] > small1) { to = k + 1; calm = 0; } else ++calm; }
        // The surprise goes on 32 samples after the end of a click: that is the model, not the click.
        const int whole = to - from;
        if (whole > kLongest[strength] + kOrder) { i = to; continue; }
        from = std::max(kOrder, from - 2);
        // As short as can be, longer as long as what is drawn does not lead to what comes after.
        const int last = std::min(n - kOrder - 1, std::max(from + 5, to + 2));
        to = std::max(from + 5, std::min(last, to - kOrder + 4));
        const std::vector<double> was(x.begin() + from, x.begin() + last);
        for (;; to = std::min(last, to + 5)) {
            std::copy(was.begin(), was.end(), x.begin() + from);
            if (!draw(x, b, from, to)) break;
            double left = 0;
            for (int k = to; k < std::min(n, to + kOrder); ++k) { double s = 0; for (int j = 0; j <= kOrder; ++j) s += a[static_cast<size_t>(j)] * x[static_cast<size_t>(k - j)]; left = std::max(left, std::fabs(s)); }
            if (left < 4.5 * level || to == last) { ++count; break; }
        }
        i = to + kOrder / 2;
    }
    return count;
}

} // namespace

bool cleanSide(const Wave& w, const Cleaning& c, const std::function<bool(const float*, int)>& sink, int64_t& repaired, std::atomic<double>* progress, const std::atomic<bool>* cancel) {
    repaired = 0;
    const int strength = std::clamp(c.clicks, 0, 3);
    rig::Biquad rumble[2][2];
    for (auto& ch : rumble) { ch[0].highpass(20, .541, kRate); ch[1].highpass(20, 1.307, kRate); }
    std::vector<double> x[2];
    for (auto& ch : x) ch.assign(kSide + kBlock + kSide, 0.0);
    const auto read = [&](int c1, int to, int64_t from, int n) { for (int i = 0; i < n; ++i) x[c1][static_cast<size_t>(to + i)] = from + i < w.frames ? w.at(from + i, c1) : 0.0; };
    for (int k = 0; k < 2; ++k) read(k, kSide, 0, kBlock + kSide);
    std::vector<float> out(2 * kBlock);
    for (int64_t at = 0; at < w.frames; at += kBlock) {
        if (cancel && cancel->load()) return false;
        if (progress) progress->store(static_cast<double>(at) / static_cast<double>(w.frames));
        int found = 0;                                       // the same click is most often on both sides
        for (int k = 0; k < 2; ++k) {
            if (strength) found = std::max(found, repair(x[k], strength));
            for (int i = 0; i < kBlock; ++i) {
                double v = x[k][static_cast<size_t>(kSide + i)];
                if (c.rumble) v = rumble[k][1].run(rumble[k][0].run(v));
                out[static_cast<size_t>(2 * i + k)] = static_cast<float>(std::clamp(v, -1.0, 1.0));
            }
            std::copy(x[k].begin() + kBlock, x[k].end(), x[k].begin());      // the end of this one, and what a click has already mended after it
            read(k, 2 * kSide, at + kBlock + kSide, kBlock);
        }
        repaired += found;
        if (!sink(out.data(), static_cast<int>(std::min<int64_t>(kBlock, w.frames - at)))) return false;
    }
    if (progress) progress->store(1);
    return true;
}

// ---------------------------------------------------------------- to files

float peakOf(const Wave& w, int64_t from, int64_t to) {
    from = std::max<int64_t>(0, from);
    to = std::min(to, w.frames);
    // Between the samples only where it may matter: near the highest ones.
    float top = 0;
    const auto group = [&](int64_t f) { return static_cast<size_t>(f / Wave::kPeak); };
    for (size_t g = group(from); g <= group(std::max(from, to - 1)) && g < w.peaks.size(); ++g) top = std::max(top, w.peaks[g]);
    float real = 0;
    for (int64_t g = from / Wave::kPeak; g * Wave::kPeak < to; ++g) {
        if (static_cast<size_t>(g) >= w.peaks.size() || w.peaks[static_cast<size_t>(g)] < top * .7f) continue;
        PeakBetween l, r;
        for (int64_t f = g * Wave::kPeak - PeakBetween::kTaps; f < (g + 1) * Wave::kPeak + PeakBetween::kTaps; ++f) {
            const bool in = f >= 0 && f < w.frames;
            const float a = l.run(in ? w.at(f, 0) : 0.0f), b = r.run(in ? w.at(f, 1) : 0.0f);
            if (f >= std::max(from, g * Wave::kPeak) && f < to + PeakBetween::kTaps) real = std::max({real, a, b});      // the first ones: it is only starting
        }
    }
    return real;
}

bool writeVinyl(const std::vector<VinylPiece>& pieces, float gain, const std::vector<Output>& outputs, std::atomic<double>* progress, const std::atomic<bool>* cancel, std::string& error) {
    int64_t all = 0, done = 0;
    for (const VinylPiece& p : pieces) all += (p.end - p.start) * static_cast<int64_t>(outputs.size());
    std::vector<std::string> made;
    const auto fail = [&] {                                  // no half disc left behind
        std::error_code gone;
        for (const std::string& f : made) std::filesystem::remove(std::filesystem::path(std::u8string(f.begin(), f.end())), gone);
        return false;
    };
    for (const Output& o : outputs) {
        if (o.files.size() != pieces.size()) { error = "a file a song is needed"; return fail(); }
        for (size_t i = 0; i < pieces.size(); ++i) {
            const VinylPiece& p = pieces[i];
            SoundWriter w;
            if (!w.open(o.files[i], o.kind, o.rate, error)) return fail();
            made.push_back(o.files[i]);
            ToCdRate rate;
            std::vector<float> x(2 * 8192), y;
            for (int64_t at = p.start; at < p.end; at += 8192) {
                if (cancel && cancel->load()) { std::string none; w.close(none); return fail(); }
                const int n = static_cast<int>(std::min<int64_t>(8192, p.end - at));
                for (int k = 0; k < n; ++k) {
                    const int64_t in = at + k - p.start, left = p.end - 1 - at - k;
                    float g = gain;
                    if (in < p.fadeIn) g *= static_cast<float>(in + 1) / static_cast<float>(p.fadeIn + 1);
                    if (left < p.fadeOut) g *= static_cast<float>(left + 1) / static_cast<float>(p.fadeOut + 1);
                    x[static_cast<size_t>(2 * k)] = p.wave->at(at + k, 0) * g;
                    x[static_cast<size_t>(2 * k + 1)] = p.wave->at(at + k, 1) * g;
                }
                bool ok;
                if (o.rate == 44100) { y.clear(); rate.push(x.data(), n, y); ok = w.write(y.data(), static_cast<int>(y.size() / 2)); }
                else ok = w.write(x.data(), n);
                if (!ok) { w.close(error); if (error.empty()) error = "the disk is full, or the file cannot be written"; return fail(); }
                done += n;
                if (progress) progress->store(static_cast<double>(done) / static_cast<double>(std::max<int64_t>(1, all)));
            }
            if (o.rate == 44100) { y.clear(); rate.finish(y); w.write(y.data(), static_cast<int>(y.size() / 2)); }
            if (!w.close(error) || (i < o.tags.size() && !writeTags(o.files[i], o.kind, o.tags[i], error))) return fail();
        }
    }
    return true;
}

// ---------------------------------------------------------------- titles

std::vector<std::string> titlesFrom(const std::string& text) {
    std::vector<std::string> out;
    const auto digit = [](char c) { return c >= '0' && c <= '9'; };
    const auto blank = [](char c) { return c == ' ' || c == '\t' || c == '\r'; };
    for (size_t at = 0; at <= text.size();) {
        size_t end = text.find('\n', at);
        if (end == std::string::npos) end = text.size();
        std::string s = text.substr(at, end - at);
        at = end + 1;
        const auto trim = [&] { while (!s.empty() && blank(s.back())) s.pop_back(); size_t k = 0; while (k < s.size() && blank(s[k])) ++k; s.erase(0, k); };
        trim();
        // "3:45", "(3:45)" at the end.
        {
            size_t e = s.size();
            if (e && s[e - 1] == ')') --e;
            size_t b = e;
            int colons = 0;
            while (b && (digit(s[b - 1]) || s[b - 1] == ':')) colons += s[--b] == ':';
            if (colons && e - b >= 4 && digit(s[b]) && b && (blank(s[b - 1]) || s[b - 1] == '(')) { s.erase(b && s[b - 1] == '(' ? b - 1 : b); trim(); while (!s.empty() && (s.back() == '-' || s.back() == '.')) { s.pop_back(); trim(); } }
        }
        // "1.", "01 -", "A1", "B2)" at the beginning: a number followed by a sign or, after a letter, by a space.
        {
            size_t k = 0;
            const bool side = s.size() > 1 && s[0] >= 'A' && s[0] <= 'F' && digit(s[1]);
            if (side) ++k;
            const size_t from = k;
            while (k < s.size() && digit(s[k]) && k - from < 2) ++k;
            if (k > from) {
                size_t q = k;
                while (q < s.size() && blank(s[q])) ++q;
                const bool sign = q < s.size() && (s[q] == '.' || s[q] == ')' || s[q] == '-' || s[q] == ':');
                const bool tab = k < s.size() && s[k] == '\t';
                if (sign && q + 1 < s.size() && blank(s[q + 1])) s.erase(0, q + 1);
                else if (sign && s[q] != '-' && s[q] != ':') s.erase(0, q + 1);
                else if ((side && q > k) || tab) s.erase(0, q);
            }
            trim();
        }
        if (!s.empty()) out.push_back(s);
    }
    return out;
}

} // namespace rt::arrange
