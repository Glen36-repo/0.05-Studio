// Speaker tuning inside the mixer: plays the test sound, listens, and keeps each speaker's EQ. The sums are in Tune.cpp.
// One speaker is a monitor mix, or one side of Main: a strip's id and 0 or 1. Only runs with the sound off, so nothing can feed back.
#include "Mixer.h"
#include "Json.h"
using juce::String; using juce::var; using juce::Array;
using namespace json;

static String speakerKey (const String& id, int side) { return id + "/" + String (side); }
static var bandsVar (const std::vector<tune::Band>& bands)
{
    Array<var> a;
    for (auto& b : bands) a.add (obj ({ { "hz", std::round (b.hz) }, { "db", std::round (b.db * 10) / 10 }, { "q", std::round (b.q * 100) / 100 }, { "on", b.on }, { "ring", b.ring } }));
    return a;
}
static std::vector<tune::Band> bandsFrom (const var& v)
{
    std::vector<tune::Band> out;
    const auto num = [] (const var& x, float lo, float hi, float d) { const double y = x; return x.isVoid() || ! std::isfinite (y) ? d : juce::jlimit (lo, hi, (float) y); };
    if (auto* a = v.getArray())
        for (auto& b : *a) if ((int) out.size() < tune::maxBands) out.push_back ({ num (b["hz"], 20, 20000, 1000), num (b["db"], tune::mostDown, tune::mostUp, 0), num (b["q"], 0.3f, 20, 1.4f), (bool) b["on"], (bool) b["ring"] });
    return out;
}
static var curveVar (const tune::Curve& c, float by = 0) { Array<var> a; for (float v : c) a.add (std::round ((v + by) * 10) / 10); return a; }
static tune::Curve curveFrom (const var& v)
{
    tune::Curve c;
    if (auto* a = v.getArray(); a != nullptr && a->size() == tune::points) for (auto& x : *a) { const double d = x; c.push_back (std::isfinite (d) ? juce::jlimit (-200.0f, 100.0f, (float) d) : -120.0f); }
    return c;
}

//================================================================ to and from the file
var Mixer::tuningVar (const Node& n) const
{
    if (n.tuning == nullptr) return {};
    return obj ({ { "on", n.tuning->on }, { "bands", Array<var> { bandsVar (n.tuning->bands[0]), bandsVar (n.tuning->bands[1]) } } });
}

std::shared_ptr<const Tuning> Mixer::tuningFrom (const var& v)
{
    if (! v.isObject()) return nullptr;
    auto t = std::make_shared<Tuning>();
    t->on = (bool) v["on"];
    for (int i = 0; i < 2; ++i) t->bands[i] = bandsFrom (nth (v["bands"], i));
    return t;
}

var Mixer::tunedVar() const
{
    auto all = obj ({});
    for (auto& [key, t] : tuned)
    {
        Array<var> spots, loops;
        for (auto& s : t.spots) spots.add (curveVar (s));
        for (auto& [id, c] : t.loops) loops.add (obj ({ { "id", id }, { "curve", curveVar (c) } }));
        put (all, key, obj ({ { "spots", spots }, { "noise", curveVar (t.noise) }, { "loops", loops }, { "warm", t.warm }, { "draft", t.draft ? bandsVar (*t.draft) : var() } }));
    }
    return obj ({ { "speakers", all }, { "mic", obj ({ { "in", tuneMic }, { "name", tuneMicName }, { "curve", curveVar (tuneMicCurve) } }) } });
}

void Mixer::loadTuned (const var& v)
{
    if (auto* o = v["speakers"].getDynamicObject())
        for (auto& p : o->getProperties())
        {
            Tuned t;
            if (auto* a = p.value["spots"].getArray()) for (auto& s : *a) if (auto c = curveFrom (s); ! c.empty()) t.spots.push_back (std::move (c));
            t.noise = curveFrom (p.value["noise"]);
            if (t.noise.empty()) t.noise.assign (tune::points, -120.0f);
            if (auto* a = p.value["loops"].getArray()) for (auto& s : *a) if (auto c = curveFrom (s["curve"]); ! c.empty()) t.loops.emplace_back (s["id"].toString(), std::move (c));
            t.warm = (bool) p.value["warm"];
            if (p.value["draft"].isArray()) t.draft = bandsFrom (p.value["draft"]);
            tuned[p.name.toString()] = std::move (t);
        }
    if (v["mic"].isObject()) { tuneMic = juce::jlimit (-1, 63, (int) v["mic"]["in"]); tuneMicCurve = curveFrom (v["mic"]["curve"]); if (! tuneMicCurve.empty()) tuneMicName = v["mic"]["name"]; }
}

var Mixer::tuneState() const
{
    auto o = obj ({});
    for (auto& [key, t] : tuned) put (o, key, obj ({ { "spots", (int) t.spots.size() }, { "ring", ! t.loops.empty() }, { "draft", t.draft.has_value() } }));
    return obj ({ { "mic", tuneMic }, { "file", tuneMicCurve.empty() ? String() : tuneMicName }, { "speakers", o }, { "said", tuneSaid } });
}

var Mixer::tuneProgress() const
{
    if (! tuning) return {};
    static const char* const stages[] = { "quiet", "level", "sweep", "sums" };
    const auto* p = tuning->probe.get();
    return obj ({ { "what", tuning->what }, { "id", tuning->id }, { "side", tuning->side }, { "stage", stages[tuning->stage] }, { "db", tuning->db },
                  { "done", p == nullptr || p->play.empty() ? 1.0 : std::round (100.0 * p->at / (double) p->play.size()) / 100 } });
}

//================================================================ measuring
String Mixer::startTune (const String& id, int side, const String& what, bool fresh)
{
    auto* n = const_cast<Graph&> (engine.graph()).find (id);
    if (n == nullptr || (n->strip->kind != Strip::mix && n->strip->kind != Strip::main) || side < 0 || side > (n->strip->kind == Strip::main ? 1 : 0)) return "That speaker's gone";
    if (tuning) return "It's already tuning a speaker";
    if (! engine.isRunning()) return "The sound card isn't running. Look in Setup.";
    if (soundIsOn() || soundBackBy != 0) return "Turn the sound off first. The test plays with everyone's mics off, so nothing can feed back";
    if (check && check->state == Soundcheck::running) return "Stop the soundcheck first";
    if (tape.recording()) return "Stop recording first";
    if (tape.playing()) return "Stop playing the recording first";
    const int out = n->strip->out < 0 ? -1 : n->strip->out + side;
    if (out < 0 || out >= cardNow["outs"].size()) return n->strip->name + " isn't going to an output. Set one in Setup";

    auto t = std::make_unique<TuneRun>();
    t->id = id; t->side = side; t->what = what; t->fresh = fresh; t->out = out; t->rate = engine.rate();
    t->loudest = juce::jmin (tune::loudestDb, n->strip->ceiling.get());
    if (what == "ring")
    {
        for (auto& c : engine.graph().inputs) if (c.strip->part == 'v' && c.strip->in >= 0 && c.strip->in < cardNow["ins"].size()) { t->ins.push_back (c.strip->in); t->mics.add (c.strip->id); }
        if (t->ins.empty()) return "No singer has an input, so there's no mic to listen with. Look in Setup";
    }
    else
    {
        if (tuneMic < 0 || tuneMic >= cardNow["ins"].size()) return "Pick the input the tuning mic is plugged into first";
        t->ins.push_back (tuneMic);
    }
    if (what == "check") { if (auto tn = n->tuning; tn && tn->on) t->eq = tn->bands[side]; if (t->eq.empty()) return "There's no EQ on this speaker to check yet"; }
    engine.tone = -2;
    const juce::ScopedLock l (lock);
    tuning = std::move (t);
    tuneSaid = {};
    playTune (std::vector<float> ((size_t) tuning->rate, 0.0f), tuning->loudest);         // a second of nothing, to hear the room
    ++rev;
    return {};
}

// Plays s, which is full scale, at db. An EQ being checked may lift parts of it, so the whole lot comes down to stay under the limit.
void Mixer::playTune (std::vector<float> s, float db)
{
    auto& t = *tuning;
    t.unit = s;
    s = tune::filtered (std::move (s), t.eq, t.rate);
    float top = 1;
    for (float v : s) top = juce::jmax (top, std::abs (v));
    db = juce::jmin (db, t.loudest - juce::Decibels::gainToDecibels (top));
    for (auto& v : s) v *= dbGain (db);
    auto p = std::make_unique<Probe>();
    p->out = t.out; p->in = t.ins;
    p->heard.assign (t.ins.size(), std::vector<float> (s.size(), 0.0f));
    p->play = std::move (s);
    const juce::ScopedLock l (lock);                     // the screen asks how far it's got from another thread
    t.probe = std::move (p); t.db = db;
    t.at = -1; t.moved = juce::Time::getMillisecondCounter();
    engine.probe = t.probe.get();
}

void Mixer::endTune (const String& why)
{
    if (! tuning) return;
    if (tuning->probe) tuning->probe->stop = true;
    if (engine.isRunning()) { juce::Thread::sleep (12); engine.waitForAudio(); }          // it fades out over a hundredth of a second
    engine.probe = nullptr;
    engine.waitForAudio();
    std::unique_ptr<TuneRun> old;
    { const juce::ScopedLock l (lock); old = std::move (tuning); tuneSaid = why; ++rev; }
}

void Mixer::mindTune()
{
    if (! tuning) return;
    auto& t = *tuning;
    if (! engine.isRunning() || ! juce::exactlyEqual (engine.rate(), t.rate)) return endTune ("The sound card stopped, so the tuning did too");
    if (t.stage == TuneRun::sums)
    {
        if (t.work.wait_for (std::chrono::seconds (0)) == std::future_status::ready) finishTune (t.work.get());
        return;
    }
    const auto now = juce::Time::getMillisecondCounter();
    auto& p = *t.probe;
    if (! p.done)
    {
        if (const int at = p.at; at != t.at) { t.at = at; t.moved = now; }
        else if (now - t.moved > 4000) endTune ("The sound card stopped, so the tuning did too");
        return;
    }
    if (p.cut) return endTune ("The sound came on, so the tuning stopped");
    engine.probe = nullptr;
    engine.waitForAudio();

    // how loud each mic was, against the room by itself
    std::vector<float> rms;
    float top = 0, least = 100, most = -100;
    for (size_t k = 0; k < p.heard.size(); ++k)
    {
        double sum = 0;
        for (float v : p.heard[k]) { sum += (double) v * v; top = juce::jmax (top, std::abs (v)); }
        rms.push_back ((float) (10 * std::log10 (sum / (double) p.heard[k].size() + 1e-12)));
        if (k < t.room.size()) { least = juce::jmin (least, rms[k] - t.room[k]); most = juce::jmax (most, rms[k] - t.room[k]); }
    }
    if (top > 0.97f) return endTune (t.what == "ring" ? "A singer's mic is overloading. Turn its preamp down, then try again" : "The mic is overloading. Turn its preamp down, then try again");

    const auto nudge = [&] { return tune::sweep (t.rate, 0.8, 80, 12000, 0.3); };
    if (t.stage == TuneRun::quiet)
    {
        t.room = rms;
        t.stage = TuneRun::level;
        return playTune (nudge(), juce::jmin (tune::firstDb, t.loudest));
    }
    if (t.stage == TuneRun::level)
    {
        // every mic well over the room, or one getting loud, or as loud as it's allowed
        const bool enough = least > 20 || top > 0.2f, last = t.db >= t.loudest - 0.1f;
        if (! enough && ! last) return playTune (nudge(), juce::jmin (t.db + 6, t.loudest));
        if (most < 4)
            return endTune (t.what == "ring" ? "None of the singers' mics heard that speaker. Are they on, and is the speaker on?" : "The mic didn't hear that speaker. Is the speaker on, is the mic in input " + String (tuneMic + 1) + " with 48V on, and is its preamp up?");
        t.stage = TuneRun::sweeping;
        return playTune (tune::sweep (t.rate, 5.5, 18, 21000, 1.6), t.db);
    }
    t.stage = TuneRun::sums;
    t.work = std::async (std::launch::async, [unit = std::move (t.unit), heard = std::move (p.heard), rate = t.rate, db = t.db]
    {
        std::vector<tune::Heard> out;
        for (auto& h : heard) out.push_back (tune::hear (unit, h, rate, db));
        return out;
    });
}

void Mixer::finishTune (const std::vector<tune::Heard>& heard)
{
    const auto what = tuning->what, id = tuning->id;
    const int side = tuning->side;
    const auto mics = tuning->mics;
    const bool fresh = tuning->fresh;
    if (what != "ring" && ! heard[0].ok()) return endTune ("That was too noisy to go by. Try again with the room quiet, or the mic's preamp up a bit");
    juce::StringArray deaf;
    String said;
    {
        const juce::ScopedLock l (lock);
        const auto [it, first] = tuned.try_emplace (speakerKey (id, side));
        auto& t = it->second;
        if (first) t.warm = id == "main";                // what people like from a PA; monitors are clearest flat
        if (what == "ring")
        {
            std::vector<std::pair<String, tune::Curve>> loops;
            for (size_t i = 0; i < heard.size(); ++i)
                if (heard[i].ok()) loops.emplace_back (mics[(int) i], heard[i].most);
                else if (auto s = strip (mics[(int) i])) deaf.add (s->name);
            if (loops.empty()) said = "None of the singers' mics heard it clearly. Try again with the room quiet";
            else
            {
                t.loops = std::move (loops);
                auto keep = currentBands (id, side);
                std::erase_if (keep, [] (auto& b) { return b.ring; });
                const auto r = tune::ringing (loopsNow (id, side, keep), engine.rate(), juce::jmin (5, tune::maxBands - (int) keep.size()));
                keep.insert (keep.end(), r.bands.begin(), r.bands.end());
                t.draft = keep;
                said = r.bands.empty() ? "Nothing stands out, so notches wouldn't help" : "Found " + String (r.bands.size()) + (r.bands.size() == 1 ? " spot" : " spots") + " that would ring first";
                if (! deaf.isEmpty()) said << ". Didn't hear the mic for " << deaf.joinIntoString (", ");
            }
        }
        else
        {
            auto level = heard[0].level, noise = heard[0].noise;
            if (! tuneMicCurve.empty()) for (size_t i = 0; i < level.size(); ++i) { level[i] -= tuneMicCurve[i]; noise[i] -= tuneMicCurve[i]; }
            if (what == "check") { t.checked = level; said = "Checked. The blue line is what the mic heard with the EQ on"; }
            else
            {
                if (fresh) { t.spots.clear(); t.noise.clear(); }
                t.spots.push_back (level);
                if (t.spots.size() > 6) t.spots.erase (t.spots.begin());
                if (t.noise.empty()) t.noise = noise; else for (size_t i = 0; i < noise.size(); ++i) t.noise[i] = juce::jmax (t.noise[i], noise[i]);
                t.checked.clear();
                suggestTone (id, side);
                said = t.spots.size() == 1 ? "Measured one spot. Move the mic and add two or three more" : "Measured " + String (t.spots.size()) + " spots";
            }
        }
        dirty = true;
    }
    endTune (said);
}

//================================================================ the EQ
std::vector<tune::Band> Mixer::currentBands (const String& id, int side)
{
    if (auto i = tuned.find (speakerKey (id, side)); i != tuned.end() && i->second.draft) return *i->second.draft;
    auto* n = const_cast<Graph&> (engine.graph()).find (id);
    return n && n->tuning ? n->tuning->bands[side] : std::vector<tune::Band>();
}

// A new suggestion for the tone, with any notches for ringing kept.
void Mixer::suggestTone (const String& id, int side)
{
    auto& t = tuned[speakerKey (id, side)];
    if (t.spots.empty()) return;
    auto keep = currentBands (id, side);
    std::erase_if (keep, [] (auto& b) { return ! b.ring; });
    const auto level = tune::average (t.spots);
    auto bands = tune::suggest (level, t.warm ? tune::warm : tune::flat, tune::range (level, t.noise), engine.rate(), juce::jmin (8, tune::maxBands - (int) keep.size()));
    bands.insert (bands.end(), keep.begin(), keep.end());
    t.draft = bands;
}

// From the speaker, into each singer's mic, through the faders and back out of it. Plugins aren't counted.
// A singer who isn't sent to that speaker can't ring in it, unless none are: then it's worked out as if they all were, at 0.
std::vector<tune::Curve> Mixer::loopsNow (const String& id, int side, const std::vector<tune::Band>& bands, bool* guess)
{
    std::vector<tune::Curve> out, all;
    const auto it = tuned.find (speakerKey (id, side));
    auto* n = const_cast<Graph&> (engine.graph()).find (id);
    if (it == tuned.end() || n == nullptr) return out;
    const auto eq = tune::response (bands, engine.rate());
    int m = -1;
    for (size_t i = 0; i < engine.graph().mixes.size(); ++i) if (engine.graph().mixes[i].strip == n->strip) m = (int) i;
    for (auto& [mic, heard] : it->second.loops)
    {
        const auto s = strip (mic);
        if (s == nullptr) continue;
        const float pan = juce::jlimit (-1.0f, 1.0f, s->pan.get()), a = (pan + 1) * juce::MathConstants<float>::pi / 4;
        const float sent = m >= 0 ? s->send[m].get() : s->fader.get();
        const float gain = m >= 0 ? s->trim.get() + sent + n->strip->fader.get()
                                  : s->trim.get() + sent + engine.group[0].get() + n->strip->fader.get() + juce::Decibels::gainToDecibels (side ? std::sin (a) : std::cos (a), -60.0f);
        auto c = heard, plain = heard;
        for (size_t i = 0; i < c.size(); ++i) { c[i] += gain + eq[i]; plain[i] += eq[i]; }
        all.push_back (std::move (plain));
        if (sent > -60 && gain > -60) out.push_back (std::move (c));
    }
    if (guess) *guess = out.empty() && ! all.empty();
    return out.empty() ? all : out;
}

void Mixer::putTuning (const String& id, std::shared_ptr<const Tuning> t) { change ({}, [&] (Graph& g) { if (auto* n = g.find (id)) n->tuning = t; }); }

var Mixer::seeTune (const String& id, int side)
{
    auto* n = const_cast<Graph&> (engine.graph()).find (id);
    const juce::ScopedLock l (lock);
    const auto bands = currentBands (id, side);
    const auto eq = tune::response (bands, engine.rate());
    auto o = obj ({ { "ok", true }, { "bands", bandsVar (bands) }, { "on", n->tuning == nullptr || n->tuning->on }, { "used", n->tuning != nullptr && ! n->tuning->bands[side].empty() }, { "eq", curveVar (eq) } });
    const auto it = tuned.find (speakerKey (id, side));
    if (it == tuned.end()) return o;
    auto& t = it->second;
    put (o, "draft", t.draft.has_value()); put (o, "warm", t.warm); put (o, "spots", (int) t.spots.size());
    const auto want = tune::target (t.warm ? tune::warm : tune::flat);
    const auto middle = [&] (const tune::Curve& c) { double s = 0; int k = 0; for (int i = tune::nearest (200); i <= tune::nearest (4000); ++i, ++k) s += c[(size_t) i] - want[(size_t) i]; return (float) (s / k); };
    if (! t.spots.empty())
    {
        const auto level = tune::average (t.spots);
        const auto r = tune::range (level, t.noise);
        auto after = level;
        for (size_t i = 0; i < after.size(); ++i) after[i] += eq[i];
        put (o, "level", curveVar (level, -middle (level))); put (o, "after", curveVar (after, -middle (after))); put (o, "want", curveVar (want));
        put (o, "lo", tune::hzAt (r.lo)); put (o, "hi", tune::hzAt (r.hi));
        if (! t.checked.empty()) put (o, "checked", curveVar (t.checked, -middle (t.checked)));
    }
    if (! t.loops.empty())
    {
        bool guess = false;
        auto without = bands;
        std::erase_if (without, [] (auto& b) { return b.ring; });
        const auto was = tune::ringing (loopsNow (id, side, without, &guess), engine.rate(), 0), now = tune::ringing (loopsNow (id, side, bands), engine.rate(), 0);
        Array<var> names;
        for (auto& [mic, c] : t.loops) if (auto s = strip (mic)) names.add (s->name);
        put (o, "ring", obj ({ { "before", std::round (was.before * 10) / 10 }, { "after", std::round (now.before * 10) / 10 }, { "hz", std::round (now.hz) }, { "mics", names }, { "guess", guess } }));
    }
    return o;
}

//================================================================ what the screen can ask for
var Mixer::actTune (const var& w)
{
    const String what = w["do"], id = w["id"];
    const int side = w["side"];
    if (what == "tuneStop") { endTune ("Stopped"); return good(); }
    if (what == "tuneMic") { if (tuning) return fail ("Wait for it to finish"); const juce::ScopedLock l (lock); tuneMic = juce::jlimit (-1, 63, (int) w["in"]); dirty = true; ++rev; return good(); }
    if (what == "tuneFile")
    {
        const auto text = w["text"].toString();
        const auto c = text.length() > 2000000 ? tune::Curve() : tune::micFile (text.toStdString());
        if (text.isNotEmpty() && c.empty()) return fail ("That doesn't look like a mic's file. It's the .txt one, with Hz and dB in two columns");
        const juce::ScopedLock l (lock);
        tuneMicCurve = c; tuneMicName = c.empty() ? String() : w["name"].toString().trim().substring (0, 60);
        dirty = true; ++rev;
        return good();
    }

    auto* n = const_cast<Graph&> (engine.graph()).find (id);
    if (n == nullptr || (n->strip->kind != Strip::mix && n->strip->kind != Strip::main) || side < 0 || side > (n->strip->kind == Strip::main ? 1 : 0)) return fail ("That speaker's gone");
    if (what == "tuneSee") return seeTune (id, side);
    if (what == "tune")
    {
        const auto kind = w["kind"].toString();
        if (kind != "sound" && kind != "ring" && kind != "check") return fail ("sound, ring or check");
        const auto e = startTune (id, side, kind, (bool) w["fresh"]);
        return e.isEmpty() ? good() : fail (e);
    }
    if (tuning) return fail ("Wait for it to finish");
    const auto key = speakerKey (id, side), name = n->strip->name;
    const auto live = n->tuning;
    const auto undoTo = [&] (const String& label, bool draftToo, const String& merge = {})
    {
        const auto it = tuned.find (key);
        const auto was = it == tuned.end() ? std::optional<Tuned>() : std::optional<Tuned> (it->second);
        addUndo (label, [this, id, key, live, was, draftToo] { putTuning (id, live); if (! draftToo) return; const juce::ScopedLock l (lock); if (was) tuned[key] = *was; else tuned.erase (key); }, merge);
    };
    const auto withBands = [&] (std::vector<tune::Band> b) { auto t = live ? std::make_shared<Tuning> (*live) : std::make_shared<Tuning>(); t->bands[side] = std::move (b); return t; };
    const auto done = [this] { dirty = true; ++rev; return good(); };

    if (what == "tuneShape")
    {
        const juce::ScopedLock l (lock);
        tuned[key].warm = (bool) w["warm"];
        if (tuned[key].noise.empty()) tuned[key].noise.assign (tune::points, -120.0f);
        suggestTone (id, side);
        return done();
    }
    if (what == "tuneOn")
    {
        undoTo ("turning " + name + "'s tuning " + ((bool) w["on"] ? "on" : "off"), false);
        auto t = live ? std::make_shared<Tuning> (*live) : std::make_shared<Tuning>();
        t->on = (bool) w["on"];
        putTuning (id, t);
        return done();
    }
    if (what == "tuneUse")
    {
        const auto it = tuned.find (key);
        if (it == tuned.end() || ! it->second.draft) return fail ("There's no suggestion waiting");
        undoTo ((bool) w["use"] ? name + "'s tuning" : "dropping a suggestion", true);
        auto t = withBands (*it->second.draft);
        t->on = true;
        { const juce::ScopedLock l (lock); it->second.draft.reset(); it->second.checked.clear(); }
        if ((bool) w["use"]) putTuning (id, t);
        return done();
    }
    if (what == "tuneClear")
    {
        undoTo ("clearing " + name + "'s tuning", true);
        { const juce::ScopedLock l (lock); tuned.erase (key); }
        putTuning (id, withBands ({}));
        return done();
    }
    if (what == "tuneBand" || what == "tuneAdd" || what == "tuneDrop")
    {
        auto bands = currentBands (id, side);
        const int k = what == "tuneAdd" ? (int) bands.size() : (int) w["n"];
        if (what == "tuneAdd") { if (k >= tune::maxBands) return fail (String (tune::maxBands) + " is the most"); bands.push_back ({}); }
        if (k < 0 || k >= (int) bands.size()) return fail ("That band's gone");
        if (what == "tuneDrop") bands.erase (bands.begin() + k);
        else
        {
            auto& b = bands[(size_t) k];
            for (auto [name_, at, lo, hi] : { std::tuple { "hz", &b.hz, 20.0f, 20000.0f }, { "db", &b.db, tune::mostDown, tune::mostUp }, { "q", &b.q, 0.3f, 20.0f } })
                if (w.hasProperty (name_)) { const double v = w[name_]; if (! std::isfinite (v)) return fail ("Not a number"); *at = juce::jlimit (lo, hi, (float) v); }
            if (w.hasProperty ("on")) b.on = (bool) w["on"];
        }
        const bool draft = tuned.count (key) && tuned[key].draft;
        undoTo (name + "'s tuning", draft, "tune " + key + String (k) + what);
        if (draft) { const juce::ScopedLock l (lock); tuned[key].draft = bands; } else putTuning (id, withBands (bands));
        { const juce::ScopedLock l (lock); if (auto it = tuned.find (key); it != tuned.end()) it->second.checked.clear(); }
        return done();
    }
    return fail ("Don't know how to: " + what);
}
