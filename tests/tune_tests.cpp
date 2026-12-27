// Speaker tuning against made-up speakers and rooms.
#include "../src/Tune.h"
#include <iostream>
#include <random>
using namespace tune;

static int bad = 0, ran = 0;
#define CHECK(x) do { ++ran; if (! (x)) { ++bad; std::cout << "FAILED line " << __LINE__ << ": " #x "\n"; } } while (0)
#define NEAR(a, b, by) do { ++ran; const double x_ = (a), y_ = (b); if (! (std::abs (x_ - y_) <= (by))) { ++bad; std::cout << "FAILED line " << __LINE__ << ": " #a " is " << x_ << ", not " << y_ << "\n"; } } while (0)

// What a mic hears: the sound coloured by the room, late, quieter, with hiss.
static std::vector<float> room (std::vector<float> s, const std::vector<Band>& colour, double rate, int late, float gain, float hiss)
{
    s = filtered (std::move (s), colour, rate);
    std::vector<float> out (s.size(), 0.0f);
    std::mt19937 r (3);
    std::normal_distribution<float> n (0, 1);
    for (size_t i = 0; i < s.size(); ++i) out[i] = (i >= (size_t) late ? s[i - (size_t) late] * gain : 0) + n (r) * hiss;
    return out;
}
static float at (const Curve& c, float hz) { return c[(size_t) nearest (hz)]; }

int main()
{
    for (double rate : { 48000.0, 96000.0 })
    {
        const auto s = sweep (rate, 5, 18, 21000, 1.5);
        float top = 0;
        for (float v : s) top = std::max (top, std::abs (v));
        CHECK (top <= 1.0f && top > 0.98f);
        CHECK (s.front() == 0 && s.back() == 0);

        // the same sums the sound uses give back what was put in
        const std::vector<Band> colour { { 125, 8, 3 }, { 2500, -6, 2 }, { 6000, 4, 1.4f } };
        auto quiet = s;
        for (auto& v : quiet) v *= 0.05f;
        const auto h = hear (s, room (quiet, colour, rate, 500, 0.3f, 0.0003f), rate, 20 * std::log10 (0.05f));
        CHECK (h.ok());
        NEAR (h.ms, 1000.0 * 500 / rate, 0.5);
        const auto want = response (colour, rate);
        for (float hz : { 50.0f, 125.0f, 400.0f, 1000.0f, 2500.0f, 6000.0f, 12000.0f }) NEAR (at (h.level, hz), at (want, hz) + 20 * std::log10 (0.3f), 0.8);

        // the EQ takes the bumps out, and doesn't push the hole up far
        const auto r = range (h.level, h.noise);
        CHECK (hzAt (r.lo) < 40 && hzAt (r.hi) > 14000);
        const auto eq = suggest (h.level, flat, r, rate);
        CHECK (! eq.empty() && eq.size() <= 8);
        for (auto& b : eq) CHECK (b.db <= autoUp && b.db >= autoDown && ! b.ring && b.hz >= 34 && b.hz <= 14100);
        const auto after = response (eq, rate);
        const float mid = at (h.level, 1000) + at (after, 1000);
        NEAR (at (h.level, 125) + at (after, 125), mid, 2.5);
        NEAR (at (h.level, 6000) + at (after, 6000), mid, 2.5);
        CHECK (at (after, 2500) < 4);
    }

    const double rate = 48000;
    const auto s = sweep (rate, 5, 18, 21000, 1.5);
    {   // a flat speaker is left alone; nothing but noise isn't taken for one
        const auto h = hear (s, room (s, {}, rate, 300, 0.1f, 0.0005f), rate, 0);
        CHECK (suggest (h.level, flat, range (h.level, h.noise), rate).empty());
        CHECK (! hear (s, room (s, {}, rate, 300, 0.0f, 0.01f), rate, 0).ok());
        CHECK (! hear (s, std::vector<float> (s.size(), 0.0f), rate, 0).ok());
    }
    {   // a small speaker with no bass doesn't get told to make some
        Curve c (points, 0.0f), none (points, -80.0f);
        for (int i = 0; i < points; ++i) if (hzAt (i) < 90) c[(size_t) i] = -24 * std::log2 (90 / hzAt (i));
        const auto r = range (c, none);
        CHECK (hzAt (r.lo) > 50 && hzAt (r.lo) < 95);
        for (auto shape : { flat, warm }) for (auto& b : suggest (c, shape, r, rate)) CHECK (b.db <= autoUp && (b.hz > 60 || b.db < 0));
        // nor does anything in the noise count
        Curve loud (points, -80.0f);
        for (int i = nearest (6000); i < points; ++i) loud[(size_t) i] = -5;
        CHECK (hzAt (range (Curve (points, 0.0f), loud).hi) < 6500);
    }
    {   // a nearer spot doesn't count for more
        Curve a (points, 0.0f), b (points, -12.0f);
        a[(size_t) nearest (100)] = 6; b[(size_t) nearest (100)] = -6;
        const auto m = average ({ a, b });
        NEAR (at (m, 100) - at (m, 1000), 6, 0.01);
        CHECK (average ({}).empty());
    }
    {   // the mic's file, the ways they come
        const auto c = micFile ("\"Sens Factor =-1.0dB, SERNO: 000\"\r\n20\t-2.0\r\n100\t0.0\r\n1000\t0.0\r\n10000\t2.0\r\n20000\t4.0\r\n");
        CHECK (c.size() == points);
        if (c.size() == points) { NEAR (at (c, 20), -2, 0.01); NEAR (at (c, 1000), 0, 0.02); NEAR (at (c, 10000), 2, 0.05); }
        CHECK (micFile ("* made up\n20, 1, 0\n50, 1, 0\n500, 1, 0\n5000, 1, 0\n20000, 1, 0\n").size() == points);
        CHECK (micFile ("").empty()); CHECK (micFile ("<html>nope</html>").empty()); CHECK (micFile ("20 0\n10 0\n5000 0\n1 1\n2 2\n").empty()); CHECK (micFile ("1 2\n3 4\n5 6\n7 8\n9 10\n").empty());
    }
    {   // ringing: the spot a mic hears most is found and turned down, and a flat one isn't touched
        Curve c (points, -20.0f), other (points, -30.0f);
        const auto bump = response ({ { 2500, 10, 6 }, { 630, 7, 6 } }, rate);
        for (size_t i = 0; i < points; ++i) c[i] += bump[i];
        const auto r = ringing ({ other, c }, rate, 5);
        NEAR (r.before, -10, 0.3); NEAR (std::log2 (r.hz / 2500), 0, 0.05);
        CHECK (r.after < r.before - 4); CHECK (r.bands.size() >= 2 && r.bands.size() <= 5);
        for (auto& b : r.bands) CHECK (b.ring && b.db < 0 && b.db >= -13);
        CHECK (ringing ({ Curve (points, -20.0f) }, rate, 5).bands.empty());
        CHECK (ringing ({}, rate, 5).bands.empty());
        CHECK (ringing ({ c }, rate, 0).bands.empty());
    }
    std::cout << (bad ? "FAILED " : "OK ") << ran - bad << " of " << ran << "\n";
    return bad ? 1 : 0;
}
