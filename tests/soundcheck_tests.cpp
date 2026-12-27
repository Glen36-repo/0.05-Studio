// The soundcheck against made-up bands. Time is made up too, so ten minutes of playing takes a moment.
#include "../src/Soundcheck.h"
#include <iostream>
#include <map>
#include <memory>
#include <random>
#include <set>
using namespace levels;
using std::string;

static int bad = 0, ran = 0;
#define CHECK(x) do { ++ran; if (! (x)) { ++bad; std::cout << "FAILED line " << __LINE__ << ": " #x "\n"; } } while (0)

struct Band
{
    std::map<string, float> targets { { "stew", -1.5f }, { "chris", -1.5f }, { "gtr", -7.5f }, { "gtr2", -7.5f }, { "bass", -5.5f }, { "drums", -4.5f } };
    std::map<string, float> faders { { "stew", -3 }, { "chris", -2 }, { "gtr", -17 }, { "gtr2", -18 }, { "bass", -10 }, { "drums", -12.5f } }, start;
    std::map<string, float> lev { { "stew", -22 }, { "chris", -25 }, { "gtr", -16 }, { "gtr2", -15.5f }, { "bass", -17 }, { "drums", -21 } }, peak;
    std::map<string, char> kind { { "stew", 'v' }, { "chris", 'v' }, { "gtr", 'g' }, { "gtr2", 'g' }, { "bass", 'b' }, { "drums", 'd' } };
    std::vector<string> names { "stew", "chris", "gtr", "gtr2", "bass", "drums" };
    std::set<string> on { names.begin(), names.end() }, hissing;
    std::unique_ptr<Soundcheck> sc;
    double t = 0; int moves = 0; float spill = -42, biggest = 0; std::mt19937 rng { 1 };
    float rnd (float a, float b) { return std::uniform_real_distribution<float> (a, b) (rng); }
    void go (bool steps = false, bool monitors = false)
    {
        std::vector<Soundcheck::Part> p;
        for (auto& n : names) { Soundcheck::Part x; x.id = n; x.name = n; x.kind = kind[n]; x.fader = faders[n]; p.push_back (x); }
        start = faders;
        sc = std::make_unique<Soundcheck> (p, [this] (const string& i) { return targets[i]; }, steps, monitors);
    }
    float level (const string& n)
    {
        const char k = kind[n];
        if (hissing.count (n)) return -20 + rnd (-1, 1);
        if (! on.count (n)) return k == 'v' ? spill + rnd (-2, 2) : -90;
        if (k == 'v') return std::fmod (t * 0.2 + (n == "chris" ? 0.6 : 0.3), 1.0) < 0.7 ? lev[n] + 2 * std::sin ((float) t * 3) + rnd (-1, 1) : spill + rnd (-2, 2);
        if (k == 'd') return lev[n] + 5 - 16 * (float) std::fmod (t * 2, 1.0);
        return lev[n] + std::sin ((float) t) + rnd (-1, 1);
    }
    void play (double secs)
    {
        for (int i = 0; i < (int) std::lround (secs * 20) && sc->state == Soundcheck::running; ++i)
        {
            t += 0.05;
            std::vector<float> l, pk;
            for (auto& n : names) { l.push_back (level (n)); pk.push_back (peak.count (n) ? peak[n] : l.back() + 6); }
            for (auto& m : sc->frame (t, l, pk)) { ++moves; if (! m.now) biggest = std::max (biggest, std::abs (m.to - faders[m.id])); faders[m.id] = m.to; }
            if (sc->monitorsDue()) { if (sc->byStep()) sc->monitorsBuilt(); else sc->monitorsFollowed (true); }
        }
    }
    std::map<string, float> error()
    {
        double now = 0, want = 0;
        for (auto& n : names) if (kind[n] != 'v') { now += power (lev[n] + faders[n]); want += power (targets[n]); }
        std::map<string, float> e;
        for (auto& n : names) e[n] = lev[n] + faders[n] - toDb (now / want) - targets[n];
        return e;
    }
};

static std::vector<Heard> heard (std::map<string, float> change = {}, int secs = 60, bool uneven = false, bool solo = false)
{
    Band b;
    for (auto& [n, v] : change) b.lev[n] += v;
    std::map<string, float> pans { { "gtr", -1.0f }, { "gtr2", 1.0f } };
    // faders that put everyone on target when nothing has changed
    std::vector<Heard> out;
    Band clean;
    for (auto& n : b.names) out.push_back ({ n, n, b.kind[n], b.targets[n], b.targets[n] - clean.lev[n] - 10, pans[n], false, {} });
    for (int i = 0; i < secs * 10; ++i) { b.t += 0.1; for (auto& h : out) { float v = b.level (h.id); if (h.kind == 'd') v = b.lev[h.id] + b.rnd (-1, 1); if (uneven && h.id == "stew" && std::fmod (b.t, 4.0) < 2) v -= 8; if (solo && h.id == "gtr" && std::fmod (b.t, 30.0) < 6) v += 6; h.frames.push_back (v); } }
    return out;
}

int main()
{
    { Band b; b.go(); b.play (120); CHECK (b.sc->state == Soundcheck::locked); auto e = b.error();
      for (auto* n : { "gtr", "gtr2", "bass" }) CHECK (std::abs (e[n]) < 1.5f); CHECK (std::abs (e["stew"] - e["chris"]) < 1); CHECK (b.biggest < 0.25f);
      for (auto& n : b.names) CHECK (std::abs (b.faders[n] - b.start[n]) <= 6.1f);
      const int m = b.moves; b.lev["stew"] += 6; b.play (60); CHECK (b.moves == m); }                          // nothing moves after it locks
    { Band a, b; a.go(); b.go(); a.play (150); for (auto who : { std::set<string> { "gtr" }, { "gtr", "drums" }, { "bass", "drums", "stew" }, { "gtr2", "bass", "gtr", "chris" }, { "stew", "chris", "gtr", "gtr2", "bass", "drums" } }) { b.on = who; b.play (40); }
      CHECK (b.sc->state == Soundcheck::locked); CHECK (std::abs ((a.faders["stew"] - a.faders["chris"]) - (b.faders["stew"] - b.faders["chris"])) < 1); CHECK (std::abs ((a.faders["gtr"] - a.faders["bass"]) - (b.faders["gtr"] - b.faders["bass"])) < 1); }
    { Band b; b.on = { "gtr", "gtr2", "bass", "drums" }; b.go(); b.play (120); CHECK (b.sc->state == Soundcheck::running); CHECK (b.faders["stew"] == -3); }                      // spill isn't singing
    for (bool steps : { false, true }) { Band b; b.on.erase ("stew"); b.hissing = { "stew" }; b.go (steps); b.play (200); CHECK (b.faders["stew"] == -3); CHECK (b.sc->state == Soundcheck::running); b.hissing.clear(); b.on.insert ("stew"); b.play (200); CHECK (b.sc->state == Soundcheck::locked); }
    { Band b; b.on = { "stew", "chris" }; b.go(); b.play (120); CHECK (b.moves == 0); }                          // singing without the band
    { Band b; b.faders["gtr"] = -40; b.go(); b.play (200); CHECK (std::abs (b.faders["gtr"] + 34) < 0.1f); auto c = b.sc->cards(); CHECK (c[2].note.find ("low") != string::npos); }  // 6 dB and no more, and says so
    { Band b; b.faders["gtr"] = -100; b.go(); b.play (120); CHECK (b.sc->state == Soundcheck::running); CHECK (b.sc->prompt().big == "gtr"); b.faders["gtr"] = -17; b.sc->touched ("gtr", -17); b.play (120); CHECK (b.sc->state == Soundcheck::locked); }
    { Band b; b.go(); b.play (60); b.faders["gtr"] = -10; b.sc->touched ("gtr", -10); b.play (120); CHECK (b.faders["gtr"] == -10); CHECK (b.sc->state == Soundcheck::locked || b.sc->cards()[2].state == "by hand"); }
    { Band b; b.lev["stew"] = -30; b.on.erase ("chris"); b.go(); b.play (45); const float up = b.faders["stew"]; CHECK (up > -3); b.lev["stew"] = -5; b.play (10); CHECK (b.sc->state == Soundcheck::stopped); CHECK (b.faders["stew"] == -3); CHECK (b.sc->prompt().over.find ("Feedback") != string::npos); }
    { Band b; b.go(); b.play (30); b.peak["chris"] = -0.5f; b.play (1); CHECK (b.sc->state == Soundcheck::stopped); }                        // full scale behind a compressor
    { Band b; b.on.erase ("chris"); b.go(); b.sc->press ("skip", "chris"); b.play (150); CHECK (b.sc->state == Soundcheck::locked); CHECK (b.faders["chris"] == -2); }
    { Band b; b.names = { "stew", "chris" }; b.go(); b.play (120); CHECK (b.sc->state == Soundcheck::locked); }
    { Band b; b.names = { "gtr", "bass", "drums" }; b.go(); b.play (120); CHECK (b.sc->state == Soundcheck::locked); }
    { Band b; b.lev["gtr"] -= 5; b.lev["bass"] -= 5; b.go(); b.play (30); CHECK (b.sc->state == Soundcheck::running); int up = 0; for (auto& n : b.names) up += b.faders[n] > b.start[n] + 0.5f; CHECK (up >= 2);    // feedback: everything that went up comes back, not just the one howling
      b.peak["chris"] = -0.5f; b.play (1); CHECK (b.sc->state == Soundcheck::stopped); for (auto& n : b.names) CHECK (b.faders[n] <= b.start[n] + 0.01f); }
    { Band b; b.go(); b.play (30); b.sc->feedback ("gtr"); CHECK (b.sc->state == Soundcheck::stopped); CHECK (b.sc->feedback ("gtr").empty()); CHECK (b.sc->prompt().over.find ("gtr") != string::npos); }
    // a howl that a limit is holding: loud, sudden and dead steady. Singing and playing aren't.
    { std::mt19937 rng (3); auto rnd = [&] (float a, float c) { return std::uniform_real_distribution<float> (a, c) (rng); };
      Vals quiet, howl1, sung, pad, kick;
      for (int i = 0; i < 60; ++i) { quiet.push_back (-45 + rnd (-3, 3)); }
      howl1 = sung = kick = quiet; pad.assign (60, -20.0f);
      for (int i = 0; i < 30; ++i) { howl1.push_back (-18 + rnd (-0.1f, 0.1f)); sung.push_back (-18 + rnd (-1.5f, 1.5f)); pad.push_back (-20 + rnd (-0.1f, 0.1f)); kick.push_back (-10 - 16 * (float) std::fmod (i * 0.1, 1.0)); }
      CHECK (howl (howl1, 20)); CHECK (! howl (sung, 20)); CHECK (! howl (pad, 20)); CHECK (! howl (kick, 20)); CHECK (! howl (quiet, 20)); CHECK (! howl ({}, 20));
      Vals low = quiet; for (int i = 0; i < 30; ++i) low.push_back (-33.0f); CHECK (! howl (low, 20)); }
    // on the fly it corrects slowly while they play
    { Band b; b.faders["gtr"] = -12; b.faders["bass"] = -15; b.go(); b.play (12); CHECK (b.moves > 0); CHECK (b.sc->state == Soundcheck::running); CHECK (std::abs (b.faders["gtr"] + 12) < 1.6f);
      b.play (20); const float was = b.faders["gtr2"]; b.lev["gtr2"] += 4; b.play (110); CHECK (b.sc->state == Soundcheck::locked); CHECK (b.faders["gtr2"] < was - 2); CHECK (std::abs (b.error()["gtr2"]) < 1.7f); }
    // and a quiet verse turns nobody up
    { Band b; b.on.erase ("chris"); b.go(); b.play (70); const auto was = b.faders; b.lev["gtr"] -= 9; b.lev["stew"] -= 6; b.play (25); CHECK (b.sc->state == Soundcheck::running); for (auto& n : b.names) CHECK (b.faders[n] < was.at (n) + 1.6f); }
    // step by step
    { Band b; b.go (true, true); string seen; std::set<string> all = b.on;
      for (int i = 0; i < 300 && b.sc->state == Soundcheck::running; ++i) { auto s = b.sc->steps()[(size_t) b.sc->stepNow()]; if (seen.find (s.what + s.id) == string::npos) seen += s.what + s.id + " "; b.on = s.what == "inst" ? std::set<string> { s.id } : s.what == "band" ? std::set<string> { "gtr", "gtr2", "bass", "drums" } : all; b.play (1); }
      CHECK (seen == "instdrums instbass instgtr instgtr2 band voxstew voxchris mon "); CHECK (b.sc->state == Soundcheck::locked); auto e = b.error(); CHECK (std::abs (e["bass"]) < 1.5f); CHECK (std::abs (e["stew"] - e["chris"]) < 1); }
    { Band b; b.go (true); CHECK (! b.sc->press ("goto", "", 5).empty()); CHECK (b.sc->press ("skip").empty()); CHECK (b.sc->cards()[5].state == "skipped"); }
    { Band b; b.go (false, true); b.play (200); CHECK (b.sc->state == Soundcheck::locked); }

    // Analyse
    { auto a = analyse (heard(), 0.1); CHECK (a.enough); CHECK (a.finds.empty()); for (auto& f : a.finds) std::cout << f.title << "\n"; }
    { auto a = analyse (heard ({ { "stew", -4.0f } }), 0.1); CHECK (a.finds.size() == 1 && a.finds[0].id == "level:stew" && std::abs (a.finds[0].moves[0].second - 4) < 0.8f); }
    { auto a = analyse (heard ({ { "gtr", 4.0f } }), 0.1); bool ok = false; for (auto& f : a.finds) if (f.id == "guitars") ok = f.moves[0].first == "gtr" && std::abs (f.moves[0].second + 2) < 0.5f; CHECK (ok); }
    { auto a = analyse (heard ({}, 60, true), 0.1); bool ok = false; for (auto& f : a.finds) if (f.id == "even:stew") ok = f.moves.empty(); CHECK (ok); }
    { auto a = analyse (heard ({}, 90, false, true), 0.1); CHECK (std::none_of (a.finds.begin(), a.finds.end(), [] (auto& f) { return f.id == "guitars" || f.id == "level:gtr"; })); }
    { CHECK (! analyse (heard ({}, 10), 0.1).enough); CHECK (! analyse ({}, 0.1).enough); }

    // monitors
    { std::vector<Source> s { { "stew", 'v', true, -22.0f }, { "chris", 'v', false, -30.0f }, { "jamie", 'v', false, -20.0f }, { "gtr", 'g', false, -16.0f }, { "bass", 'b', false, -17.0f }, { "drums", 'd', false, {} } };
      auto m = monitorMix (s, {}); std::map<string, float> in; double total = 0; for (auto& [id, v] : m) for (auto& x : s) if (x.id == id) { in[id] = v + *x.level; total += power (in[id]); }
      CHECK (m.size() == 5 && ! in.count ("drums")); CHECK (std::abs (in["chris"] - in["jamie"]) < 0.01f); CHECK (std::abs (in["stew"] - in["gtr"] - 9) < 0.01f); CHECK (std::abs (toDb (total) + 20) < 0.01f); }
    { auto m = monitorMix ({ { "a", 'v', true, -50.0f } }, {}); CHECK (m[0].second == 6); CHECK (monitorMix ({}, {}).empty()); }          // a whisper can't be turned up without limit

    // a monitor that was learned
    CHECK (learnedSend (-10, -20.0f, -20.0f) == -10); CHECK (learnedSend (-10, -20.0f, -24.0f) == -6); CHECK (learnedSend (-10, -20.0f, -12.0f) == -18);
    CHECK (learnedSend (-10, -20.0f, -50.0f) == -4); CHECK (learnedSend (3, -20.0f, -30.0f) == 6); CHECK (learnedSend (-100, -20.0f, -30.0f) == -100);      // 6 dB up at most, never over +6, and off stays off
    CHECK (learnedSend (-10, {}, -30.0f) == -10); CHECK (learnedSend (-10, -30.0f, {}) == -10); CHECK (learnedSend (-55, -30.0f, -10.0f) == -60);

    std::cout << ran - bad << " of " << ran << " checks passed\n";
    return bad ? 1 : 0;
}
