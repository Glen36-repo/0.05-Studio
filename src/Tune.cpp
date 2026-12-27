#include "Tune.h"
#include <complex>
#include <cstdlib>
#include <numeric>
#include <sstream>

namespace tune
{
using Cx = std::complex<double>;
static constexpr double pi = 3.14159265358979323846;
static double toDb (double power) { return 10 * std::log10 (power + 1e-20); }

static void fft (std::vector<Cx>& a, bool back)
{
    const size_t n = a.size();
    for (size_t i = 1, j = 0; i < n; ++i) { size_t bit = n >> 1; for (; j & bit; bit >>= 1) j ^= bit; j ^= bit; if (i < j) std::swap (a[i], a[j]); }
    std::vector<Cx> turn (n / 2);
    for (size_t i = 0; i < n / 2; ++i) turn[i] = std::polar (1.0, (back ? 2 : -2) * pi * (double) i / (double) n);
    for (size_t len = 2; len <= n; len <<= 1)
        for (size_t i = 0, step = n / len; i < n; i += len)
            for (size_t k = 0; k < len / 2; ++k)
            {
                const Cx x = a[i + k], t = turn[k * step], y = a[i + k + len / 2];
                const Cx z (y.real() * t.real() - y.imag() * t.imag(), y.real() * t.imag() + y.imag() * t.real());
                a[i + k] = x + z; a[i + k + len / 2] = x - z;
            }
    if (back) for (auto& x : a) x /= (double) n;
}
static size_t roomFor (size_t n) { size_t p = 1; while (p < n) p <<= 1; return p; }

double Biquad::db (double hz, double rate) const
{
    const Cx z = std::polar (1.0, -2 * pi * hz / rate);
    return toDb (std::norm ((b0 + z * (b1 + z * b2)) / (1.0 + z * (a1 + z * a2))));
}

Curve response (const std::vector<Band>& bands, double rate)
{
    Curve c (points, 0.0f);
    for (auto& b : bands) if (b.on) { const auto f = Biquad::peak (b, rate); for (int i = 0; i < points; ++i) c[(size_t) i] += (float) f.db (std::min ((double) hzAt (i), rate * 0.49), rate); }
    return c;
}

Curve smooth (const Curve& c, float octaves)
{
    const int by = (int) std::lround (octaves * 12), n = (int) c.size();
    Curve out (c.size());
    for (int i = 0; i < n; ++i)
    {
        double sum = 0; int k = 0;
        for (int j = std::max (0, i - by); j <= std::min (n - 1, i + by); ++j, ++k) sum += std::pow (10.0, c[(size_t) j] / 10);
        out[(size_t) i] = (float) toDb (sum / k);
    }
    return out;
}

std::vector<float> sweep (double rate, double secs, double from, double to, double tail)
{
    const auto n = (size_t) (secs * rate);
    std::vector<float> s (n + (size_t) (tail * rate), 0.0f);
    to = std::min (to, rate * 0.46);
    const double k = std::log (to / from), edge = std::min (0.05 * (double) n, 0.02 * rate);
    for (size_t i = 0; i < n; ++i)
    {
        const double fade = std::min ({ 1.0, (double) i / edge, (double) (n - 1 - i) / edge });
        s[i] = (float) (std::sin (2 * pi * from * secs / k * (std::exp (k * (double) i / (double) n) - 1)) * 0.5 * (1 - std::cos (pi * fade)));
    }
    return s;
}

std::vector<float> filtered (std::vector<float> s, const std::vector<Band>& bands, double rate)
{
    for (auto& b : bands)
    {
        if (! b.on) continue;
        const auto f = Biquad::peak (b, rate);
        double m0 = 0, m1 = 0;
        for (auto& v : s) { const double x = v, y = f.b0 * x + m0; m0 = f.b1 * x - f.a1 * y + m1; m1 = f.b2 * x - f.a2 * y; v = (float) y; }
    }
    return s;
}

Heard hear (const std::vector<float>& played, const std::vector<float>& heard, double rate, float db)
{
    Heard h;
    h.level.assign (points, -120.0f); h.most = h.noise = h.level;
    const size_t n = roomFor (std::max (played.size(), heard.size()));
    std::vector<Cx> x (n), y (n);
    for (size_t i = 0; i < played.size(); ++i) x[i] = played[i];
    for (size_t i = 0; i < heard.size(); ++i) y[i] = heard[i];
    fft (x, false); fft (y, false);
    double top = 0;
    for (auto& v : x) top = std::max (top, std::norm (v));
    if (top <= 0) return h;
    for (size_t i = 0; i < n; ++i) y[i] = y[i] * std::conj (x[i]) / (std::norm (x[i]) + top * 1e-6);
    fft (y, true);                                       // now a click, as the room would answer one

    // distortion lands before the click, at the far end, so only the first part is looked at
    const auto secs = [&] (double s) { return (size_t) (s * rate); };
    size_t peak = 0;
    for (size_t i = 0; i < std::min (n, secs (0.6)); ++i) if (std::abs (y[i].real()) > std::abs (y[peak].real())) peak = i;
    h.ms = (float) (1000.0 * (double) peak / rate);

    const size_t lead = secs (0.004), len = secs (0.5), m = roomFor (secs (1.3));
    auto spectrum = [&] (size_t from)
    {
        std::vector<Cx> w (m);
        for (size_t i = 0; i < len + lead; ++i)
        {
            const size_t at = (from + n - lead + i) % n;
            const double fade = i < lead ? 0.5 - 0.5 * std::cos (pi * (double) i / (double) lead) : i > lead + len / 2 ? 0.5 + 0.5 * std::cos (pi * (double) (i - lead - len / 2) / (double) (len - len / 2)) : 1.0;
            w[i] = y[at].real() * fade;
        }
        fft (w, false);
        return w;
    };
    const auto room = spectrum (peak), quiet = spectrum (peak + secs (0.75));
    double loud = 0, low = 0;
    for (size_t i = 0; i < secs (0.01); ++i) loud += std::norm (y[(peak + n - lead + i) % n]);
    for (size_t i = 0; i < secs (0.1); ++i) low += std::norm (y[(peak + secs (0.8) + i) % n]);
    h.clear = (float) (toDb (loud / 0.01) - toDb (low / 0.1));

    for (int p = 0; p < points; ++p)
    {
        const double f = hzAt (p), bin = rate / (double) m;
        const auto over = [&] (const std::vector<Cx>& s, double octaves, double& most)
        {
            const auto a = (size_t) std::max (1.0, std::floor (f * std::pow (2, -octaves / 2) / bin)), b = std::min (m / 2 - 1, (size_t) std::ceil (f * std::pow (2, octaves / 2) / bin));
            double sum = 0; most = 0;
            if (b < a) return 0.0;
            for (size_t i = a; i <= b; ++i) { const double v = std::norm (s[i]); sum += v; most = std::max (most, v); }
            return sum / (double) (b - a + 1);
        };
        double most, none;
        h.level[(size_t) p] = (float) toDb (over (room, 1.0 / 6, none)) - db;
        over (room, 1.0 / 24, most);
        h.most[(size_t) p] = (float) toDb (most) - db;
        h.noise[(size_t) p] = (float) toDb (over (quiet, 1.0 / 3, none)) - db;
    }
    return h;
}

Curve micFile (const std::string& text)
{
    std::vector<std::pair<double, double>> rows;
    std::istringstream in (text);
    for (std::string line; std::getline (in, line) && rows.size() < 20000;)
    {
        for (auto& c : line) if (c == ',' || c == ';' || c == '\t') c = ' ';
        const char* s = line.c_str();
        char *a = nullptr, *b = nullptr;
        const double hz = std::strtod (s, &a);
        if (a == s) continue;                            // a heading
        const double db = std::strtod (a, &b);
        if (a == b || ! std::isfinite (hz) || ! std::isfinite (db)) continue;
        if (hz < 1 || hz > 100000 || std::abs (db) > 40 || (! rows.empty() && hz <= rows.back().first)) return {};
        rows.emplace_back (hz, db);
    }
    if (rows.size() < 5 || rows.front().first > 200 || rows.back().first < 5000) return {};
    Curve c (points);
    size_t k = 0;
    for (int i = 0; i < points; ++i)
    {
        const double f = hzAt (i);
        while (k + 1 < rows.size() && rows[k + 1].first < f) ++k;
        const auto& [f0, d0] = rows[k];
        const auto& [f1, d1] = rows[std::min (k + 1, rows.size() - 1)];
        c[(size_t) i] = (float) (f <= f0 || f1 <= f0 ? d0 : f >= f1 ? d1 : d0 + (d1 - d0) * std::log (f / f0) / std::log (f1 / f0));
    }
    return c;
}

Curve target (Shape s)
{
    Curve c (points, 0.0f);
    if (s == warm) for (int i = 0; i < points; ++i) { const float f = hzAt (i); c[(size_t) i] = 4 / (1 + (f / 120) * (f / 120)) - (f > 1000 ? 1.2f * std::log2 (f / 1000) : 0.0f); }
    return c;
}

static float middleOf (const Curve& c, float from, float to)
{
    Curve v (c.begin() + nearest (from), c.begin() + nearest (to) + 1);
    std::sort (v.begin(), v.end());
    return v[v.size() / 2];
}

Range range (const Curve& level, const Curve& noise)
{
    const auto c = smooth (level, 1.0f / 3);
    Range r;
    r.middle = middleOf (c, 300, 3000);
    const auto plays = [&] (int i) { return c[(size_t) i] > r.middle - 10 && level[(size_t) i] > noise[(size_t) i] + 10; };
    r.lo = nearest (300); r.hi = nearest (3000);
    // it has to stay gone for a third of an octave: one hole in the room isn't the end of the speaker
    for (int i = r.lo, gone = 0; i >= 0 && gone < 8; --i) if (plays (i)) { r.lo = i; gone = 0; } else ++gone;
    for (int i = r.hi, gone = 0; i < points && gone < 8; ++i) if (plays (i)) { r.hi = i; gone = 0; } else ++gone;
    return r;
}

Curve average (const std::vector<Curve>& spots)
{
    if (spots.empty()) return {};
    std::vector<float> mid;
    for (auto& s : spots) mid.push_back (middleOf (s, 300, 3000));
    const float all = std::accumulate (mid.begin(), mid.end(), 0.0f) / (float) mid.size();
    Curve out (points);
    for (size_t i = 0; i < points; ++i)
    {
        double sum = 0;
        for (size_t s = 0; s < spots.size(); ++s) sum += std::pow (10.0, (spots[s][i] - mid[s] + all) / 10);
        out[i] = (float) toDb (sum / (double) spots.size());
    }
    return out;
}

std::vector<Band> suggest (const Curve& level, Shape shape, const Range& r, double rate, int most)
{
    const auto want = target (shape);
    const int lo = std::max (r.lo, nearest (35)), hi = std::min (r.hi, nearest (14000));     // past these a mic in a room says little
    Curve off (points, 0.0f);
    double sum = 0; int n = 0;
    for (int i = std::max (r.lo, nearest (200)); i <= std::min (r.hi, nearest (4000)); ++i, ++n) sum += level[(size_t) i] - want[(size_t) i];
    if (n == 0) return {};
    for (int i = 0; i < points; ++i) off[(size_t) i] = level[(size_t) i] - want[(size_t) i] - (float) (sum / n);

    // Too much is worth fixing. A hole mostly isn't: it's the room cancelling itself, and pushing it only works the speaker harder.
    const auto cost = [&] (const Curve& c) { double s = 0; for (int i = lo; i <= hi; ++i) { const double v = c[(size_t) i]; s += v > 0 ? v * v : 0.3 * v * v; } return s; };
    std::vector<Band> out;
    for (double now = cost (off); (int) out.size() < most;)
    {
        Band best; double least = now; Curve then;
        for (int i = lo; i <= hi; i += 2)
        {
            const float e = off[(size_t) i];
            if (std::abs (e) < 1.5f || (e < 0 && hzAt (i) < 60)) continue;
            const bool low = hzAt (i) < 300;
            for (float q : { 0.7f, 1.0f, 1.4f, 2.0f, 3.0f, 4.5f, 7.0f })
            {
                if (e < 0 ? q > 1.4f : q > (low ? 7.0f : 3.0f)) continue;      // narrow only where the room rings, down low
                for (float part : { 1.0f, 0.7f })
                {
                    const Band b { std::round (hzAt (i)), std::round (std::clamp (-e * part, autoDown, autoUp) * 2) / 2, q, true, false };
                    if (std::abs (b.db) < 1) continue;
                    auto c = response ({ b }, rate);
                    for (size_t k = 0; k < points; ++k) c[k] += off[k];
                    if (const double s = cost (c); s < least) { least = s; best = b; then = std::move (c); }
                }
            }
        }
        if (then.empty() || least > now * 0.94) break;
        out.push_back (best); off = then; now = least;
    }
    std::sort (out.begin(), out.end(), [] (auto& a, auto& b) { return a.hz < b.hz; });
    return out;
}

Ring ringing (const std::vector<Curve>& loops, double rate, int most)
{
    Ring r;
    if (loops.empty()) return r;
    Curve all (points, -120.0f);
    for (auto& l : loops) for (size_t i = 0; i < points; ++i) all[i] = std::max (all[i], l[i]);
    const int from = nearest (100), to = nearest (12000);
    const auto worst = [&] (const Curve& c) { return (int) (std::max_element (c.begin() + from, c.begin() + to + 1) - c.begin()); };
    r.hz = hzAt (worst (all));
    r.before = r.after = all[(size_t) worst (all)];
    auto now = all;
    const auto base = smooth (all, 2);
    for (int go = 0; go < 3 * most; ++go)
    {
        const int i = worst (now);
        const float over = now[(size_t) i] - base[(size_t) i];
        if (over < 4) break;                             // no worse than everything around it, so a notch wouldn't buy anything
        auto near = std::find_if (r.bands.begin(), r.bands.end(), [&] (auto& b) { return std::abs (std::log2 (b.hz / hzAt (i))) < 0.13f; });
        if (near == r.bands.end())
        {
            if ((int) r.bands.size() >= most) break;
            r.bands.push_back ({ std::round (hzAt (i)), -3, 8, true, true });
        }
        else if (near->db <= -12) break;
        else near->db -= 1.5f;
        now = response (r.bands, rate);
        for (size_t k = 0; k < points; ++k) now[k] += all[k];
    }
    r.after = now[(size_t) worst (now)];
    if (r.before - r.after < 1) { r.bands.clear(); r.after = r.before; }
    std::sort (r.bands.begin(), r.bands.end(), [] (auto& a, auto& b) { return a.hz < b.hz; });
    return r;
}
}
