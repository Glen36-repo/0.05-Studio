// The parts of the mixer that work things out: soundcheck, Learn, Analyse, monitor mixes, big knobs, phones, recording.
#include "Mixer.h"
#include "Json.h"
#include <numeric>
using juce::String; using juce::var; using juce::Array;
using namespace json;

static constexpr double historyRate = 10;
static const std::pair<const char*, float Recipe::*> recipeKeys[] { { "me", &Recipe::me }, { "mine", &Recipe::mine }, { "singers", &Recipe::singers }, { "guitars", &Recipe::guitars }, { "low", &Recipe::low } };
static String text (const std::string& s) { return String::fromUTF8 (s.c_str(), (int) s.size()); }
static String letter (char c) { return String::charToString ((juce::juce_wchar) c); }

//================================================================ targets
// The same starting numbers as 0.05 AUTO MIX: dB against the whole band without vocals.
float Mixer::targetOf (const String& id)
{
    const auto t = targets[juce::Identifier (id)];
    if (! t.isVoid()) return (float) (double) t;
    auto s = strip (id);
    switch (s ? s->part.load() : 'o') { case 'v': return -1.5f; case 'g': return -7.5f; case 'b': return -5.5f; case 'd': return -4.5f; default: return -8.5f; }
}

void Mixer::keepTargets()
{
    if (auto* s = scene (sceneNow)) { put (*s, "targets", targets.clone()); put (*s, "learned", learned); }
    dirty = true; ++rev;
}

void Mixer::undoTargets (const String& label, const String& key)
{
    addUndo (label, [this, t = targets.clone(), l = learned] { targets = t; learned = l; keepTargets(); }, key);
}

var Mixer::tidyLearned (const var& v)
{
    auto num = [] (const var& x, double lo, double hi) { return (x.isDouble() || x.isInt() || x.isInt64()) && std::isfinite ((double) x) ? var (juce::jlimit (lo, hi, (double) x)) : var(); };
    auto was = obj ({}), mon = obj ({});
    if (auto* o = v["was"].getDynamicObject()) for (auto& p : o->getProperties()) if (const auto x = num (p.value, -60, 40); ! x.isVoid()) put (was, p.name, x);
    if (auto* o = v["mon"].getDynamicObject())
        for (auto& m : o->getProperties())
        {
            auto* all = m.value["sends"].getDynamicObject();
            if (all == nullptr) continue;
            auto sends = obj ({});
            for (auto& p : all->getProperties())
            {
                const auto send = num (p.value["send"], offDb, topDb), first = num (p.value["was"], offDb, topDb), level = num (p.value["level"], -120, 40);
                if (! send.isVoid()) put (sends, p.name, obj ({ { "send", send }, { "was", first.isVoid() ? send : first }, { "level", level } }));
            }
            if (sends.getDynamicObject()->getProperties().size() > 0) put (mon, m.name, obj ({ { "sends", sends } }));
        }
    return obj ({ { "was", was }, { "mon", mon } });
}

// Every monitor that has something in it, as it is now. A part that wasn't heard keeps what was learned before.
void Mixer::learnMonitors (juce::StringArray& names)
{
    auto next = learned.clone();
    const auto src = sources (false, 120);
    for (size_t i = 0; i < engine.graph().mixes.size(); ++i)
    {
        auto& m = *engine.graph().mixes[i].strip;
        const auto old = learned["mon"][juce::Identifier (m.id)]["sends"];
        auto sends = obj ({});
        bool any = false;
        for (auto& x : src)
        {
            const String id (x.id);
            auto s = strip (id);
            if (s == nullptr) continue;
            const float now = s->send[i].get();
            const bool off = now <= -60;
            if (x.level)
            {
                const double at = off ? (double) offDb : std::round (now * 10) / 10;
                put (sends, id, obj ({ { "send", at }, { "was", at }, { "level", std::round (*x.level * 10) / 10 } }));
                any = any || ! off;
            }
            else if (const auto was = old[juce::Identifier (id)]; was.isObject()) put (sends, id, was);
        }
        if (! any) continue;
        put (next["mon"], m.id, obj ({ { "sends", sends } }));
        names.add (m.name);
    }
    learned = next;
}

//================================================================ listening
void Mixer::takeFrames()
{
    LevelFrame f;
    const juce::ScopedLock l (lock);
    while (engine.nextFrame (f))
    {
        if (tuning) continue;                            // the test sound isn't anyone playing
        auto find = [&] (int num) { for (int i = 0; i < f.count; ++i) if (f.num[i] == num) return i; return -1; };
        const auto& inputs = engine.graph().inputs;
        // as it came, before any averaging: a howl held by a limit is steadier than any player
        int howling = -1;
        std::erase_if (raw, [&] (auto& r) { return std::none_of (inputs.begin(), inputs.end(), [&] (auto& n) { return n.strip->num == r.first; }); });
        for (auto& n : inputs)
        {
            auto& r = raw[n.strip->num];
            const int i = find (n.strip->num);
            r.push_back (i < 0 ? -120.0f : f.db[i]);
            if (r.size() > 120) r.erase (r.begin(), r.begin() + 20);
            if (howling < 0 && n.strip->mute.get() < 0.5f && levels::howl (r, 1 / juce::jmax (0.01, f.secs))) howling = n.strip->num;
        }
        // Drums and plucked notes die away between hits, so instruments are measured over 0.4 s, the way broadcast loudness is.
        for (auto& n : inputs)
            if (const int i = find (n.strip->num); i >= 0 && n.strip->part != 'v')
            {
                auto& r = recent[n.strip->num];
                r.push_back (levels::power (f.db[i]));
                if (r.size() > 8) r.pop_front();
                f.db[i] = levels::toDb (std::accumulate (r.begin(), r.end(), 0.0) / (double) r.size());
            }
        for (auto& n : inputs) { const int i = find (n.strip->num); half[n.strip->num] += i < 0 ? 0 : levels::power (f.db[i]); }
        if (++halves == 2)
        {
            size_t longest = 0;
            for (auto& [num, v] : history) longest = juce::jmax (longest, v.size());
            std::erase_if (history, [&] (auto& h) { return std::none_of (inputs.begin(), inputs.end(), [&] (auto& n) { return n.strip->num == h.first; }); });
            for (auto& n : inputs)
            {
                auto& v = history[n.strip->num];
                v.resize (longest, -120.0f);
                const int g = n.strip->part == 'v' ? 0 : n.strip->part == 'g' ? 1 : -1;
                v.push_back (levels::toDb (half[n.strip->num] / 2) + (g < 0 ? 0.0f : engine.group[g].get()));
                if (v.size() > 3600) v.erase (v.begin(), v.begin() + 600);
            }
            half.clear(); halves = 0;
            if (++historyTicks % 20 == 0)
            {
                // how far each part sits from its target, over the last 40 s
                auto o = obj ({});
                if (const auto b = balance (40); b.enough) for (auto& r : b.rows) put (o, String (r.id), std::round ((r.level - r.target) * 10) / 10);
                offTarget = o;
            }
        }

        if (guardLeft > 0)
        {
            guardLeft -= f.secs;
            for (auto& n : inputs)
            {
                const int i = find (n.strip->num);
                auto& full = fullFor[n.strip->num];
                full = i >= 0 && f.peak[i] > -2 ? full + f.secs : 0;
                if (full < 0.5 && howling != n.strip->num) continue;
                float lo, hi;
                for (auto& [at, v] : guard) if (auto* p = param (at, lo, hi)) p->set (juce::jmin (p->get(), v), 0.03f);
                guardLeft = 0;
                if (check && ! check->byStep())          // or it would only turn them up again
                    for (auto& m : check->feedback (n.strip->id.toStdString())) if (auto s = strip (m.id)) s->fader.set (m.to, 0.03f);
                note = n.strip->name + " suddenly got very loud. Feedback? The monitors that were turned up are back down.";
                ++rev;
                break;
            }
        }

        if (! check || check->state != Soundcheck::running) continue;
        std::vector<float> lev, peak;
        for (size_t k = 0; k < checkNums.size(); ++k)
        {
            const int i = find (checkNums[k]);
            const char kind = check->parts[k].kind;
            const float g = kind == 'v' ? engine.group[0].get() : kind == 'g' ? engine.group[1].get() : 0.0f;
            lev.push_back (i < 0 ? -120.0f : f.db[i] + g); peak.push_back (i < 0 ? -120.0f : f.peak[i]);
        }
        static double clock = 0;
        clock += f.secs;
        auto moves = check->frame (clock, lev, peak);
        if (howling >= 0 && check->state == Soundcheck::running)
            for (size_t k = 0; k < checkNums.size(); ++k) if (checkNums[k] == howling && ! check->parts[k].skipped) moves = check->feedback (check->parts[k].id);
        for (auto& m : moves) if (auto s = strip (m.id)) s->fader.set (juce::jlimit (offDb, topDb, m.to), m.now ? 0.03f : 0.12f);
        if (! moves.empty()) dirty = true;                // the screen gets these with the meters
        if (check->monitorsDue() && ! check->byStep()) check->monitorsFollowed (followMonitors());
        else if (check->monitorsDue())
        {
            juce::StringArray ids;
            for (auto& n : engine.graph().mixes) ids.add (n.strip->id);
            buildMixes (ids, false, true);
            check->monitorsBuilt();
        }
        if (check->state != Soundcheck::running) { dirty = true; ++rev; }
    }
}

Balance Mixer::balance (double secs)
{
    std::vector<Heard> v;
    for (auto& n : engine.graph().inputs)
    {
        auto& s = *n.strip;
        if (s.fromPc()) continue;
        auto h = history.count (s.num) ? history[s.num] : levels::Vals();
        if (const auto most = (size_t) (secs * historyRate); h.size() > most) h.erase (h.begin(), h.end() - (long) most);
        v.push_back ({ s.id.toStdString(), s.name.toStdString(), s.part.load(), targetOf (s.id), s.fader.get(), s.pan.get(), s.mute.get() > 0.5f, std::move (h) });
    }
    return analyse (std::move (v), 1 / historyRate);
}

//================================================================ the soundcheck
var Mixer::startSoundcheck (const var& w)
{
    if (! engine.isRunning()) return fail ("The sound card isn't running. Look in Setup.");
    const juce::ScopedLock l (lock);
    std::vector<Soundcheck::Part> parts;
    std::vector<std::pair<String, float>> was;
    checkNums.clear();
    for (auto& n : engine.graph().inputs)
    {
        auto& s = *n.strip;
        if (s.fromPc()) continue;
        Soundcheck::Part p;
        p.id = s.id.toStdString(); p.name = s.name.toStdString(); p.kind = s.part; p.fader = s.fader.get();
        p.skipped = s.mute.get() > 0.5f || s.in < 0;
        parts.push_back (p); checkNums.push_back (s.num);
        was.emplace_back (s.id + "/fader", s.fader.get());
    }
    if (std::all_of (parts.begin(), parts.end(), [] (auto& p) { return p.skipped; })) return fail ("Everything's muted, so there's nothing to listen to");
    const bool monitors = (bool) w["monitors"] && ! engine.graph().mixes.empty();
    if (monitors)
        for (auto* n : const_cast<Graph&> (engine.graph()).all())
            if (n->strip->kind == Strip::input) for (size_t i = 0; i < engine.graph().mixes.size(); ++i) was.emplace_back (n->strip->id + "/send/" + String (i), n->strip->send[i].get());
    followed.clear(); arrived.clear(); letGo.clear(); guard.clear(); guardLeft = 0;
    check = std::make_unique<Soundcheck> (parts, [this] (const std::string& i) { return targetOf (String (i)); }, (bool) w["steps"], monitors);
    addUndo ("the soundcheck", [this, was] { float lo, hi; for (auto& [at, v] : was) if (auto* p = param (at, lo, hi)) p->set (v, 1.0f); });
    ++rev;
    return good();
}

void Mixer::endSoundcheck (const String& why)
{
    const juce::ScopedLock l (lock);
    guardLeft = 0;
    if (check && check->state == Soundcheck::running) { check->stop (why.toStdString()); ++rev; }
}

var Mixer::soundcheckVar()
{
    if (! check) return {};
    static const char* const states[] = { "running", "locked", "stopped" };
    const auto p = check->prompt();
    Array<var> cards, steps;
    for (auto& c : check->cards()) cards.add (obj ({ { "id", String (c.id) }, { "state", String (c.state) }, { "note", text (c.note) }, { "heard", std::round (c.heard * 100) / 100 }, { "fader", tidyDb (c.fader) }, { "goal", tidyDb (c.goal) } }));
    if (check->byStep()) { int i = 0; for (auto& s : check->steps()) steps.add (obj ({ { "what", String (s.what) }, { "id", String (s.id) }, { "state", String (check->stepState (i++)) } })); }
    return obj ({ { "state", states[check->state] }, { "steps", steps }, { "byStep", check->byStep() }, { "step", check->stepNow() }, { "cards", cards },
                  { "prompt", obj ({ { "over", text (p.over) }, { "big", text (p.big) }, { "under", text (p.under) }, { "kind", letter (p.kind) } }) } });
}

//================================================================ monitors
Mixer::MixInfo& Mixer::mixInfo (const Strip& s)
{
    auto [it, fresh] = mixes.try_emplace (s.id);
    auto& m = it->second;
    if (m.key.isEmpty())
    {
        juce::Random r (juce::Random::getSystemRandom().nextInt64() ^ juce::Time::getHighResolutionTicks());
        const String from ("abcdefghjkmnpqrstuvwxyz23456789");
        for (int i = 0; i < 20; ++i) m.key << from[r.nextInt (from.length())];
    }
    if (fresh)      // a guess from the names: STEW's mix has STEW and STEW GTR in it as his own
        for (auto& n : engine.graph().inputs)
            if (n.strip->name == s.name || n.strip->name.startsWith (s.name + " ") || (s.name == "GLEN" && n.strip->part == 'b') || ((s.name == "CAL" || s.name == "CALLEN") && n.strip->part == 'd')) m.mine.add (n.strip->id);
    return m;
}

std::vector<Source> Mixer::sources (bool fromCheck, double secs)
{
    // what each part has been doing lately, or what the soundcheck set it from
    std::vector<Source> src;
    for (auto& n : engine.graph().inputs)
    {
        auto& s = *n.strip;
        if (s.fromPc()) continue;
        Source x { s.id.toStdString(), s.part.load(), false, {} };
        // while it's following the band, only what it has heard enough of this time counts, unless it was told to skip the part
        const bool following = check && fromCheck && check->state == Soundcheck::running && ! check->byStep()
                            && std::any_of (check->parts.begin(), check->parts.end(), [&] (auto& p) { return p.id == x.id && ! p.skipped; });
        if (check && fromCheck) x.level = following ? check->knownLevel (x.id) : check->levelOf (x.id);
        if (! x.level && ! following && history.count (s.num))
        {
            auto v = history[s.num];
            if (const auto most = (size_t) (secs * historyRate); v.size() > most) v.erase (v.begin(), v.end() - (long) most);
            if (s.part == 'v') { const auto h = levels::hiss (v, historyRate); levels::Vals k; for (size_t i = 0; i < v.size(); ++i) if (! h[i]) k.push_back (v[i]); v = k; }
            const float cut = levels::proper (v, s.part == 'v');
            std::erase_if (v, [&] (float d) { return d < cut; });
            if ((double) v.size() / historyRate >= 5) x.level = levels::loudness (v);
        }
        const float g = s.part == 'v' ? engine.group[0].get() : s.part == 'g' ? engine.group[1].get() : 0.0f;
        if (x.level) *x.level -= g;                      // groups don't change what the monitors get
        if (s.mute.get() > 0.5f) x.level.reset();
        src.push_back (x);
    }
    return src;
}

String Mixer::buildMixes (const juce::StringArray& ids, bool undoable, bool asLearned)
{
    const auto src = sources (true, 360);
    if (std::none_of (src.begin(), src.end(), [] (auto& s) { return s.level.has_value(); })) return "Nothing's been heard yet. Play for a bit first";
    std::vector<std::pair<String, float>> was;
    for (size_t i = 0; i < engine.graph().mixes.size(); ++i)
    {
        auto& m = *engine.graph().mixes[i].strip;
        if (! ids.contains (m.id)) continue;
        auto& info = mixInfo (m);
        for (auto& [id, to] : mixFor (m, src, asLearned))
            if (auto s = strip (id)) { was.emplace_back (s->id + "/send/" + String (i), s->send[i].get()); s->send[i].set (to, 4.0f); }
        info.built = true;
    }
    if (undoable) addUndo ("building a monitor mix", [this, was] { guardLeft = 0; float lo, hi; for (auto& [at, v] : was) if (auto* p = param (at, lo, hi)) p->set (v, 1.0f); });
    guard = was; guardLeft = 12; fullFor.clear();
    dirty = true; ++rev;
    return {};
}

// What each send of a monitor should be. One that was learned goes back to how it sounded then, and anything Learn didn't hear stays where it is.
std::vector<std::pair<std::string, float>> Mixer::mixFor (const Strip& m, std::vector<Source> src, bool asLearned)
{
    const auto& info = mixInfo (m);
    const auto mon = asLearned ? learned["mon"][juce::Identifier (m.id)] : var();
    if (! mon.isObject())
    {
        for (auto& s : src) s.mine = info.mine.contains (String (s.id));
        return monitorMix (src, info.recipe);
    }
    std::vector<std::pair<std::string, float>> sends;
    for (auto& x : src)
        if (const auto l = mon["sends"][juce::Identifier (String (x.id))]; l.isObject() && x.level)
            sends.emplace_back (x.id, learnedSend ((float) (double) l["send"], l["level"].isVoid() ? std::optional<float>() : (float) (double) l["level"], x.level));
    return sends;
}

bool Mixer::followMonitors()
{
    const auto src = sources (true, 360);
    const bool everyone = check->everyoneKnown();
    bool there = everyone, moved = false;
    for (size_t i = 0; i < engine.graph().mixes.size(); ++i)
    {
        auto& m = *engine.graph().mixes[i].strip;
        // a recipe is how loud everyone is against each other, so it needs them all
        if (! learned["mon"][juce::Identifier (m.id)].isObject() && ! everyone) continue;
        for (auto& [id, to] : mixFor (m, src, true))
        {
            auto s = strip (id);
            const String at = String (id) + "/send/" + String (i);
            if (s == nullptr || letGo.contains (at)) continue;
            const float now = s->send[i].get();
            if (const auto f = followed.find (at); f == followed.end()) { followed[at] = now; guard.emplace_back (at, now); }
            else if (std::abs (f->second - now) > 0.05f) { letGo.add (at); continue; }       // a hand on it, here, on a phone or by Claude
            const float gap = to - now;
            if (std::abs (gap) < (arrived.contains (at) ? Soundcheck::driftDb : 0.05f)) { arrived.addIfNotAlreadyThere (at); continue; }
            arrived.removeString (at);
            there = false; moved = true;
            float next = now + juce::jlimit (-Soundcheck::slowDbSecs, Soundcheck::slowDbSecs, gap), secs = 1;
            if (to <= -60) { next = offDb; secs = 4; arrived.add (at); }
            else if (gap > 20) { next = to - 6; secs = 4; }                                   // coming in from off: most of the way, then slowly
            s->send[i].set (next, secs);
            followed[at] = next;
            mixInfo (m).built = true;
        }
    }
    if (moved) { guardLeft = 12; dirty = true; if (++followTicks % 4 == 0) ++rev; }
    else if (there) ++rev;
    return there;
}

//================================================================ phones
var Mixer::phone (const String& key)
{
    const juce::ScopedLock l (lock);
    if (phonePort == 0 || key.length() < 10) return {};
    auto& g = engine.graph();
    for (size_t i = 0; i < g.mixes.size(); ++i)
    {
        auto& m = *g.mixes[i].strip;
        const auto& info = mixInfo (m);
        if (info.key != key) continue;
        Array<var> list;
        auto add = [&] (const Strip& s) { list.add (obj ({ { "id", s.id }, { "name", s.name }, { "part", letter (s.part) }, { "mine", info.mine.contains (s.id) }, { "level", tidyDb (s.send[i].get()) } })); };
        for (auto& n : g.inputs) add (*n.strip);
        for (auto& n : g.fx) if (std::any_of (n.chain.begin(), n.chain.end(), [] (auto& p) { return p->active(); })) add (*n.strip);
        return obj ({ { "who", m.name }, { "level", tidyDb (m.fader.get()) }, { "mute", m.mute.get() > 0.5f }, { "built", info.built }, { "sound", soundIsOn() }, { "sends", list }, { "id", m.id } });
    }
    return {};
}

String Mixer::phoneSet (const String& key, const var& body)
{
    const juce::ScopedLock l (lock);
    const auto me = phone (key);
    if (! me.isObject()) return "Ask Glen for a new code";
    auto& g = engine.graph();
    size_t i = 0;
    while (i < g.mixes.size() && g.mixes[i].strip->id != me["id"].toString()) ++i;
    if (i == g.mixes.size()) return "Ask Glen for a new code";
    auto ok = [] (const var& v) { return (v.isDouble() || v.isInt() || v.isInt64()) && std::isfinite ((double) v); };
    constexpr float most = 6;                            // a phone can't go to the very top
    if (auto* list = body["sends"].getArray())
        for (auto& c : *list)
            if (auto s = strip (c["id"].toString()); s && ok (c["to"]) && (s->kind == Strip::input || s->kind == Strip::fx)) s->send[i].set (juce::jlimit (offDb, most, (float) (double) c["to"]));
    auto& m = *g.mixes[i].strip;
    if (ok (body["level"])) m.fader.set (juce::jlimit (offDb, most, (float) (double) body["level"]));
    if (body["mute"].isBool()) m.mute.set ((bool) body["mute"] ? 1.0f : 0.0f);
    dirty = true; ++rev;
    if ((bool) body["auto"] && mixInfo (m).built) return buildMixes ({ m.id }, false, true);
    return {};
}

//================================================================ big knobs
var Mixer::knobsVar (const Strip& s)
{
    Array<var> a;
    const auto k = knobs.count (s.id) ? knobs[s.id] : var();
    for (int i = 0; i < 8; ++i)
    {
        auto o = nth (k, i).isObject() ? nth (k, i).clone() : obj ({ { "name", "" }, { "targets", emptyList() } });
        if (! o["targets"].isArray()) put (o, "targets", emptyList());
        put (o, "value", std::round (s.knob[i].get() * 1000) / 1000);
        a.add (o);
    }
    return a;
}

// Moves the plugin settings a knob is tied to. Message thread, as plugins want it.
void Mixer::applyKnobs()
{
    knobsWaiting = false;
    for (auto* n : const_cast<Graph&> (engine.graph()).all())
    {
        const auto& s = n->strip;
        if (! knobs.count (s->id)) continue;
        for (int i = 0; i < 8; ++i)
        {
            const float v = s->knob[i].get();
            auto [it, fresh] = knobsAt.try_emplace (s->id);
            if (fresh) it->second.fill (0.5f);
            if (juce::exactlyEqual (it->second[(size_t) i], v)) continue;
            it->second[(size_t) i] = v;
            const var k = nth (knobs[s->id], i);
            if (auto* t = k["targets"].getArray())
                for (auto& x : *t)
                {
                    const double lo = x["lo"], hi = x["hi"], to = lo + (hi - lo) * v;
                    if (x.hasProperty ("fx")) { s->fxSend[juce::jlimit (0, numFx - 1, (int) x["fx"])].set ((float) juce::jlimit ((double) offDb, (double) topDb, to)); continue; }
                    auto p = slot (x["slot"]);
                    if (p == nullptr || ! p->working()) continue;
                    if (auto* q = p->inst->getParameters()[(int) x["index"]])
                    {
                        const int moved = p->moved;
                        q->setValueNotifyingHost (juce::jlimit (0.0f, 1.0f, (float) to));
                        p->moved = moved;                // that was us, not a hand on the plugin
                        const juce::ScopedLock l (lock);
                        put (x, "now", q->getText (juce::jlimit (0.0f, 1.0f, (float) to), 24));
                    }
                }
        }
    }
    dirty = true; ++rev;
}

//================================================================ chains
Mixer::Shape Mixer::shapeOf (const String& id)
{
    Shape s;
    if (auto* n = const_cast<Graph&> (engine.graph()).find (id)) { s.chain = n->chain; s.split = n->split; for (auto& p : n->chain) s.lanes.push_back (p->lane); }
    return s;
}

void Mixer::putShape (const String& id, const Shape& s)
{
    change ({ id }, [&] (Graph& g)
    {
        auto* n = g.find (id);
        if (n == nullptr) return;
        for (auto& p : n->chain) if (std::find (s.chain.begin(), s.chain.end(), p) == s.chain.end()) closeWindow (p->id);
        for (size_t i = 0; i < s.chain.size(); ++i)
        {
            if (std::find (n->chain.begin(), n->chain.end(), s.chain[i]) == n->chain.end()) s.chain[i]->prepare (engine.rate(), engine.block());
            s.chain[i]->lane = s.lanes[i];
        }
        n->chain = s.chain; n->split = s.split;
    });
}

var Mixer::pack (const Node& n)
{
    auto v = stripVar (n, true);
    return obj ({ { "plugins", v["plugins"] }, { "split", v["split"] }, { "knobs", v["knobs"] } });
}

void Mixer::unpack (const StripPtr& s, const var& v, bool newIds, Node& n, juce::StringArray* problems)
{
    n.chain = chainFrom (v["plugins"], *s, newIds, problems);
    n.split = { (bool) v["split"]["on"], (bool) v["split"]["freq"] };
    if (! v["split"].isObject()) return;
    s->hz.set (juce::jlimit (40.0f, 8000.0f, (float) (double) v["split"]["hz"]));
    for (int i = 0; i < 2; ++i) s->lane[i].set (juce::jlimit (offDb, topDb, (float) (double) nth (v["split"]["levels"], i)));
    if (! v["knobs"].isArray()) return;
    // the knobs point at plugins by id, and the copies have new ones
    auto k = v["knobs"].clone();
    std::map<String, String> to;
    if (auto* p = v["plugins"].getArray(); p && (size_t) p->size() == n.chain.size()) for (int i = 0; i < p->size(); ++i) to[(*p)[i]["id"].toString()] = n.chain[(size_t) i]->id;
    const juce::ScopedLock l (lock);
    for (int i = 0; i < 8; ++i)
    {
        if (auto* t = nth (k, i)["targets"].getArray()) { for (auto& x : *t) if (x.hasProperty ("slot")) put (x, "slot", to.count (x["slot"].toString()) ? to[x["slot"].toString()] : String()); t->removeIf ([] (const var& x) { return x.hasProperty ("slot") && x["slot"].toString().isEmpty(); }); }
        s->knob[i].set ((float) (double) nth (k, i)["value"]);
        knobsAt[s->id][(size_t) i] = s->knob[i].get();
    }
    knobs[s->id] = k;
}

var Mixer::abFor (const Node& n)
{
    auto slots = obj ({}), k = emptyList();
    for (auto& p : n.chain) put (slots, p->id, obj ({ { "on", p->on.get() > 0.5f }, { "settings", stateOf (*p).toBase64Encoding() } }));
    for (auto& p : n.strip->knob) k.append (p.get());
    return obj ({ { "slots", slots }, { "knobs", k } });
}

//================================================================ what the screen can ask for
var Mixer::actAuto (const var& w)
{
    const String what = w["do"], id = w["id"];
    const auto done = [this] { dirty = true; ++rev; return good(); };
    const auto said = [&] (const String& e) { return e.isEmpty() ? done() : fail (e); };
    auto* node = const_cast<Graph&> (engine.graph()).find (id);

    //---------------- soundcheck
    if (what == "startCheck") return startSoundcheck (w);
    if (what == "stopCheck") { endSoundcheck(); return good(); }
    if (what == "closeCheck") { endSoundcheck(); const juce::ScopedLock l (lock); check = nullptr; return done(); }
    if (what == "check") { const juce::ScopedLock l (lock); return check ? said (text (check->press (w["button"].toString().toStdString(), id.toStdString(), (int) w["step"]))) : fail ("The soundcheck isn't running"); }
    if (what == "bringUp")
    {
        Array<var> list;
        for (auto& n : engine.graph().inputs) if (n.strip->fader.get() <= Soundcheck::downDb && ! n.strip->fromPc()) list.add (obj ({ { "at", n.strip->id + "/fader" }, { "to", -12.0 } }));
        return list.isEmpty() ? fail ("They're all up already") : said (set (list));
    }
    if (what == "target")
    {
        if (node == nullptr || node->strip->kind != Strip::input) return fail ("That's gone");
        const juce::ScopedLock l (lock);
        const auto was = learned["was"][juce::Identifier (id)];
        if ((bool) w["back"] && was.isVoid()) return fail ("Nothing's been learned for that yet");
        undoTargets ("a target", "target " + id);
        put (targets, id, (bool) w["back"] ? was : var (juce::jlimit (-20.0, 10.0, (double) w["to"])));
        keepTargets();
        return good();
    }
    if (what == "learnedSend" || what == "forgetMix")    // touching up what Learn saved for a monitor. Nothing moves until the next soundcheck
    {
        const juce::ScopedLock l (lock);
        if (node == nullptr || node->strip->kind != Strip::mix) return fail ("That mix is gone");
        auto next = learned.clone();
        auto mon = next["mon"][juce::Identifier (id)];
        if (! mon.isObject()) return fail ("Nothing's been learned for that monitor yet");
        if (what == "forgetMix")
        {
            undoTargets ("forgetting a monitor");
            next["mon"].getDynamicObject()->removeProperty (juce::Identifier (id));
        }
        else
        {
            const String ch = w["strip"];
            auto send = ch.isEmpty() ? var() : mon["sends"][juce::Identifier (ch)];
            if (! send.isObject()) return fail ("Learn didn't hear that one");
            const double to = w["to"];
            if (! (bool) w["back"] && ! std::isfinite (to)) return fail ("That isn't a level");
            undoTargets ("a learned monitor level", "learned " + id + " " + ch);
            put (send, "send", (bool) w["back"] ? send["was"] : var (to <= -60 ? (double) offDb : juce::jmin (6.0, to)));
        }
        learned = next;
        keepTargets();
        return good();
    }
    if (what == "learn" || what == "analyse")
    {
        const juce::ScopedLock l (lock);
        const auto b = balance (what == "learn" ? 120 : 300);
        if (! b.enough) return fail ("Only " + String ((int) b.seconds) + " seconds of the band playing so far. It needs 15, with faders up");
        if (what == "learn")
        {
            undoTargets ("Learn");
            juce::StringArray names, speakers;
            learned = learned.clone();
            for (auto& r : b.rows) { const auto t = std::round (r.level * 10) / 10; put (targets, String (r.id), t); put (learned["was"], String (r.id), t); names.add (String (r.name)); }
            learnMonitors (speakers);
            keepTargets();
            finds = var();
            juce::StringArray missed;
            for (auto& n : engine.graph().inputs) if (! n.strip->fromPc() && ! names.contains (n.strip->name)) missed.add (n.strip->name);
            return obj ({ { "ok", true }, { "note", "Learned " + names.joinIntoString (", ") + "." + (missed.isEmpty() ? String() : " Didn't hear " + missed.joinIntoString (", ") + ".")
                                                      + (speakers.isEmpty() ? String (engine.graph().mixes.empty() ? "" : " The monitors are empty, so there was nothing to learn there.") : " Monitors: " + speakers.joinIntoString (", ") + ".") } });
        }
        Array<var> rows, list;
        for (auto& r : b.rows) rows.add (obj ({ { "id", String (r.id) }, { "level", tidyDb (r.level) }, { "target", tidyDb (r.target) }, { "quiet", tidyDb (r.quiet) }, { "loud", tidyDb (r.loud) } }));
        for (auto& f : b.finds)
        {
            Array<var> moves, now;
            for (auto& [i, v] : f.moves) moves.add (obj ({ { "id", String (i) }, { "by", tidyDb (v) } }));
            for (auto& [i, v] : f.now) now.add (obj ({ { "id", String (i) }, { "to", std::round (v * 10) / 10 } }));
            list.add (obj ({ { "id", String (f.id) }, { "title", text (f.title) }, { "fix", text (f.fix) }, { "moves", moves }, { "now", now } }));
        }
        finds = obj ({ { "seconds", (int) b.seconds }, { "rows", rows }, { "list", list } });
        return done();
    }
    if (what == "fix" || what == "keep" || what == "clearFinds")
    {
        const juce::ScopedLock l (lock);
        if (what == "clearFinds") { finds = var(); return done(); }
        auto* list = finds["list"].getArray();
        if (list == nullptr) return fail ("Analyse again");
        for (int i = 0; i < list->size(); ++i)
        {
            const var f = (*list)[i];
            if (f["id"].toString() != id) continue;
            Array<var> moves;
            if (what == "fix") { for (auto& m : *f["moves"].getArray()) if (auto s = strip (m["id"])) moves.add (obj ({ { "at", s->id + "/fader" }, { "to", s->fader.get() + (double) m["by"] } })); if (const auto e = set (moves); e.isNotEmpty()) return fail (e); }
            else { undoTargets ("a target"); for (auto& m : *f["now"].getArray()) put (targets, m["id"].toString(), m["to"]); keepTargets(); }
            list->remove (i);
            return done();
        }
        return fail ("Analyse again");
    }

    //---------------- monitors
    if (what == "recipe" || what == "mine" || what == "buildMix" || what == "newKey")
    {
        const juce::ScopedLock l (lock);
        if (what == "buildMix")
        {
            juce::StringArray ids;
            for (auto& n : engine.graph().mixes) if (id.isEmpty() || n.strip->id == id) ids.add (n.strip->id);
            return ids.isEmpty() ? fail ("That mix is gone") : said (buildMixes (ids, true, false));
        }
        if (node == nullptr || node->strip->kind != Strip::mix) return fail ("That mix is gone");
        auto& m = mixInfo (*node->strip);
        if (what == "newKey") { m.key.clear(); mixInfo (*node->strip); return done(); }
        if (what == "mine") { const auto s = w["strip"].toString(); if (strip (s) == nullptr) return fail ("That's gone"); m.mine.removeString (s); if ((bool) w["on"]) m.mine.add (s); return done(); }
        for (auto& [k, at] : recipeKeys) if (w["key"].toString() == k) { m.recipe.*at = juce::jlimit (-30.0f, 15.0f, (float) (double) w["to"]); return done(); }
        return fail ("No such thing in the recipe");
    }
    if (what == "phones")
    {
        const int port = phones ? phones ((bool) w["on"]) : 0;
        const juce::ScopedLock l (lock);
        phonePort = port;
        ++rev;
        return (bool) w["on"] && port == 0 ? fail ("Couldn't open a way in for phones") : good();
    }

    //---------------- splits, A and B, big knobs
    if (what == "split")
    {
        if (node == nullptr) return fail ("That's gone");
        const auto was = shapeOf (id);
        change ({ id }, [&] (Graph& g)
        {
            auto* n = g.find (id);
            n->split = { (bool) w["on"], (bool) w["freq"] };
            if (! n->split.on) for (auto& p : n->chain) p->lane = 0;
        });
        addUndo ("the split", [this, was, id] { putShape (id, was); });
        return done();
    }
    if (what == "ab")
    {
        if (node == nullptr) return fail ("That's gone");
        const bool toB = ab.count (id) == 0 || ab[id]["now"].toString() == "A";
        auto both = ab.count (id) ? ab[id].clone() : obj ({});
        const auto mine = abFor (*node);
        put (both, toB ? "A" : "B", mine);
        const auto other = both[toB ? "B" : "A"];
        if (other.isObject())
        {
            for (auto& p : node->chain)
            {
                const auto x = other["slots"][juce::Identifier (p->id)];
                if (! x.isObject()) continue;
                p->on.set ((bool) x["on"] ? 1.0f : 0.0f);
                if (stateOf (*p).toBase64Encoding() == x["settings"].toString()) continue;
                juce::MemoryBlock m;
                m.fromBase64Encoding (x["settings"].toString());
                putState (p, *node->strip, m);
            }
            for (int i = 0; i < 8; ++i) { node->strip->knob[i].set ((float) (double) nth (other["knobs"], i)); knobsAt[id][(size_t) i] = node->strip->knob[i].get(); }
        }
        put (both, "now", toB ? "B" : "A");
        const juce::ScopedLock l (lock);
        ab[id] = both;
        return done();
    }
    if (what == "lastMoved")            // the setting Glen just moved in a plugin's own window, to put on a knob
    {
        if (node == nullptr) return fail ("That's gone");
        if ((bool) w["clear"]) { for (auto& p : node->chain) p->moved = -1; return good(); }
        for (auto& p : node->chain)
            if (const int i = p->moved; i >= 0 && p->working())
                if (auto* q = p->inst->getParameters()[i])
                    return obj ({ { "ok", true }, { "slot", p->id }, { "plugin", p->desc.name }, { "index", i }, { "param", q->getName (40) }, { "value", q->getValue() }, { "text", (q->getCurrentValueAsText() + " " + q->getLabel()).trim() } });
        return obj ({ { "ok", true } });
    }
    if (what == "setKnob")
    {
        const int i = w["n"];
        if (node == nullptr || i < 0 || i > 7) return fail ("That's gone");
        Array<var> list;
        if (auto* t = w["targets"].getArray())
            for (auto& x : *t)
            {
                if (list.size() >= 8) break;
                const double lo = x["lo"], hi = x["hi"];
                if (! std::isfinite (lo) || ! std::isfinite (hi)) return fail ("Not a number");
                if (x.hasProperty ("fx")) { list.add (obj ({ { "fx", juce::jlimit (0, numFx - 1, (int) x["fx"]) }, { "param", x["param"] }, { "lo", juce::jlimit (-60.0, 10.0, lo) }, { "hi", juce::jlimit (-60.0, 10.0, hi) } })); continue; }
                auto p = slot (x["slot"].toString());
                auto* q = p && p->working() ? p->inst->getParameters()[(int) x["index"]] : nullptr;
                if (q == nullptr) return fail ("That plugin's gone");
                list.add (obj ({ { "slot", p->id }, { "plugin", p->desc.name }, { "index", (int) x["index"] }, { "param", q->getName (40) }, { "lo", juce::jlimit (0.0, 1.0, lo) }, { "hi", juce::jlimit (0.0, 1.0, hi) },
                                 { "loText", q->getText ((float) lo, 24) }, { "hiText", q->getText ((float) hi, 24) }, { "now", q->getCurrentValueAsText() } }));
            }
        const auto was = knobs.count (id) ? knobs[id].clone() : var();
        {
            const juce::ScopedLock l (lock);
            auto all = knobsVar (*node->strip);
            all.getArray()->set (i, obj ({ { "name", w["name"].toString().trim().substring (0, 12) }, { "targets", list } }));
            knobs[id] = all;
            knobsAt[id][(size_t) i] = -1;                // so it takes hold now
        }
        applyKnobs();
        addUndo ("a big knob", [this, was, id] { const juce::ScopedLock l (lock); if (was.isArray()) knobs[id] = was; else knobs.erase (id); });
        return done();
    }

    //---------------- recording
    if (what == "record")
    {
        if (! (bool) w["on"]) { tape.stopRecording(); return done(); }
        if (! engine.isRunning()) return fail ("The sound card isn't running. Look in Setup.");
        std::vector<Tape::Track> t;
        if (tapeInputs) for (auto& n : engine.graph().inputs) if (n.strip->in >= 0 && ! n.strip->fromPc()) t.push_back ({ n.strip->id, n.strip->name, n.strip->in, n.strip->stereo });
        return said (tape.record (w["name"].toString().trim().substring (0, 40), t, tapeMain, engine.rate()));
    }
    if (what == "play")
    {
        if (! engine.isRunning()) return fail ("The sound card isn't running. Look in Setup.");
        std::map<String, int> patch;
        for (auto& n : engine.graph().inputs) patch[n.strip->id] = n.strip->fromPc() ? -1 : n.strip->in.load();
        return said (tape.play (id, patch, engine.rate(), engine.block()));
    }
    if (what == "stopPlay") { tape.stopPlaying(); return done(); }
    if (what == "seek") { tape.seek ((double) w["to"]); return done(); }
    if (what == "deleteTake") return said (tape.remove (id));
    if (what == "taping")                                // what RECORD records, and where to
    {
        if (tape.recording()) return fail ("Stop recording first");
        if (host && (w.hasProperty ("inputs") || w.hasProperty ("main"))) return fail ("The Plugin Host records what comes in, and that's all");
        const bool in = w.hasProperty ("inputs") ? (bool) w["inputs"] : tapeInputs, main = w.hasProperty ("main") ? (bool) w["main"] : tapeMain;
        if (! in && ! main) return fail ("It has to record something: the inputs, the main output or both");
        if (w.hasProperty ("folder"))
        {
            const String f = w["folder"].toString().trim();
            if (! juce::File::isAbsolutePath (f)) return fail ("Give the whole path, like D:\\Band recordings");
            if (const auto e = tape.keepIn (juce::File (f)); e.isNotEmpty()) return fail (e);
        }
        { const juce::ScopedLock l (lock); tapeInputs = in; tapeMain = main; }
        return done();
    }
    if (what == "pickTakes")                             // Windows' own window for picking a folder
    {
        if (tape.recording() || tape.playing()) return fail ("Stop it first");
        picking = std::make_unique<juce::FileChooser> ("Where should recordings go?", tape.where(), "", true, false, juce::TopLevelWindow::getActiveTopLevelWindow());
        picking->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories, [this] (const juce::FileChooser& c)
        {
            if (c.getResult() == juce::File()) return;
            const auto e = tape.keepIn (c.getResult());
            const juce::ScopedLock l (lock);
            if (e.isNotEmpty()) note = e + ".";
            dirty = true; ++rev;
        });
        return good();
    }
    if (what == "showTakes") { const auto f = tape.where(); if (! f.isDirectory() && f.createDirectory().failed()) return fail ("That folder isn't there"); f.revealToUser(); return good(); }
    return {};
}
