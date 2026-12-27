// Speaker tuning: the test sound, what the mic says about a speaker, and the EQ that evens it out.
// No JUCE, no clock and no sound card in here, so it can be tested with made-up rooms.
#pragma once
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace tune
{
constexpr int maxBands = 12;
constexpr float mostUp = 6, mostDown = -15;              // what a band can be set to by hand
constexpr float autoUp = 3, autoDown = -9;               // what a suggestion goes to
constexpr float firstDb = -42, loudestDb = -18;          // the test sound starts here, and never goes over that

struct Band { float hz = 1000, db = 0, q = 1.4f; bool on = true, ring = false; };

// A peak or a dip in an EQ. The screen, the sums and the sound all use this one.
struct Biquad
{
    double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
    static Biquad peak (const Band& b, double rate)
    {
        const double a = std::pow (10.0, b.db / 40.0), w = 2 * 3.14159265358979323846 * std::clamp ((double) b.hz, 10.0, rate * 0.45) / rate, al = std::sin (w) / (2 * std::max (0.1f, b.q)), c = std::cos (w), n = 1 + al / a;
        return { (1 + al * a) / n, -2 * c / n, (1 - al * a) / n, -2 * c / n, (1 - al / a) / n };
    }
    double db (double hz, double rate) const;
};

// Every curve is dB at these: 24 to an octave, 20 Hz to 20.5 kHz.
using Curve = std::vector<float>;
constexpr int points = 241;
inline float hzAt (int i) { return 20.0f * std::pow (2.0f, (float) i / 24.0f); }
inline int nearest (float hz) { return std::clamp ((int) std::lround (24 * std::log2 (std::max (1.0f, hz) / 20)), 0, points - 1); }
Curve response (const std::vector<Band>&, double rate);
Curve smooth (const Curve&, float octaves);

// A slide from low to high, full scale, then quiet for `tail` seconds while the room finishes.
std::vector<float> sweep (double rate, double secs, double from, double to, double tail);
std::vector<float> filtered (std::vector<float>, const std::vector<Band>&, double rate);

struct Heard
{
    Curve level, most, noise;                            // out of the program to back in: the average, the worst spot nearby, and what's only noise
    float clear = 0;                                     // dB the speaker stands above the noise
    float ms = 0;                                        // how long it took to get back
    bool ok() const { return clear >= 20; }
};
// played: as it would be at full scale. db: how far down it was really played.
Heard hear (const std::vector<float>& played, const std::vector<float>& heard, double rate, float db);

// The mic's own file: lines of Hz and dB. Empty if it isn't one.
Curve micFile (const std::string& text);

enum Shape { flat, warm };
Curve target (Shape);                                    // around 0
struct Range { int lo = 0, hi = points - 1; float middle = 0; };
Range range (const Curve& level, const Curve& noise);    // where the speaker really plays, and its level in the middle

Curve average (const std::vector<Curve>& spots);         // each lined up first, as one spot may be nearer than another
std::vector<Band> suggest (const Curve& level, Shape, const Range&, double rate, int most = 8);

// Feedback starts where a mic hears its speaker loudest. loops: round trip for each mic, faders included, 0 dB is ringing.
struct Ring { std::vector<Band> bands; float before = 0, after = 0, hz = 0; };   // the worst spot in dB, now and with the bands
Ring ringing (const std::vector<Curve>& loops, double rate, int most);
}
