#include "Soundcheck.h"
#include <cstdio>
using namespace levels;
using std::string; using std::vector;

namespace
{
constexpr double rateDbSecs = 1.0, fullSecs = 0.5, jumpSecs = 1.0;
constexpr float closeDb = 0.5f, louderDb = 2, fullDb = -2, jumpDb = 12;
int order (char k) { return k == 'd' ? 0 : k == 'b' ? 1 : k == 'g' ? 3 : k == 'v' ? 6 : 5; }
string num (float v, int places = 1, bool sign = false)
{
    char b[32];
    std::snprintf (b, sizeof b, "%.*f", places, std::abs (v));
    return (std::abs (v) < 0.05f ? "" : v < 0 ? "\u2212" : sign ? "+" : "") + string (b);
}
string more (double s) { const int n = std::max (1, (int) std::lround (s)); return std::to_string (n) + " more second" + (n == 1 ? "" : "s"); }
}

Soundcheck::Soundcheck (vector<Part> p, std::function<float (const string&)> g, bool byStep, bool mon)
    : parts (std::move (p)), target (std::move (g)), steps_ (byStep), monitors (mon) { if (steps_) advance (true); }

vector<Soundcheck::Part*> Soundcheck::active() { vector<Part*> v; for (auto& p : parts) if (! p.skipped) v.push_back (&p); return v; }
vector<Soundcheck::Part*> Soundcheck::band() { vector<Part*> v; for (auto* p : active()) if (! p->vocal()) v.push_back (p); return v; }
vector<Soundcheck::Part*> Soundcheck::singers() { vector<Part*> v; for (auto* p : active()) if (p->vocal()) v.push_back (p); return v; }

vector<Soundcheck::Step> Soundcheck::steps() const
{
    vector<const Part*> inst;
    for (auto& p : parts) if (! p.vocal()) inst.push_back (&p);
    std::stable_sort (inst.begin(), inst.end(), [] (auto* a, auto* b) { return order (a->kind) < order (b->kind); });
    vector<Step> s;
    for (auto* p : inst) s.push_back ({ "inst", p->id });
    s.push_back ({ "band", "" });
    for (auto& p : parts) if (p.vocal()) s.push_back ({ "vox", p.id });
    if (monitors) s.push_back ({ "mon", "" });
    s.push_back ({ "lock", "" });
    return s;
}

vector<Soundcheck::Part*> Soundcheck::focus (double& secs)
{
    if (! steps_) { secs = need ("fly"); return active(); }
    const auto s = steps()[(size_t) step];
    secs = need (s.what);
    if (s.what == "inst" || s.what == "vox") { auto* p = find (s.id); return p->skipped ? vector<Part*>() : vector<Part*> { p }; }
    return s.what == "band" ? band() : vector<Part*>();
}

bool Soundcheck::bandOn() const
{
    int n = 0, on = 0;
    for (auto& p : parts) if (! p.skipped && ! p.vocal()) { ++n; on += t - p.lastLoud <= 1.5; }
    return n == 0 || on >= (n + 1) / 2;
}

vector<Soundcheck::Move> Soundcheck::frame (double at, const vector<float>& lev, const vector<float>& peaks)
{
    if (state != running) return {};
    if (! started) { started = true; t = at; }
    dt = std::clamp (at - t, 0.0, 0.1);         // a gap isn't playing time
    t = at;
    double secs;
    const auto listening = focus (secs);
    for (size_t i = 0; i < parts.size(); ++i)
    {
        auto& p = parts[i];
        p.second.push_back (lev[i]);
        if (p.second.size() > 20) p.second.pop_front();
        if (lev[i] > playingDb) p.lastLoud = t;
    }
    const bool on = bandOn();
    for (auto* p : listening)
    {
        p->frames.push_back ({ t, dt, p->second.back(), on });
        while (p->frames.front().t < t - keepSecs) p->frames.pop_front();
    }
    for (size_t i = 0; i < parts.size(); ++i)
    {
        auto& p = parts[i];
        if (p.skipped) continue;
        p.fullFor = std::max (lev[i], peaks[i]) >= fullDb ? p.fullFor + dt : 0;
        double sum = 0;
        for (float x : p.second) sum += power (x);
        p.jumpFor = p.vocal() && p.set && toDb (sum / (double) p.second.size()) > p.top + jumpDb ? p.jumpFor + dt : 0;
        if (p.fullFor < fullSecs && p.jumpFor < jumpSecs) continue;
        return feedback (p.id);
    }
    if (t - thought >= 0.5) { thought = t; think(); }
    return ++ticks % 2 == 0 ? glide (2 * dt) : vector<Move>();
}

vector<Soundcheck::Move> Soundcheck::feedback (const string& id)
{
    if (state != running) return {};
    const auto* p = find (id);
    stop ((p ? p->name : string ("Something")) + " suddenly got very loud. Feedback? Everything that was turned up is back down.");
    vector<Move> back;
    for (auto& q : parts) if (q.offset > 0) { q.offset = q.goal = 0; back.push_back ({ q.id, q.fader, true }); }
    return back;
}

void Soundcheck::measure (Part& p, double secs, double longer)
{
    Vals db; vector<double> ds;
    for (auto& f : p.frames) if (f.band || ! p.vocal()) { db.push_back (f.db); ds.push_back (f.dt); }
    p.hiss = false;
    double total = 0;
    for (double d : ds) total += d;
    if (p.vocal() && total > 0)
    {
        const auto noise = hiss (db, (double) db.size() / total);
        p.hiss = ! noise.empty() && noise.back() && db.back() > loudHissDb;
        Vals d2; vector<double> s2;
        for (size_t i = 0; i < db.size(); ++i) if (! noise[i]) { d2.push_back (db[i]); s2.push_back (ds[i]); }
        db = d2; ds = s2;
    }
    const float cut = proper (db, p.vocal());
    p.heard = 0;
    Vals used;
    double got = 0;
    for (size_t i = 0; i < db.size(); ++i) if (db[i] >= cut) p.heard += ds[i];
    size_t recent = 0;
    for (size_t i = db.size(); i-- > 0 && got < std::max (secs, longer);)
        if (db[i] >= cut) { used.push_back (db[i]); got += ds[i]; if (recent == 0 && got >= secs) recent = used.size(); }
    // the longer look back, or just lately if that's clearly louder: a quiet verse shouldn't turn anyone up
    if (const Vals lately (used.begin(), used.begin() + (long) recent); recent > 0 && loudness (lately).value_or (-120.0f) > loudness (used).value_or (-120.0f) + driftDb) used = lately;
    p.level = got >= 1.0 ? loudness (used) : std::nullopt;
    if (p.vocal() && used.size() >= 20) p.top = std::max (p.top, percentile (used, 90));
}

// On the fly it's worked out again and again, so from where the faders started: our own moves can't push it about.
// Comparing with the same parts' targets makes the line right whoever has been heard so far.
void Soundcheck::setLine (const vector<Part*>& v)
{
    double now = 0, want = 0;
    for (auto* p : v) if (p->level && ! p->down()) { now += power (*p->level + p->fader + (steps_ ? p->offset : 0.0f)); want += power (target (p->id)); }
    if (want > 0) line = toDb (now / want);
}

void Soundcheck::aim (const vector<Part*>& v)
{
    for (auto* p : v)
    {
        if (! line || ! p->level || p->down() || p->byHand || p->skipped) continue;
        const float want = *line + target (p->id) - *p->level - p->fader;
        const float goal = std::max (-limitDb, std::min ({ limitDb, want, std::max (0.0f, topDb - p->fader) }));
        if (! p->set || std::abs (goal - p->goal) >= (! steps_ && p->done() ? driftDb : closeDb)) p->goal = std::abs (goal - p->offset) >= closeDb ? goal : p->offset;
        p->missing = std::abs (want - goal) > 1.0f ? want - goal : 0.0f;
        p->set = p->level;
    }
}

// On the fly, while the band plays: works everything out again from what's been heard so far, and locks once it has settled.
void Soundcheck::follow()
{
    const auto all = active();
    vector<Part*> heard, ready;
    for (auto* p : all)
    {
        const auto was = p->level;
        measure (*p, need ("fly"), trackSecs);
        if (p->set && (! p->level || p->heard < firstSecs)) p->level = was;     // stopped playing: keep what's known
        p->full = p->full || p->heard >= need ("fly");
        if (known (*p)) heard.push_back (p);
    }
    const auto inst = band(), base = inst.empty() ? singers() : inst;          // no instruments: compare the singers with each other
    for (auto* p : base) if (known (*p) && ! p->down() && ! p->byHand) ready.push_back (p);
    if (! ready.empty() && (line || ready.size() >= std::min (base.size(), std::max<size_t> (2, (base.size() + 1) / 2)))) setLine (ready);
    aim (heard);
    const bool there = line && (! monitors || monitorsThere) && std::all_of (all.begin(), all.end(), [this] (auto* p) { return p->done() && sure (*p); });
    if (! std::all_of (all.begin(), all.end(), [this] (auto* p) { return sure (*p); })) allHeardAt = -1;
    else if (allHeardAt < 0) allHeardAt = t;
    if (! there) steadyAt = -1;
    else if (steadyAt < 0) steadyAt = t;
    if (there && (t - steadyAt >= steadySecs || t - allHeardAt >= settleSecs)) state = locked;
}

void Soundcheck::think()
{
    if (! steps_) return follow();
    double secs;
    const auto listening = focus (secs);
    for (auto* p : listening)
    {
        const auto was = p->set;
        measure (*p, secs);
        if (was && p->level && *p->level < *was + louderDb) p->level = was;     // set, and not clearly louder: leave it
    }
    const auto s = steps()[(size_t) step];
    if (s.what == "inst") { auto* p = find (s.id); if (p->skipped || p->heard >= secs) { p->checked = true; next(); } }
    else if (s.what == "band")
    {
        auto b = band();
        if (! std::all_of (b.begin(), b.end(), [&] (auto* p) { return p->heard >= secs || p->byHand || p->down(); })) return;
        if (! line) setLine (b);
        auto also = b;
        for (auto* p : singers()) if (p->set) also.push_back (p);
        aim (also);
        if (std::all_of (b.begin(), b.end(), [] (auto* p) { return p->done() || p->down(); })) next();
    }
    else if (s.what == "vox")
    {
        auto* p = find (s.id);
        if (p->heard >= secs) { if (! line) setLine ({ p }); aim ({ p }); }
        if (p->done()) next();
    }
    else if (s.what == "mon") { if (built && t - builtAt > 4) next(); }
    else state = locked;
}

bool Soundcheck::monitorTurn() const
{
    return steps_ && steps()[(size_t) step].what == "mon";
}

void Soundcheck::next() { ++step; advance (false); }

void Soundcheck::advance (bool skipDone)
{
    const auto s = steps();
    while (step < (int) s.size() - 1)
    {
        auto* p = s[(size_t) step].id.empty() ? nullptr : find (s[(size_t) step].id);
        const auto& what = s[(size_t) step].what;
        const auto b = band();
        if (p && (p->skipped || ((skipDone || what == "inst") && (p->set || p->checked || p->byHand)))) ++step;
        else if (what == "band" && skipDone && line && std::all_of (b.begin(), b.end(), [] (auto* q) { return q->done(); })) ++step;
        else if (what == "mon" && skipDone && built) ++step;
        else break;
    }
    if (s[(size_t) step].what == "band" && ! line) for (auto* q : band()) { q->frames.clear(); q->heard = 0; }   // everyone together is different from one at a time
}

string Soundcheck::press (const string& b, const string& id, int to)
{
    if (state != running) return "The soundcheck isn't running";
    const auto s = steps();
    const auto now = s[(size_t) step];
    auto* p = find (id.empty() ? now.id : id);
    if (b == "lock") state = locked;
    else if (b == "skip" && ! id.empty()) { if (! p) return "No such part"; p->skipped = ! p->skipped; if (! p->skipped) p->forget(); unsettle(); }
    else if (b == "redo" && ! id.empty()) { if (! p) return "No such part"; p->forget(); unsettle(); }
    else if (b == "mode") { steps_ = to != 0; unsettle(); if (steps_) { step = 0; advance (true); } }
    else if (! steps_) return "Tap a part instead";
    else if (b == "skip")
    {
        if (p) p->skipped = true;
        else if (now.what == "band")
        {
            setLine (band());               // from what was heard one at a time
            if (! line) return "Nothing has been heard yet, so there's nothing to compare the singers with";
            aim (band());
        }
        else if (now.what == "mon") built = true;
        if (now.what != "lock") next();
    }
    else if (b == "redo" || b == "goto")
    {
        if (b == "goto")
        {
            to = std::clamp (to, 0, (int) s.size() - 1);
            const auto& w = s[(size_t) to].what;
            if ((w == "vox" || w == "mon") && ! line && ! band().empty()) return "Do the band balance first. The singers are set against it";
            step = to;
        }
        const auto n = s[(size_t) step];
        if (auto* q = n.id.empty() ? nullptr : find (n.id)) { q->skipped = false; q->forget(); }
        else if (n.what == "band") { line.reset(); for (auto* q2 : band()) q2->forget(); }
        else if (n.what == "mon") built = false;
    }
    else return "No such button";
    return {};
}

void Soundcheck::touched (const string& id, float to)
{
    auto* p = find (id);
    if (state != running || ! p) return;
    p->byHand = p->set.has_value() || p->offset != 0;       // before we touched it, it's just a new place to start from
    p->fader = to;
    p->offset = p->goal = 0;
}

// The next small move for every fader that isn't there yet. Loud ones come down before quiet ones go up.
vector<Soundcheck::Move> Soundcheck::glide (double secs)
{
    vector<Part*> todo, downs;
    for (auto* p : active()) if (! p->byHand && std::abs (p->goal - p->offset) > 0.01f) { todo.push_back (p); if (p->goal < p->offset) downs.push_back (p); }
    vector<Move> out;
    for (auto* p : downs.empty() ? todo : downs)
    {
        const float gap = p->goal - p->offset;
        p->offset += std::copysign (std::min ((float) ((steps_ ? rateDbSecs : slowDbSecs) * secs), std::abs (gap)), gap);
        if (std::abs (p->goal - p->offset) < 0.01f) p->offset = p->goal;
        out.push_back ({ p->id, p->fader + p->offset, false });
    }
    return out;
}

//================================================================ for the screen
string Soundcheck::stepState (int i) const
{
    if (state == locked) return "done";
    if (i == step) return "now";
    const auto s = steps()[(size_t) i];
    if (auto* p = s.id.empty() ? nullptr : find (s.id)) return p->done() || (s.what == "inst" && (p->checked || p->set)) ? "done" : "next";
    return (s.what == "band" && line) || (s.what == "mon" && built) ? "done" : "next";
}

vector<Soundcheck::Card> Soundcheck::cards() const
{
    vector<Card> out;
    const auto what = steps()[(size_t) step].what;
    const double secs = steps_ ? (need (what) > 0 ? need (what) : 15) : need ("fly");
    for (auto& p : parts)
    {
        double frac = std::min (1.0, p.heard / secs);
        string st, note;
        if (p.skipped) { st = "skipped"; note = "Tap to include"; frac = 0; }
        else if (p.byHand) { st = "by hand"; note = "You moved it. Tap to hear again"; }
        else if (p.set) { st = p.done() ? "set" : "moving"; note = p.missing != 0 ? num (std::abs (p.missing), 0) + " dB " + (p.missing > 0 ? "low" : "high") + ": limit reached" : ! steps_ && ! p.full ? num ((float) p.heard, 0) + " of " + num ((float) secs, 0) + " s heard" : "Tap to hear again"; if (steps_ || p.full) frac = 1; }
        else if (p.down()) { st = "fader down"; note = "Bring its fader up"; }
        else if (p.hiss) { st = "hiss"; note = "Only hiss. Is the mic on?"; }
        else if (p.heard >= secs) { st = "heard"; note = "Waiting for more of the band"; }
        else if (p.heard > 0) { st = "listening"; note = num ((float) p.heard, 0) + " of " + num ((float) secs, 0) + " s heard"; }
        else { st = "not heard"; note = "Tap to skip"; }
        out.push_back ({ p.id, st, note, p.kind, frac, p.fader + p.offset, p.fader + p.goal });
    }
    return out;
}

Soundcheck::Prompt Soundcheck::prompt() const
{
    if (state == locked) return { "Soundcheck done", "LOCKED", "Nothing moves by itself now", 'k' };
    if (state == stopped) return { reason.empty() ? "Stopped" : reason, "STOPPED", "Undo puts the faders back", 'x' };
    if (monitors && monitorTurn()) return { "Nearly there", "MONITORS", "Setting everyone's speaker. Keep playing", 'a' };
    if (! steps_)
    {
        const double secs = need ("fly");
        for (auto& p : parts) if (! p.done() && p.down()) return { "Its fader is all the way down", p.name, "Bring it up, or tap it to skip", p.kind };
        vector<const Part*> left;
        for (auto& p : parts) if (! sure (p)) left.push_back (&p);
        // fewest seconds to go first, so the screen doesn't jump about; the band before the singers
        std::stable_sort (left.begin(), left.end(), [&] (auto* a, auto* b) { const bool x = a->vocal() && ! line, y = b->vocal() && ! line; return x != y ? ! x : a->heard > b->heard; });
        if (left.empty()) return { "Heard everyone. Still correcting", "KEEP PLAYING", "It locks once the mix settles", 'a' };
        auto& p = *left[0];
        if (p.hiss) return { "Only hearing hiss from", p.name, "Is the mic switched on?", p.kind };
        return { "Keep mucking around. Still need", p.name, string (p.vocal() ? "to sing over the band for " : "to play for ") + more (secs - p.heard), p.kind };
    }
    const auto s = steps()[(size_t) step];
    if (s.what == "band")
    {
        if (line) return { "Band balance", "SETTING", "Faders are moving", 'a' };
        double left = 0;
        string who;
        for (auto& p : parts) if (! p.skipped && ! p.vocal() && ! p.byHand && p.heard < 15) { left = std::max (left, 15 - p.heard); if (t - p.lastLoud > 4) who += (who.empty() ? "" : ", ") + p.name; }
        return { "Everyone, loud chorus, no singing", "WHOLE BAND", ! who.empty() && left < 14 ? "Can't hear " + who : more (left), 'a' };
    }
    if (s.what == "inst" || s.what == "vox")
    {
        auto& p = *find (s.id);
        const bool v = s.what == "vox";
        if (p.down() && v) return { "Fader is all the way down", p.name, "Bring it up, or Skip", p.kind };
        if (p.set && v) return { "Got it", p.name, "Fader is moving", p.kind };
        if (p.hiss) return { "Only hearing hiss from", p.name, "Is the mic switched on?", p.kind };
        return { v ? "Band keeps playing the chorus" : "On your own", p.name, string (v ? "Sing" : "Play") + " now, full volume. " + num ((float) (need (s.what) - p.heard), 0) + " s", p.kind };
    }
    return { "", "LOCKING", "", 'k' };
}

//================================================================ Learn and Analyse
Balance analyse (vector<Heard> parts, double frameSecs)
{
    Balance out;
    std::erase_if (parts, [] (auto& p) { return p.muted || p.fader <= -60; });
    size_t n = parts.empty() ? 0 : parts[0].frames.size();
    for (auto& p : parts) n = std::min (n, p.frames.size());
    for (auto& p : parts) p.frames.erase (p.frames.begin(), p.frames.end() - (long) n);
    vector<float> cuts;
    int band = 0;
    for (auto& p : parts) { cuts.push_back (p.kind == 'v' ? 0 : proper (p.frames, false)); band += p.kind != 'v'; }
    vector<size_t> playing;
    for (size_t i = 0; i < n; ++i)
    {
        int on = 0;
        for (size_t k = 0; k < parts.size(); ++k) on += parts[k].kind != 'v' && parts[k].frames[i] >= cuts[k];
        if (band == 0 || on >= std::max (1, (band + 1) / 2)) playing.push_back (i);
    }
    out.seconds = (double) playing.size() * frameSecs;
    if (out.seconds < 15) return out;

    for (auto& p : parts)
    {
        Vals v;
        for (auto i : playing) v.push_back (p.frames[i]);
        if (p.kind == 'v') { const auto h = hiss (v, 1 / frameSecs); Vals w; for (size_t i = 0; i < v.size(); ++i) if (! h[i]) w.push_back (v[i]); v = w; }
        const float cut = proper (v, p.kind == 'v');
        std::erase_if (v, [&] (float x) { return x < cut; });
        const auto level = loudness (v);
        if (! level || (double) v.size() * frameSecs < 5) continue;
        Balance::Row r { p.id, p.name, p.kind, p.target, *level + p.fader, 0, 0, 0 };
        if (p.kind == 'v') { const auto lines = blocks (v, std::max (1, (int) std::lround (0.4 / frameSecs))); r.quiet = percentile (lines, 10) + p.fader; r.loud = percentile (lines, 90) + p.fader; }
        if (p.kind == 'g')
        {
            const auto secs = blocks (v, std::max (1, (int) std::lround (1 / frameSecs)));
            const float rhythm = percentile (secs, 40);
            Vals solo, rest;
            for (float x : secs) (x >= rhythm + 3 ? solo : rest).push_back (x);
            if (solo.size() >= 4 && solo.size() < secs.size() / 2.0) { double s = 0; for (float x : solo) s += power (x); r.level = loudness (rest).value_or (*level) + p.fader; r.solo = toDb (s / (double) solo.size()) - rhythm; }   // a solo isn't part of the rhythm level
        }
        out.rows.push_back (r);
    }
    double now = 0, want = 0;
    const bool any = std::any_of (out.rows.begin(), out.rows.end(), [] (auto& r) { return r.kind != 'v'; });
    for (auto& r : out.rows) if (r.kind != 'v' || ! any) { now += power (r.level); want += power (r.target); }
    if (want <= 0) return out;
    out.enough = true;
    const float line = toDb (now / want);
    for (auto& r : out.rows) { r.level -= line; r.quiet -= line; r.loud -= line; }

    auto levelFind = [&] (const Balance::Row& r)
    {
        const float off = r.level - r.target;
        if (std::abs (off) <= 1) return;
        out.finds.push_back ({ "level:" + r.id, r.name + " sits " + num (std::abs (off)) + " dB " + (off < 0 ? "below" : "above") + " target",
                               "Fix moves the fader " + num (std::clamp (-off, -6.0f, 6.0f), 1, true) + " dB. Keep makes this the target.", { { r.id, std::clamp (-off, -6.0f, 6.0f) } }, { { r.id, r.level } } });
    };
    float steadiest = 99;
    vector<const Balance::Row*> vox, gtr;
    for (auto& r : out.rows) { if (r.kind == 'v') { vox.push_back (&r); levelFind (r); } else if (r.kind == 'g') gtr.push_back (&r); else levelFind (r); }
    for (auto* r : vox) steadiest = std::min (steadiest, r->loud - r->quiet);
    for (auto* r : vox) if (const float s = r->loud - r->quiet; s >= 9 && (vox.size() == 1 || s >= steadiest + 3))
        out.finds.push_back ({ "even:" + r->id, r->name + "'s quiet lines drop " + num (s, 0) + " dB below the loud ones", "More compression in the Rack would even it out." + (vox.size() > 1 ? " The steadiest singer only varies " + num (steadiest, 0) + "." : string()), {}, {} });
    auto panOf = [&] (const Balance::Row* r) { for (auto& p : parts) if (p.id == r->id) return p.pan; return 0.0f; };
    auto pair = gtr;
    if (gtr.size() > 2) { std::erase_if (pair, [&] (auto* r) { return std::abs (panOf (r)) <= 0.1f; }); if (pair.size() > 2) pair.resize (2); }
    if (pair.size() == 2)
    {
        std::stable_sort (pair.begin(), pair.end(), [&] (auto* a, auto* b) { return panOf (a) < panOf (b); });
        auto *a = pair[0], *b = pair[1];
        const float gap = (a->level - a->target) - (b->level - b->target);
        if (std::abs (gap) > 1.5f)
        {
            auto *loud = gap > 0 ? a : b, *soft = gap > 0 ? b : a;
            const float half = std::min (6.0f, std::abs (gap) / 2);
            out.finds.push_back ({ "guitars", loud->name + " is " + num (std::abs (gap)) + " dB louder than " + soft->name + ", against their targets",
                                   "Fix: " + loud->name + " down " + num (half) + " dB, " + soft->name + " up " + num (half) + ". Keep makes this the target.", { { loud->id, -half }, { soft->id, half } }, { { a->id, a->level }, { b->id, b->level } } });
        }
        else for (auto* r : pair) levelFind (*r);
        if (std::abs (panOf (a) + panOf (b)) > 0.2f)
            out.finds.push_back ({ "pan", "The guitars aren't panned evenly", "One is further out than the other. Set them on the Mix screen, then save the scene.", {}, {} });
    }
    else for (auto* r : gtr) levelFind (*r);
    return out;
}

//================================================================ monitors
vector<std::pair<string, float>> monitorMix (const vector<Source>& src, const Recipe& r)
{
    // What each source should be in the speaker, against the others. Two of a kind share it, so three singers aren't three times as loud.
    std::array<int, 128> of {};
    bool voice = false;
    for (auto& s : src) if (s.level) { if (! s.mine) ++of[(size_t) s.kind & 127]; else if (s.kind == 'v') voice = true; }
    vector<std::pair<string, float>> out;
    vector<float> want;
    double total = 0;
    for (auto& s : src)
    {
        if (! s.level) continue;
        float w;
        if (s.mine) w = s.kind == 'v' || ! voice ? r.me : r.mine;
        else w = (s.kind == 'v' ? r.singers : s.kind == 'g' ? r.guitars : r.low) - 5.0f * std::log10 ((float) of[(size_t) s.kind & 127]);
        out.push_back ({ s.id, w - *s.level });
        total += power (w);
    }
    // Loud enough to use, quiet enough to leave room under the limit: the whole mix averages -20 dBFS. The speaker's own fader does the rest.
    const float shift = -20.0f - toDb (total);
    for (auto& [id, v] : out) v = std::clamp (v + shift, -60.0f, 6.0f);
    return out;
}

float learnedSend (float send, std::optional<float> levelThen, std::optional<float> levelNow)
{
    if (send <= -60 || ! levelThen || ! levelNow) return send;
    // Someone holding back at soundcheck isn't turned up without limit: 6 dB over what was learned, and never over +6.
    const float by = std::min (*levelThen - *levelNow, 6.0f);
    return std::clamp (send + by, -60.0f, std::max (6.0f, send));
}
