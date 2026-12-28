// Carries the PC's own sound from Windows to the sound card. Each runs on its own clock, often at its own rate, so this keeps
// a little in hand and stretches it by a hair to stay level. The sums only: no JUCE, no Windows.
// push() is for one thread and pull() for another. Neither locks or allocates.
#pragma once
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <vector>

class PcFeed
{
public:
    static constexpr double inHand = 0.1, fadeSecs = 0.005;      // seconds

    PcFeed (double from, double to) : step (from / to), rate (from), target (from * inHand), slow (1 / (to * 2)), fade ((float) (1 / (to * fadeSecs)))
    {
        for (auto& r : ring) r.assign ((size_t) size, 0.0f);
        // a windowed sinc, cut off lower when there are fewer samples going out than coming in
        table.resize ((size_t) ((phases + 1) * taps));
        const double pi = 3.14159265358979323846, cut = 0.94 * std::min (1.0, to / from);
        for (int p = 0; p <= phases; ++p)
        {
            double sum = 0;
            float* t = &table[(size_t) (p * taps)];
            for (int k = 0; k < taps; ++k)
            {
                const double x = k - (half - 1) - (double) p / phases, w = std::clamp (x / half, -1.0, 1.0);
                const double v = (std::abs (x) < 1e-9 ? cut : std::sin (pi * cut * x) / (pi * x)) * (0.42 + 0.5 * std::cos (pi * w) + 0.08 * std::cos (2 * pi * w));
                t[k] = (float) v; sum += v;
            }
            for (int k = 0; k < taps; ++k) t[k] = (float) (t[k] / sum);
        }
    }

    // n frames, each `apart` floats after the last. Nothing for silence
    void push (const float* left, const float* right, int apart, int n)
    {
        const auto w = wrote.load (std::memory_order_relaxed);
        n = (int) std::min<std::int64_t> (n, size - taps - (w - read.load (std::memory_order_acquire)));     // full: nobody's listening
        for (int i = 0; i < n; ++i)
        {
            const auto at = (size_t) ((w + i) & (size - 1));
            ring[0][at] = left != nullptr ? left[i * apart] : 0.0f;
            ring[1][at] = right != nullptr ? right[i * apart] : 0.0f;
        }
        if (n > 0) wrote.store (w + n, std::memory_order_release);
    }

    void pull (float* l, float* r, int n)
    {
        std::fill (l, l + n, 0.0f); std::fill (r, r + n, 0.0f);
        const auto w = wrote.load (std::memory_order_acquire);
        auto at = read.load (std::memory_order_relaxed);
        const double have = (double) (w - at - half);
        if (! playing && gain <= 0)
        {
            if (have < target) return;
            at += (std::int64_t) (have - target);        // it stopped, or got too far behind: start again from what's new
            playing = true; level = target;
        }
        else if (playing)
        {
            level += (have - level) * std::min (1.0, n * slow);
            // nearly out, as when the music stops, or far too much after a hold-up: fade, then start again
            if (have < (n + 1 / (double) fade) * step * 1.01 + 2 || have > target * 4) playing = false;
        }
        const double by = step * (1 + std::clamp ((level - target) / target * 0.004, -0.004, 0.004));
        for (int i = 0; i < n; ++i)
        {
            gain = std::clamp (gain + (playing ? fade : -fade), 0.0f, 1.0f);
            if (gain <= 0 || at + half >= w) { gain = 0; break; }
            const double p = part * phases;
            const int row = (int) p;
            const float between = (float) (p - row), *a = &table[(size_t) (row * taps)], *b = a + taps;
            float x = 0, y = 0;
            for (int k = 0; k < taps; ++k)
            {
                const auto from = (size_t) ((at - (half - 1) + k) & (size - 1));
                const float c = a[k] + (b[k] - a[k]) * between;
                x += ring[0][from] * c; y += ring[1][from] * c;
            }
            l[i] = x * gain; r[i] = y * gain;
            part += by;
            const auto whole = (std::int64_t) part;
            at += whole; part -= (double) whole;
        }
        read.store (at, std::memory_order_release);
    }

    double secsInHand() const { return (double) (wrote.load() - read.load()) / rate; }

private:
    static constexpr int taps = 32, half = taps / 2, phases = 256;
    static constexpr std::int64_t size = 1 << 17;        // over half a second at 192 kHz
    std::vector<float> ring[2], table;
    std::atomic<std::int64_t> wrote { taps }, read { taps };     // silence before the start, for the filter to look back on
    const double step, rate, target, slow;
    const float fade;
    double part = 0, level = 0;                          // pull only, and these two
    float gain = 0;
    bool playing = false;
};
