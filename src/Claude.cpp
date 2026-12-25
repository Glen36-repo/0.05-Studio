// What Claude may do to the mix, by name, with its limits. Everything here is on the message thread.
// Not here on purpose: turning the sound on, output limits, the sound card, patching, phones, deleting or saving over things.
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
            for (auto* n : g.all()) if (n->strip->kind == Strip::input || n->strip->kind == Strip::fx) { put (sends, n->strip->name, tidyDb (n->strip->send[i].get())); if (info.mine.contains (n->strip->id)) own.add (n->strip->name); }
            out.add (obj ({ { "name", m.name }, { "speaker_db", tidyDb (m.fader.get()) }, { "muted", m.mute.get() > 0.5f }, { "sends_db", sends }, { "their_own", own },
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

    //---------------- stopping is always allowed
    if (tool == "stop_sound") { act (obj ({ { "do", "stop" } })); tell ("turned the sound off"); return say ("The sound is off"); }

    //---------------- changing
    if (! claudeMay) return fail ("Glen has set Claude to look only, in Setup");
    if (locked) return fail ("The mixer is locked. Glen can unlock it at the top right");
    const bool checking = check != nullptr && check->state == Soundcheck::running;
    if (checking && tool != "soundcheck" && tool != "record") return fail ("A soundcheck is running. Wait for it to finish, or stop it");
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
                else if (control == "speaker" && own >= 0) at = g.mixes[(size_t) own].strip->id + "/fader";
                else if (control == "speaker mute" && own >= 0) at = g.mixes[(size_t) own].strip->id + "/mute";
                else if (control == "monitor" && n) { const int m = monitor (c["monitor"]); if (m < 0) return noMonitor (c["monitor"]); at = id + "/send/" + String (m); label = " in " + g.mixes[(size_t) m].strip->name + "'s speaker"; }
                else for (size_t f = 0; f < g.fx.size(); ++f) if (n && g.fx[f].strip->name.equalsIgnoreCase (control)) { at = id + "/fx/" + String ((int) f); label = " to " + g.fx[f].strip->name; }
            }
            float lo, hi;
            auto* p = at.isEmpty() ? nullptr : param (at, lo, hi);
            if (p == nullptr) return fail (name + " has no " + control);
            const var v = c["to"];
            const bool isMute = at.endsWith ("/mute"), isLevel = lo < -90 || at.endsWith ("/trim");
            if (! (v.isDouble() || v.isInt() || v.isInt64() || (isMute && v.isBool())) || ! std::isfinite ((double) v)) return fail ("Give " + control + " a number" + (isMute ? " or true or false" : ""));
            const float now = after.count (at) ? after[at] : p->get();
            float to = juce::jlimit (lo, isLevel ? 6.0f : hi, isMute ? ((bool) v ? 1.0f : 0.0f) : (float) (double) v);
            String note;
            if (isLevel && to > now && soundIsOn())
            {
                // 6 dB in any ten seconds, however many times it's asked
                auto& rise = claudeRise[at];
                const auto t = juce::Time::getMillisecondCounter();
                if (rise.second == 0 || t - rise.second > 10000 || now < rise.first) rise = { now, juce::jmax ((juce::uint32) 1, t) };
                const float most = rise.first <= -60 ? -20.0f : juce::jmax (rise.first + 6, at.endsWith ("/trim") ? rise.first + 6 : -20.0f);
                if (to > most) { to = most; note = "Held at " + db (to) + ". 6 dB louder is the most in 10 seconds while the sound is on"; }
            }
            after[at] = to;
            moves.add (obj ({ { "at", at }, { "to", to } }));
            const auto target = strip (at.upToFirstOccurrenceOf ("/", false, false));
            const auto who = target == nullptr ? name + " group" : target->kind == Strip::mix ? target->name + "'s speaker" : target->name;
            const auto text = who + label + (isMute ? (to > 0.5f ? " muted" : " unmuted") : at.endsWith ("/pan") ? " pan " + String (now, 2) + " to " + String (to, 2) : (at.endsWith ("/trim") ? " trim " : " ") + db (now) + " to " + db (to));
            short_.add (text);
            did.add (note.isEmpty() ? text : text + ". " + note);
        }
        if (const auto e = set (moves, 0.6f); e.isNotEmpty()) return fail (e);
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
        return pass (act (obj ({ { "do", "goScene" }, { "id", id } })), "switched to " + (*scene (id))["name"].toString());
    }
    if (tool == "save_scene")
    {
        const auto name = w["name"].toString().trim().substring (0, 18);
        if (sceneId (name).isNotEmpty()) return fail ("There's already a scene called " + name + ". Glen can save over it on the screen, or pick another name");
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
    if (tool == "undo") { const auto what = undos.empty() ? String() : undos.back().label; return pass (act (obj ({ { "do", "undo" } })), "undid the last change"); }
    return fail ("Don't know how to: " + tool);
}

void Mixer::tell (const String& did)
{
    const juce::ScopedLock l (lock);
    claudeSaid = did;
    ++claudeCount; ++rev;
}
