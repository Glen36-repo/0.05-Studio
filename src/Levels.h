// How loud each part really is: an average that ignores gaps, single hits, spill and a switched-off wireless mic's hiss.
// The same sums as 0.05 AUTO MIX, so a target means the same thing in both. Everything here is dB.
#pragma once
#include <algorithm>
#include <cmath>
#include <optional>
#include <vector>

namespace levels
{
using Vals = std::vector<float>;
constexpr float silenceDb = -55, playingDb = -50, spillDb = 10, hissDb = 4.5f, loudHissDb = -35, hissSecs = 4;

inline double power (double db) { return std::pow (10.0, db / 10.0); }
inline float toDb (double p) { return p > 1e-12 ? (float) (10.0 * std::log10 (p)) : -120.0f; }
inline float percentile (Vals v, double p)
{
    if (v.empty()) return -120;
    std::sort (v.begin(), v.end());
    return v[std::min (v.size() - 1, (size_t) (p / 100.0 * (double) v.size()))];
}

// Silence dropped, then anything more than 10 dB under the average.
inline std::optional<float> loudness (const Vals& frames)
{
    double sum = 0; int n = 0;
    for (float f : frames) if (f > silenceDb) { sum += power (f); ++n; }
    if (n == 0) return {};
    const double floor = sum / n * 0.1;
    double kept = 0; int k = 0;
    for (float f : frames) if (f > silenceDb && power (f) >= floor) { kept += power (f); ++k; }
    return toDb (kept / k);
}

// Above this it's really being played or sung. Singers: well over the spill between lines. Others: within 12 dB of loud.
inline float proper (const Vals& v, bool vocal)
{
    return v.empty() ? 0.0f : std::max (playingDb, vocal ? percentile (v, 10) + spillDb : percentile (v, 95) - 12.0f);
}

// Which frames are steady noise, not a voice: nobody sings that evenly for 4 seconds.
inline std::vector<bool> hiss (const Vals& v, double perSec)
{
    std::vector<bool> out (v.size(), false);
    const int n = (int) std::lround (hissSecs * perSec), hop = std::max (1, (int) std::lround (perSec)), size = (int) v.size();
    if (n < 10 || size < n) return out;
    auto look = [&] (int i)
    {
        Vals w (v.begin() + i, v.begin() + i + n);
        std::sort (w.begin(), w.end());
        if (w[(size_t) n / 2] > playingDb && w[(size_t) (n * 0.95)] - w[(size_t) (n * 0.05)] < hissDb) std::fill (out.begin() + i, out.begin() + i + n, true);
    };
    for (int i = 0; i + n <= size; i += hop) look (i);
    look (size - n);
    return out;
}

inline Vals blocks (const Vals& v, int n)
{
    Vals out;
    for (size_t i = 0; i + (size_t) n <= v.size(); i += (size_t) n) { double p = 0; for (int k = 0; k < n; ++k) p += power (v[i + (size_t) k]); out.push_back (toDb (p / n)); }
    return out;
}
}
