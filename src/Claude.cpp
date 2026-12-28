// What Claude may do to the mix, by name, with its limits. Everything here is on the message thread.
// Glen, 26/12/2026: everything on the screen, the sound and output limits included. Not here on purpose: Lock and Setup's switch, which
// are how Glen stops Claude, and the phones' keys.
#include "Mixer.h"
#include "Json.h"
using juce::String; using juce::var; using juce::Array;
using namespace json;

static bool matches (const String& text, const String& search)
{
    for (auto& w : juce::StringArray::fromTokens (search, " ,", "")) if (w.isNotEmpty() && ! text.containsIgnoreCase (w)) return false;
    return true;
}
static String db (double v) { return v <= -99.5 ? String ("off") : (v > 0 ? "+" : "") + String (v, 1) + " dB"; }

// The settings worth showing: hosts also get thousands of MIDI ones that do nothing here.
static bool worthShowing (const juce::AudioProcessorParameter& p) { return p.isAutomatable() && ! p.getName (60).startsWithIgnoreCase ("MIDI CC") && p.getName (60).isNotEmpty(); }

var Mixer::plugSettings (const var& w)
{
    auto p = slot (w["id"].toString());
    if (p == nullptr || ! p->working()) return fail ("That plugin isn't working");
    auto& all = p->inst->getParameters();
    Array<var> out;
    auto add = [&] (juce::AudioProcessorParameter* q)
    {
        const int steps = q->isDiscrete() ? q->getNumSteps() : 0;
        out.add (obj ({ { "index", q->getParameterIndex() }, { "name", q->getName (40) }, { "value", std::round (q->getValue() * 10000) / 10000 }, { "text", (q->getCurrentValueAsText() + " " + q->getLabel()).trim() }, { "steps", steps > 1 && steps < 200 ? steps : 0 } }));
    };
    if (auto* want = w["want"].getArray()) { for (auto& i : *want) if (auto* q = all[(int) i]; q != nullptr && out.size() < 24) add (q); }
    else for (auto* q : all) if (worthShowing (*q) && out.size() < 500) add (q);
    return obj ({ { "ok", true }, { "id", p->id }, { "plugin", p->desc.name }, { "settings", out } });
}

var Mixer::turnSetting (const var& w)
{
    auto p = slot (w["id"].toString());
    if (p == nullptr || ! p->working()) return fail ("That plugin isn't working");
    const int i = w["index"];
    auto* q = p->inst->getParameters()[i];
    if (q == nullptr || ! w["index"].isInt() || ! worthShowing (*q)) return fail ("No such setting");
    const int steps = q->isDiscrete() ? q->getNumSteps() : 0;
    const double to = w.hasProperty ("to") ? (double) w["to"] : q->getValue() + (double) w["by"] * (steps > 1 && steps < 200 ? 1.0 / (steps - 1) : 0.02);
    if (! std::isfinite (to)) return fail ("Not a number");
    const float was = q->getValue();
    q->beginChangeGesture(); q->setValueNotifyingHost (juce::jlimit (0.0f, 1.0f, (float) to)); q->endChangeGesture();
    addUndo (p->desc.name + " " + q->getName (40), [this, id = p->id, i, was] { if (auto s = slot (id); s && s->working()) if (auto* x = s->inst->getParameters()[i]) x->setValueNotifyingHost (was); }, "tablet/" + p->id + "/" + String (i));
    dirty = true; ++rev;
    return obj ({ { "ok", true }, { "value", q->getValue() }, { "text", (q->getCurrentValueAsText() + " " + q->getLabel()).trim() } });
}

var Mixer::claude (const var& request)
{
    const String tool = request["tool"];
    const var w = request["with"];
    auto& g = const_cast<Graph&> (engine.graph());
    auto say = [] (const var& v) { return obj ({ { "ok", true }, { "answer", v } }); };

    //---------------- finding things by the names on the screen
    juce::StringArray channelNames, mixNames;
    for (auto* n : g.all()) (n->strip->kind == Strip::mix ? mixNames : channelNames).add (n->strip->name);
    auto named = [] (const Node& n, const String& name) { return n.strip->id == name || n.strip->name.equalsIgnoreCase (name.trim()); };
    auto channel = [&] (const String& name) -> Node* { for (auto* n : g.all()) if (n->strip->kind != Strip::mix && named (*n, name)) return n; return nullptr; };
    auto monitor = [&] (const String& name) { for (size_t i = 0; i < g.mixes.size(); ++i) if (named (g.mixes[i], name)) return (int) i; return -1; };
    auto noChannel = [&] (const String& name) { return fail ("No channel called " + name + ". There's " + channelNames.joinIntoString (", ")); };
    auto noMonitor = [&] (const String& name) { return fail ("No monitor mix called " + name + ". There's " + mixNames.joinIntoString (", ")); };
    auto sceneId = [&] (const String& name) { for (auto& s : *scenes.getArray()) if (s["name"].toString().equalsIgnoreCase (name.trim()) || s["id"].toString() == name) return s["id"].toString(); return String(); };
    auto noScene = [&] (const String& name) { juce::StringArray a; for (auto& s : *scenes.getArray()) a.add (s["name"]); return fail ("No scene called " + name + ". There's " + (a.isEmpty() ? String ("none saved") : a.joinIntoString (", "))); };

    //---------------- looking
    if (tool == "get_mix")
    {
        const auto s = state();
        auto strips = [&] (const var& list)
        {
            Array<var> out;
            for (auto& x : *list.getArray())
            {
                Array<var> plugs, big;
                for (auto& p : *x["plugins"].getArray()) plugs.add (obj ({ { "id", p["id"] }, { "name", p["name"] }, { "maker", p["maker"] }, { "on", p["on"] }, { "problem", p["fault"] }, { "adds_ms", p["ms"] } }));
                for (auto& k : *x["knobs"].getArray()) if (! k["targets"].getArray()->isEmpty()) big.add (obj ({ { "name", k["name"] }, { "at", k["value"] } }));
                auto o = obj ({ { "name", x["name"] }, { "fader_db", x["fader"] }, { "muted", x["mute"] }, { "plugins", plugs }, { "plugins_all_off", x["dry"] }, { "delay_ms", x["ms"] }, { "big_knobs", big } });
                if (x.hasProperty ("target")) { put (o, "target_db", x["target"]); put (o, "trim_db", x["trim"]); auto fx = obj ({}); for (size_t i = 0; i < g.fx.size(); ++i) put (fx, g.fx[i].strip->name, nth (x["fx"], (int) i)); put (o, "fx_sends_db", fx); }
                if (channel (x["id"]) != nullptr && x["id"].toString() != "main") put (o, "pan", x["pan"]);
                if (x["split"]["on"]) put (o, "split", x["split"]["freq"] ? "by frequency" : "side by side");
                out.add (o);
            }
            return var (out);
        };
        auto groups = obj ({});
        for (auto& x : *s["groups"].getArray()) put (groups, x["name"].toString(), x["level"]);
        Array<var> names; String now;
        for (auto& x : *s["scenes"].getArray()) { names.add (x["name"]); if (x["id"] == s["sceneNow"]) now = x["name"]; }
        return say (obj ({ { "sound_is_on", s["sound"] }, { "channels", strips (s["inputs"]) }, { "fx_returns", strips (s["fx"]) }, { "main", nth (strips (Array<var> { s["main"] }), 0) }, { "monitor_mixes", strips (s["mixes"]) },
                           { "groups_db", groups }, { "scenes", names }, { "scene_in_use", now }, { "sound_card", s["card"]["name"] }, { "sound_card_ms", (double) s["card"]["inMs"] + (double) s["card"]["outMs"] },
                           { "soundcheck_running", check != nullptr && check->state == Soundcheck::running }, { "recording", tape.recording() }, { "you_can_change_things", claudeMay && ! locked }, { "message", s["note"] } }));
    }
    if (tool == "get_monitors")
    {
        Array<var> out;
        for (size_t i = 0; i < g.mixes.size(); ++i)
        {
            auto& m = *g.mixes[i].strip;
            const auto& info = mixInfo (m);
            auto sends = obj ({});
            Array<var> own;
            const auto mon = learned["mon"][juce::Identifier (m.id)]["sends"];
            auto kept = mon.isObject() ? obj ({}) : var();
            for (auto& n : g.inputs) if (const auto x = mon[juce::Identifier (n.strip->id)]; x.isObject()) put (kept, n.strip->name, x["send"]);
            for (auto* n : g.all()) if (n->strip->kind == Strip::input || n->strip->kind == Strip::fx) { put (sends, n->strip->name, tidyDb (n->strip->send[i].get())); if (info.mine.contains (n->strip->id)) own.add (n->strip->name); }
            out.add (obj ({ { "name", m.name }, { "speaker_db", tidyDb (m.fader.get()) }, { "muted", m.mute.get() > 0.5f }, { "sends_db", sends }, { "their_own", own }, { "learned_sends_db", kept },
                            { "recipe", obj ({ { "me", info.recipe.me }, { "mine", info.recipe.mine }, { "singers", info.recipe.singers }, { "guitars", info.recipe.guitars }, { "low", info.recipe.low } }) } }));
        }
        return say (out);
    }
    if (tool == "find_plugins")
    {
        Array<var> out;
        const auto all = plugins.toVar();
        for (auto& p : *all["list"].getArray()) if (matches (p["name"].toString() + " " + p["maker"].toString() + " " + p["kind"].toString(), w["search"])) { if (out.size() < 80) out.add (obj ({ { "name", p["name"] }, { "maker", p["maker"] }, { "kind", p["kind"] } })); else return say (obj ({ { "plugins", out }, { "more", "Search for something narrower to see the rest" } })); }
        return say (obj ({ { "plugins", out } }));
    }
    if (tool == "preview_scene") { const auto id = sceneId (w["scene"]); if (id.isEmpty()) return noScene (w["scene"]); return say (sceneMoves (*scene (id), false)); }
    if (tool == "analyse")
    {
        const juce::ScopedLock l (lock);
        const auto b = balance (300);
        if (! b.enough) return fail ("Only " + String ((int) b.seconds) + " seconds of the band playing so far. It needs 15, with faders up");
        Array<var> rows, notes;
        for (auto& r : b.rows) { auto o = obj ({ { "name", String (r.name) }, { "level_db", tidyDb (r.level) }, { "target_db", tidyDb (r.target) } }); if (r.kind == 'v') { put (o, "quiet_lines_db", tidyDb (r.quiet)); put (o, "loud_lines_db", tidyDb (r.loud)); } rows.add (o); }
        for (auto& f : b.finds) notes.add (String::fromUTF8 (f.title.c_str()) + ". " + String::fromUTF8 (f.fix.c_str()));
        return say (obj ({ { "seconds_heard", (int) b.seconds }, { "parts", rows }, { "to_check", notes } }));
    }
    Node* home = nullptr;
    auto plug = w.hasProperty ("plugin") ? slot (w["plugin"].toString(), &home) : nullptr;
    if (tool == "get_plugin_settings")
    {
        if (plug == nullptr) return fail ("No plugin with that id. get_mix has them");
        if (! plug->working()) return fail (plug->desc.name + " isn't working");
        Array<var> out;
        int seen = 0, from = juce::jmax (0, (int) w["from"]);
        for (auto* p : plug->inst->getParameters())
            if (worthShowing (*p) && matches (p->getName (60), w["search"]) && seen++ >= from && out.size() < 60)
                out.add (obj ({ { "name", p->getName (60) }, { "shows", (p->getCurrentValueAsText() + " " + p->getLabel()).trim() }, { "value", std::round (p->getValue() * 1000) / 1000 } }));
        return say (obj ({ { "plugin", plug->desc.name }, { "on", home->strip->name }, { "settings", out }, { "how_many_match", seen } }));
    }

    if (tool == "get_tuning")
    {
        const String name = w["speaker"];
        const int m = monitor (name);
        auto* n = m >= 0 ? &g.mixes[(size_t) m] : name.equalsIgnoreCase (g.main.strip->name) ? &g.main : nullptr;
        if (n == nullptr) return noMonitor (name);
        const bool right = n->strip->kind == Strip::main && w["side"].toString() == "right";
        auto o = seeTune (n->strip->id, right ? 1 : 0);
        for (auto* k : { "level", "after", "want", "checked", "eq" })      // a point every third of an octave is plenty to read
            if (auto* a = o[k].getArray()) { auto few = obj ({}); for (int i = 0; i < a->size(); i += 8) put (few, String (juce::roundToInt (tune::hzAt (i))), (*a)[i]); put (o, k, few); }
        o.getDynamicObject()->removeProperty ("ok");
        put (o, "running", tuneProgress()); put (o, "last_result", tuneSaid); put (o, "mic_input", tuneMic); put (o, "mic_file", tuneMicCurve.empty() ? String() : tuneMicName);
        return say (o);
    }

    if (tool == "get_setup")
    {
        const auto s = state();
        auto some = [] (const var& x, std::initializer_list<const char*> keys) { auto o = obj ({}); for (auto* k : keys) if (x.hasProperty (k)) put (o, k, x[k]); return o; };
        auto every = [&] (const var& list, std::initializer_list<const char*> keys) { Array<var> a; if (auto* l = list.getArray()) for (auto& x : *l) a.add (some (x, keys)); return var (a); };
        const auto shape = { "id", "name", "part", "in", "stereo", "solo", "split", "knobs" };
        const auto speaker = { "id", "name", "out", "ceiling", "split", "knobs", "mine" };
        return say (obj ({ { "sound_is_on", s["sound"] }, { "sound_card", s["card"] }, { "channels", every (s["inputs"], shape) }, { "fx_returns", every (s["fx"], shape) }, { "main", some (s["main"], speaker) }, { "monitor_mixes", every (s["mixes"], speaker) },
                           { "pc_sound", s["pc"] }, { "solo_output", s["soloOut"] }, { "tempo", s["bpm"] }, { "scenes", s["scenes"] }, { "saved_chains", s["chains"] }, { "recordings", s["tape"] }, { "recording_setup", s["taping"] }, { "phones_on", (int) s["phones"] > 0 }, { "opens_with_windows", s["startsUp"] }, { "finding_plugins", s["plugins"] },
                           { "undo_would_undo", s["undo"] }, { "note", "in and out count from 0, so input 1 is 0. -1 is none, and input 100 is the PC's own sound, like Spotify. A stereo channel, Main and a pair use the next one too" } }));
    }

    //---------------- stopping is always allowed
    if (tool == "stop_sound") { act (obj ({ { "do", "stop" } })); tell ("turned the sound off"); return say ("The sound is off"); }

    //---------------- changing
    if (! claudeMay) return fail ("Glen has set Claude to look only, in Setup");
    if (locked) return fail ("The mixer is locked. Glen can unlock it at the top right");
    const bool checking = check != nullptr && check->state == Soundcheck::running;
    if (checking && tool != "soundcheck" && tool != "record" && ! (tool == "do_action" && w["action"].toString() == "check")) return fail ("A soundcheck is running. Wait for it to finish, or stop it");
    // ---- louder, with the sound on (Glen, 26/12/2026: nothing is refused, as it's only ever the rehearsal room)
    // set_mix: 6 dB in any ten seconds for each way to a speaker, so a channel, its group and Main share one allowance.
    // Unmuting, Undo and a scene fade up instead of jumping. Plugins and big knobs have no limit.
    constexpr float allowance = 6, freeBelow = -26;      // from off, a level comes in at -20
    const auto clock = juce::Time::getMillisecondCounter();
    std::erase_if (claudeRises, [&] (auto& r) { return clock - r.when > 10000; });
    std::vector<Rise> fresh;                             // this call's, kept once it has worked
    auto rose = [&] (const String& at) { float sum = 0; for (auto* l : { &claudeRises, &fresh }) for (auto& r : *l) if (r.at == at) sum += r.db; return sum; };
    auto groupOf = [] (const Strip& s) { const char p = s.part; return p == 'v' ? String ("group/0") : p == 'g' ? String ("group/1") : p == 'f' ? String ("group/2") : String(); };
    auto own = [&] (const Strip& s) { return rose (s.id + "/trim") + rose (s.id + "/fader") + (groupOf (s).isEmpty() ? 0.0f : rose (groupOf (s))); };
    auto used = [&] (const String& at)
    {
        const auto p = juce::StringArray::fromTokens (at, "/", "");
        const float main = rose ("main/fader");
        float most = 0;
        if (p[0] == "group") { for (auto* l : { &g.inputs, &g.fx }) for (auto& n : *l) if (groupOf (*n.strip) == at) most = juce::jmax (most, rose (n.strip->id + "/trim") + rose (n.strip->id + "/fader")); return rose (at) + main + most; }
        const auto s = strip (p[0]);
        if (s == nullptr) return rose (at);
        if (s->kind == Strip::main) { for (auto* l : { &g.inputs, &g.fx }) for (auto& n : *l) most = juce::jmax (most, own (*n.strip)); return rose (at) + most; }
        if (s->kind == Strip::mix)
        {
            for (size_t i = 0; i < g.mixes.size(); ++i)
                if (g.mixes[i].strip == s) for (auto* l : { &g.inputs, &g.fx }) for (auto& n : *l) most = juce::jmax (most, rose (n.strip->id + "/send/" + String ((int) i)) + rose (n.strip->id + "/trim"));
            return rose (at) + most;
        }
        const int i = p[2].getIntValue();
        if (p[1] == "lane") return rose (at) + own (*s) + main;
        if (p[1] == "send") return rose (at) + rose (s->id + "/trim") + (i >= 0 && i < (int) g.mixes.size() ? rose (g.mixes[(size_t) i].strip->id + "/fader") : 0.0f);
        if (p[1] == "fx") return rose (at) + own (*s) + main + (i >= 0 && i < (int) g.fx.size() ? rose (g.fx[(size_t) i].strip->id + "/fader") + rose ("group/2") : 0.0f);
        if (s->kind == Strip::fx) for (size_t f = 0; f < g.fx.size(); ++f) if (g.fx[f].strip == s) for (auto& n : g.inputs) most = juce::jmax (most, rose (n.strip->id + "/fx/" + String ((int) f)));
        return own (*s) + main + most;
    };

    // Everything that sets how loud something is, as it stands now.
    struct Was { StripPtr strip; Param* p; float v; bool mute; };
    auto levelsNow = [&]
    {
        std::vector<Was> v;
        for (auto* n : const_cast<Graph&> (engine.graph()).all())
        {
            auto& s = n->strip;
            v.push_back ({ s, &s->fader, s->fader.get(), false }); v.push_back ({ s, &s->trim, s->trim.get(), false }); v.push_back ({ s, &s->mute, s->mute.get(), true });
            for (auto& x : s->send) v.push_back ({ s, &x, x.get(), false });
            for (auto& x : s->fxSend) v.push_back ({ s, &x, x.get(), false });
        }
        for (auto& x : engine.group) v.push_back ({ nullptr, &x, x.get(), false });
        return v;
    };
    // After an Undo or a scene: what came up a long way, or came back from mute, is slowed to a fade.
    auto soften = [&] (const std::vector<Was>& was)
    {
        int n = 0;
        if (soundIsOn())
            for (auto& w : was)
            {
                const float now = w.p->get();
                if (w.mute) { if (w.v > 0.5f && now < 0.5f) { w.p->set (now, 4.0f); ++n; } }
                else if (now > juce::jmax (w.v, freeBelow) + allowance) { w.p->set (now, 10.0f, juce::jmax (w.v, -40.0f)); ++n; }
            }
        return n == 0 ? String() : ". " + String (n) + (n == 1 ? " level is" : " levels are") + " fading up over a few seconds, as the sound is on";
    };
    auto pass = [&] (const var& a, const String& did) { if (! (bool) a["ok"]) return a; tell (did); return say (did + (a["note"].toString().isNotEmpty() ? ". " + a["note"].toString() : String())); };

    if (tool == "set_mix")
    {
        auto* list = w["changes"].getArray();
        if (list == nullptr || list->isEmpty()) return fail ("Nothing to change");
        Array<var> moves, did;
        juce::StringArray short_;
        std::map<String, float> after;
        for (auto& c : *list)
        {
            const String name = c["channel"], control = c["control"].toString().trim().toLowerCase();
            String at, label;
            auto* n = channel (name);
            const int own = monitor (name);
            if (n == nullptr)
            {
                int group = -1;
                for (int i = 0; i < numGroups; ++i) if (juce::StringArray { "vocals", "guitars", "fx" }[i].equalsIgnoreCase (name.trim())) group = i;
                if (group >= 0 && control == "fader") at = "group/" + String (group);
                else if (own < 0) return noChannel (name);
            }
            if (at.isEmpty())
            {
                const auto id = n ? n->strip->id : g.mixes[(size_t) own].strip->id;
                if (control == "fader" || control == "mute" || control == "pan" || control == "trim") at = id + "/" + control;
                else if (control == "solo") at = id + "/solo";
                else if (control == "plugins off") at = id + "/dry";
                else if (control == "split a" || control == "split b") at = id + "/lane/" + (control == "split a" ? "0" : "1");
                else if (control == "split hz") at = id + "/hz";
                else if (control == "limit") at = (own >= 0 && (n == nullptr || n->strip->kind != Strip::main) ? g.mixes[(size_t) own].strip->id : id) + "/ceiling";
                else if (control == "speaker" && own >= 0) at = g.mixes[(size_t) own].strip->id + "/fader";
                else if (control == "speaker mute" && own >= 0) at = g.mixes[(size_t) own].strip->id + "/mute";
                else if (control == "monitor" && n) { const int m = monitor (c["monitor"]); if (m < 0) return noMonitor (c["monitor"]); at = id + "/send/" + String (m); label = " in " + g.mixes[(size_t) m].strip->name + "'s speaker"; }
                else for (size_t f = 0; f < g.fx.size(); ++f) if (n && g.fx[f].strip->name.equalsIgnoreCase (control)) { at = id + "/fx/" + String ((int) f); label = " to " + g.fx[f].strip->name; }
            }
            float lo, hi;
            auto* p = at.isEmpty() ? nullptr : param (at, lo, hi);
            if (p == nullptr) return fail (name + " has no " + control);
            const var v = c["to"];
            const bool isMute = at.endsWith ("/mute"), isSwitch = isMute || at.endsWith ("/solo") || at.endsWith ("/dry"), isLevel = lo < -90 || at.endsWith ("/trim");
            if (! (v.isDouble() || v.isInt() || v.isInt64() || (isSwitch && v.isBool())) || ! std::isfinite ((double) v)) return fail ("Give " + control + " a number" + (isSwitch ? " or true or false" : ""));
            const float now = after.count (at) ? after[at] : p->get();
            float to = juce::jlimit (lo, isLevel ? 6.0f : hi, isSwitch ? ((bool) v ? 1.0f : 0.0f) : (float) (double) v);
            String note;
            float glide = 0.6f;
            if (isLevel && to > now && soundIsOn())
            {
                // 6 dB in any ten seconds, however many times or ways it's asked
                const float base = at.endsWith ("/trim") ? now : juce::jmax (now, freeBelow);
                const float most = juce::jmax (now, base + juce::jmax (0.0f, allowance - used (at)));
                if (to > most) { to = most; note = "Held at " + db (to) + ". 6 dB louder is the most in 10 seconds while the sound is on"; }
                if (to > base) fresh.push_back ({ at, to - base, clock });
            }
            if (isMute && to < 0.5f && now > 0.5f && soundIsOn()) { glide = 4.0f; note = "It's fading in over 4 seconds, as the sound is on"; }
            after[at] = to;
            moves.add (obj ({ { "at", at }, { "to", to }, { "glide", glide } }));
            const auto target = strip (at.upToFirstOccurrenceOf ("/", false, false));
            const auto who = target == nullptr ? name + " group" : target->kind == Strip::mix ? target->name + "'s speaker" : target->name;
            const auto text = who + label + (isMute ? (to > 0.5f ? " muted" : " unmuted") : isSwitch ? " " + control + (to > 0.5f ? " on" : " off") : at.endsWith ("/hz") ? " split at " + String (juce::roundToInt (to)) + " Hz" : at.endsWith ("/pan") ? " pan " + String (now, 2) + " to " + String (to, 2) : (at.endsWith ("/trim") ? String (" trim ") : at.endsWith ("/ceiling") ? String (" limit ") : at.contains ("/lane/") ? " " + control + " " : String (" ")) + db (now) + " to " + db (to));
            short_.add (text);
            did.add (note.isEmpty() ? text : text + ". " + note);
        }
        if (const auto e = set (moves, 0.6f); e.isNotEmpty()) return fail (e);
        claudeRises.insert (claudeRises.end(), fresh.begin(), fresh.end());
        tell (short_.size() > 3 ? "moved " + String (short_.size()) + " things" : short_.joinIntoString (", "));
        return say (did);
    }
    if (tool == "set_plugin_settings")
    {
        if (plug == nullptr) return fail ("No plugin with that id. get_mix has them");
        if (! plug->working()) return fail (plug->desc.name + " isn't working");
        auto* list = w["settings"].getArray();
        if (list == nullptr || list->isEmpty()) return fail ("Nothing to change");
        std::vector<std::pair<juce::AudioProcessorParameter*, float>> todo;
        for (auto& c : *list)
        {
            juce::AudioProcessorParameter* q = nullptr;
            for (auto* p : plug->inst->getParameters()) if (q == nullptr && worthShowing (*p) && p->getName (60).equalsIgnoreCase (c["name"].toString().trim())) q = p;
            if (q == nullptr) return fail (plug->desc.name + " has no setting called " + c["name"].toString() + ". Nothing was changed");
            const var v = c["to"];
            float to;
            if (v.isString()) to = q->getValueForText (v.toString().trim());
            else if (v.isBool()) to = (bool) v ? 1.0f : 0.0f;
            else if (v.isDouble() || v.isInt() || v.isInt64()) { to = (float) (double) v; if (to < 0 || to > 1) return fail ("A plain number is from 0 to 1. For " + q->getName (60) + " give text like it shows: " + q->getCurrentValueAsText() + ". Nothing was changed"); }
            else return fail ("Give " + q->getName (60) + " text or a number");
            if (! std::isfinite (to)) return fail ("Couldn't read that for " + q->getName (60));
            todo.emplace_back (q, juce::jlimit (0.0f, 1.0f, to));
        }
        std::vector<std::pair<int, float>> was;
        Array<var> did;
        juce::StringArray short_;
        for (auto& [q, to] : todo)
        {
            const auto before = (q->getCurrentValueAsText() + " " + q->getLabel()).trim();
            was.emplace_back (q->getParameterIndex(), q->getValue());
            q->beginChangeGesture(); q->setValueNotifyingHost (to); q->endChangeGesture();
            const auto now = (q->getText (to, 40) + " " + q->getLabel()).trim();
            did.add (obj ({ { "name", q->getName (60) }, { "was", before }, { "now", now } }));
            short_.add (q->getName (60) + " " + before + " to " + now);
        }
        addUndo (plug->desc.name + " settings", [this, id = plug->id, was] { if (auto s = slot (id); s && s->working()) for (auto& [i, v] : was) if (auto* q = s->inst->getParameters()[i]) q->setValueNotifyingHost (v); });
        dirty = true; ++rev;
        tell (plug->desc.name + " on " + home->strip->name + ": " + (short_.size() > 2 ? String (short_.size()) + " settings" : short_.joinIntoString (", ")));
        return say (did);
    }
    if (tool == "switch_plugin")
    {
        if (plug == nullptr) return fail ("No plugin with that id. get_mix has them");
        const auto name = plug->desc.name + " on " + home->strip->name, to = w["to"].toString();
        if (to == "remove") return pass (act (obj ({ { "do", "removePlugin" }, { "id", plug->id } })), "took out " + name);
        if (to != "on" && to != "off") return fail ("on, off or remove");
        if (const auto e = set (Array<var> { obj ({ { "at", "slot/" + plug->id + "/on" }, { "to", to == "on" ? 1.0 : 0.0 } }) }); e.isNotEmpty()) return fail (e);
        tell ("turned " + name + " " + to);
        return say (name + " is " + to);
    }
    if (tool == "add_plugin")
    {
        const String name = w["channel"], want = w["plugin"].toString().trim();
        auto* n = (bool) w["monitor"] ? nullptr : channel (name);
        if (n == nullptr) if (const int m = monitor (name); m >= 0) n = &g.mixes[(size_t) m];
        if (n == nullptr) return noChannel (name);
        String id;
        const auto all = plugins.toVar();
        for (auto& p : *all["list"].getArray()) if (id.isEmpty() && p["name"].toString().equalsIgnoreCase (want)) id = p["id"];
        if (id.isEmpty()) return fail ("No plugin called " + want + ". find_plugins has them");
        const auto on = n->strip->name;                  // n is gone once the chain changes
        const auto a = act (obj ({ { "do", "addPlugin" }, { "id", n->strip->id }, { "plugin", id } }));
        if (! (bool) a["ok"]) return a;
        tell ("added " + want + " to " + on);
        return say (obj ({ { "added", want }, { "plugin", a["slot"] }, { "on", a["askMs"].isVoid() }, { "note", a["askMs"].isVoid() ? String() : "It adds " + String ((double) a["askMs"], 1) + " ms, so it's switched off. Ask Glen before turning it on: over 10 ms in all is felt, over 15 is noticed" } }));
    }
    if (tool == "set_big_knob")
    {
        auto* n = channel (w["channel"]);
        if (n == nullptr) return noChannel (w["channel"]);
        const auto all = knobsVar (*n->strip);
        for (int i = 0; i < 8; ++i)
            if (! nth (all, i)["targets"].getArray()->isEmpty() && nth (all, i)["name"].toString().equalsIgnoreCase (w["knob"].toString().trim()))
            {
                if (const auto e = set (Array<var> { obj ({ { "at", n->strip->id + "/knob/" + String (i) }, { "to", w["to"] } }) }); e.isNotEmpty()) return fail (e);
                const auto did = nth (all, i)["name"].toString() + " on " + n->strip->name + " to " + String ((double) w["to"], 2);
                tell (did);
                return say (did);
            }
        return fail (n->strip->name + " has no big knob called " + w["knob"].toString());
    }
    if (tool == "set_target")
    {
        auto* n = channel (w["channel"]);
        if (n == nullptr) return noChannel (w["channel"]);
        return pass (act (obj ({ { "do", "target" }, { "id", n->strip->id }, { "to", w["to"] } })), n->strip->name + "'s target to " + db (w["to"]));
    }
    if (tool == "set_monitor_recipe" || tool == "build_monitor_mix")
    {
        const int m = monitor (w["monitor"]);
        if (m < 0) return noMonitor (w["monitor"]);
        const auto& s = *g.mixes[(size_t) m].strip;
        if (tool == "build_monitor_mix") return pass (act (obj ({ { "do", "buildMix" }, { "id", s.id } })), "built " + s.name + "'s monitor mix");
        return pass (act (obj ({ { "do", "recipe" }, { "id", s.id }, { "key", w["part"] }, { "to", w["to"] } })), s.name + "'s recipe: " + w["part"].toString() + " to " + db (w["to"]));
    }
    if (tool == "switch_scene")
    {
        const auto id = sceneId (w["scene"]);
        if (id.isEmpty()) return noScene (w["scene"]);
        const auto was = levelsNow();
        const auto a = act (obj ({ { "do", "goScene" }, { "id", id } }));
        return pass (a, "switched to " + (*scene (id))["name"].toString() + ((bool) a["ok"] ? soften (was) : String()));
    }
    if (tool == "save_scene")
    {
        const auto name = w["name"].toString().trim().substring (0, 18);
        if (sceneId (name).isNotEmpty()) return fail ("There's already a scene called " + name + ". do_action saveScene saves over it, or pick another name");
        return pass (act (obj ({ { "do", "saveScene" }, { "name", name } })), "saved the mix as " + name);
    }
    if (tool == "soundcheck")
    {
        if (w["to"].toString() == "stop") return pass (act (obj ({ { "do", "stopCheck" } })), "stopped the soundcheck");
        if (checking) return fail ("It's already running");
        return pass (act (obj ({ { "do", "startCheck" }, { "steps", (bool) w["step_by_step"] }, { "monitors", (bool) w.getProperty ("monitors", true) } })), "started the soundcheck");
    }
    if (tool == "record")
    {
        const bool on = w["to"].toString() != "stop";
        return pass (act (obj ({ { "do", "record" }, { "on", on }, { "name", w["name"] } })), on ? "started recording" : "stopped recording");
    }
    if (tool == "turn_sound_on") return pass (act (obj ({ { "do", "sound" }, { "on", true } })), "turned the sound on");
    if (tool == "do_action")                             // the rest of what the screen can do, by the screen's own names for it
    {
        const String what = w["action"], who = w["who"].toString().trim();
        // what "who" is: a strip, a scene, a plugin or recording by id, or nothing
        static const std::map<String, char> can {
            { "addChannel", '-' }, { "addMix", '-' }, { "edit", 's' }, { "remove", 's' }, { "move", 's' }, { "copyMix", 'm' }, { "mine", 'm' }, { "soloOut", '-' }, { "card", '-' }, { "tone", '-' }, { "tempo", '-' }, { "clearLate", '-' },
            { "saveScene", 'c' }, { "editScene", 'c' }, { "deleteScene", 'c' }, { "movePlugin", 'i' }, { "openPlugin", 'i' }, { "retryPlugin", 'i' }, { "measure", 's' }, { "split", 's' }, { "ab", 's' }, { "setKnob", 's' },
            { "copyChain", 's' }, { "loadChain", 's' }, { "saveChain", 's' }, { "deleteChain", '-' }, { "scan", '-' }, { "stopScan", '-' }, { "bringUp", '-' }, { "learn", '-' }, { "learnedSend", 'm' }, { "forgetMix", 'm' }, { "analyse", '-' }, { "fix", 'i' }, { "keep", 'i' }, { "clearFinds", '-' },
            { "check", 'i' }, { "closeCheck", '-' }, { "play", 'i' }, { "stopPlay", '-' }, { "seek", '-' }, { "deleteTake", 'i' }, { "phones", '-' }, { "newKey", 'm' }, { "startUp", '-' }, { "taping", '-' },
            { "tune", 's' }, { "tuneStop", '-' }, { "tuneMic", '-' }, { "tuneUse", 's' }, { "tuneOn", 's' }, { "tuneShape", 's' }, { "tuneBand", 's' }, { "tuneAdd", 's' }, { "tuneDrop", 's' }, { "tuneClear", 's' } };
        const auto it = can.find (what);
        if (it == can.end()) return fail ("No action called " + what);
        if (checking && what != "check") return fail ("A soundcheck is running. Wait for it to finish, or stop it");
        const bool speaker = it->second == 'm' || (bool) w["monitor"];
        auto stripId = [&] (const String& name) -> String
        {
            if (! speaker) if (auto* n = channel (name)) return n->strip->id;
            const int m = monitor (name);
            return m >= 0 ? g.mixes[(size_t) m].strip->id : String();
        };
        auto ask = w["with"].isObject() ? w["with"].clone() : obj ({});
        String id = who, called = who;
        if (it->second == 's' || it->second == 'm') { id = stripId (who); if (id.isEmpty()) return speaker ? noMonitor (who) : noChannel (who); called = strip (id)->name + (strip (id)->kind == Strip::mix ? "'s mix" : ""); }
        if (it->second == 'c') { id = sceneId (who); if (id.isEmpty()) return noScene (who); }
        if (it->second == 'i') if (Node* n = nullptr; auto p = slot (who, &n)) called = p->desc.name + " on " + n->strip->name;
        put (ask, "do", what); put (ask, "id", id);
        for (auto* k : { "to", "strip" })                // other channels are given by name too
            if ((what == "copyMix" && String (k) == "to") || (what == "copyChain" && String (k) == "to") || ((what == "mine" || what == "learnedSend") && String (k) == "strip"))
            {
                const String name = ask[k];
                auto* n = what == "copyMix" ? nullptr : channel (name);
                const int m = String (k) == "strip" ? -1 : monitor (name);
                if (n == nullptr && m < 0) return what == "copyMix" ? noMonitor (name) : noChannel (name);
                put (ask, k, n ? n->strip->id : g.mixes[(size_t) m].strip->id);
            }
        if (auto* t = ask["ticks"].getArray())
            for (auto& x : *t) { auto* n = channel (x["strip"]); if (n == nullptr) return noChannel (x["strip"]); put (x, "strip", n->strip->id); }
        if (what == "tempo")
        {
            const double bpm = ask["bpm"];
            if (! std::isfinite (bpm) || bpm < 40 || bpm > 240) return fail ("The tempo is from 40 to 240");
            engine.bpm = bpm; dirty = true; ++rev;
            tell ("set the tempo to " + String (bpm, 1));
            return say ("The tempo is " + String (bpm, 1));
        }
        const auto was = levelsNow();
        const auto a = act (ask);
        if (! (bool) a["ok"]) return a;
        static const std::map<String, const char*> words {
            { "addChannel", "added a channel" }, { "addMix", "added a monitor mix" }, { "edit", "changed the setup of" }, { "remove", "removed" }, { "move", "moved" }, { "copyMix", "copied" }, { "mine", "changed whose channels are in" }, { "soloOut", "changed the solo output" },
            { "card", "changed the sound card. The sound is off" }, { "tone", "played a tone" }, { "clearLate", "cleared the dropouts" }, { "saveScene", "saved over the scene" }, { "editScene", "changed the scene" }, { "deleteScene", "deleted the scene" }, { "movePlugin", "moved" },
            { "openPlugin", "opened" }, { "retryPlugin", "tried again" }, { "measure", "measured the delay on" }, { "split", "changed the split on" }, { "ab", "swapped A and B on" }, { "setKnob", "set up a big knob on" }, { "copyChain", "copied the plugins from" },
            { "loadChain", "loaded saved plugins on" }, { "saveChain", "saved the plugins from" }, { "deleteChain", "deleted a saved chain" }, { "scan", "started finding plugins" }, { "stopScan", "stopped finding plugins" }, { "bringUp", "brought up the faders that were down" },
            { "learn", "learned the mix" }, { "learnedSend", "touched up what was learned for" }, { "forgetMix", "forgot what was learned for" }, { "analyse", "analysed the balance" }, { "fix", "fixed a balance problem" }, { "keep", "kept a balance as it is" }, { "clearFinds", "cleared the analysis" }, { "check", "pressed a soundcheck button" }, { "closeCheck", "closed the soundcheck" },
            { "play", "played a recording" }, { "stopPlay", "stopped the recording" }, { "seek", "skipped in the recording" }, { "deleteTake", "deleted the recording" }, { "phones", "changed whether phones can get in" }, { "newKey", "made a new phone key for" }, { "startUp", "changed whether the mixer opens with Windows" }, { "taping", "changed what gets recorded, or where" },
            { "tune", "started measuring the speaker for" }, { "tuneStop", "stopped the tuning" }, { "tuneMic", "changed the tuning mic's input" }, { "tuneUse", "used or dropped the suggested tuning on" }, { "tuneOn", "switched the tuning on or off for" }, { "tuneShape", "changed the tuning target on" },
            { "tuneBand", "changed the tuning on" }, { "tuneAdd", "added to the tuning on" }, { "tuneDrop", "took a band out of the tuning on" }, { "tuneClear", "cleared the tuning on" } };
        const bool names = it->second != '-' && ! juce::StringArray { "fix", "keep", "check", "play" }.contains (what);
        return pass (a, String (words.at (what)) + (names ? " " + called : String()) + soften (was));
    }
    if (tool == "undo")
    {
        const auto was = levelsNow();
        const auto a = act (obj ({ { "do", "undo" } }));
        return pass (a, "undid the last change" + ((bool) a["ok"] ? soften (was) : String()));
    }
    return fail ("Don't know how to: " + tool);
}

void Mixer::tell (const String& did)
{
    const juce::ScopedLock l (lock);
    claudeSaid = did;
    ++claudeCount; ++rev;
}
