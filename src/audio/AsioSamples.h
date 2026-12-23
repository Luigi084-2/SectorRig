// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace rt::audio::asio {

// The formats of samples ASIO drivers use on Windows (the numbers are those of ASIOSampleType, little endian).
enum Format { Int16 = 16, Int24 = 17, Int32 = 18, Float32 = 19, Float64 = 20, Int32of16 = 24, Int32of18 = 25, Int32of20 = 26, Int32of24 = 27 };

inline int bytesOf(long f) { return f == Int16 ? 2 : f == Int24 ? 3 : f == Float64 ? 8 : (f == Int32 || f == Float32 || (f >= Int32of16 && f <= Int32of24)) ? 4 : 0; }   // 0: not known
inline double scaleOf(long f) {
    switch (f) {
    case Int16: case Int32of16: return 32768.0;
    case Int32of18: return 131072.0;
    case Int32of20: return 524288.0;
    case Int24: case Int32of24: return 8388608.0;
    default: return 2147483648.0;
    }
}

// One channel of the driver to one of two interleaved channels, and back.
inline void read(long format, const void* from, float* to, int frames) {
    const auto* b = static_cast<const unsigned char*>(from);
    const float k = static_cast<float>(1 / scaleOf(format));
    for (int i = 0; i < frames; ++i) {
        switch (format) {
        case Int16: { int16_t v; std::memcpy(&v, b + 2 * i, 2); to[2 * i] = v * k; break; }
        case Int24: { const auto v = static_cast<int32_t>((uint32_t(b[3 * i]) << 8) | (uint32_t(b[3 * i + 1]) << 16) | (uint32_t(b[3 * i + 2]) << 24)); to[2 * i] = static_cast<float>(v / 2147483648.0); break; }
        case Float32: std::memcpy(&to[2 * i], b + 4 * i, 4); break;
        case Float64: { double v; std::memcpy(&v, b + 8 * i, 8); to[2 * i] = static_cast<float>(v); break; }
        default: { int32_t v; std::memcpy(&v, b + 4 * i, 4); to[2 * i] = static_cast<float>(v) * k; }
        }
    }
}
inline void write(long format, const float* from, void* to, int frames) {
    auto* b = static_cast<unsigned char*>(to);
    const double k = scaleOf(format);
    for (int i = 0; i < frames; ++i) {
        const float x = from[2 * i];
        if (format == Float32) { std::memcpy(b + 4 * i, &x, 4); continue; }
        if (format == Float64) { const double v = x; std::memcpy(b + 8 * i, &v, 8); continue; }
        const auto v = static_cast<int32_t>(std::clamp(std::floor(x * k + .5), -k, k - 1));
        if (format == Int16) { const auto s = static_cast<int16_t>(v); std::memcpy(b + 2 * i, &s, 2); }
        else if (format == Int24) { b[3 * i] = static_cast<unsigned char>(v); b[3 * i + 1] = static_cast<unsigned char>(v >> 8); b[3 * i + 2] = static_cast<unsigned char>(v >> 16); }
        else std::memcpy(b + 4 * i, &v, 4);
    }
}

// The size of buffer the driver allows that is nearest to the one wished (0: the one it prefers).
inline long bufferSize(long wished, long least, long most, long preferred, long granularity) {
    if (wished <= 0 || least >= most) return preferred;
    wished = std::clamp(wished, least, most);
    if (granularity == -1) {   // powers of two
        long s = std::max(1L, least);
        while (s < wished && s * 2 <= most) s *= 2;
        return s;
    }
    if (granularity > 0) return std::min(most, least + (wished - least + granularity - 1) / granularity * granularity);
    return preferred;
}

} // namespace rt::audio::asio
