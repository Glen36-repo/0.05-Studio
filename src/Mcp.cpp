#include "Mcp.h"
#include "Json.h"
#include "Which.h"
#include <httplib.h>
#include <iostream>
#if JUCE_WINDOWS
 #include <fcntl.h>
 #include <io.h>
#endif
using juce::String; using juce::var; using juce::File;
using namespace json;

namespace
{
constexpr auto serverName = "0.05-studio-mix";

struct Tool { const char* name; const char* about; const char* takes; bool looks; };

// What each takes is a JSON schema's properties. A name ending in * has to be given.
const Tool tools[] {
    { "get_mix", "The whole mix now: every channel, FX return and Main with fader (dB, -100 is off), pan (-1 left to 1 right), mute, FX sends, target, its plugins (with their ids) and the delay they add. Also groups, scenes, whether the sound is on, and whether changes are allowed.", "", true },
    { "get_levels", "Listens for a few seconds and gives the loudest each channel, monitor and Main got, in dBFS, how far each part sits from its target, how far each compressor turned the sound down (gain_reduction: the most and the average, only from plugins that report it), processor load (average, and the slowest block: over 100 is a dropout) and dropouts since they were last cleared (dropouts: the plugins took too long; dropouts_in: sound from the card that never arrived; dropouts_out: sound that got back to the card too late). The only way to know what's playing: you can't hear it.", R"~("seconds": {"type": "number", "description": "1 to 10. 3 if left out"})~", true },
    { "get_monitors", "What each person hears in their own speaker: every send in dB, which channels are their own, the Auto recipe, and what Learn saved. A soundcheck sets a monitor from what was learned, allowing for how loud each part is on the day, or from the recipe if nothing was.", "", true },
    { "get_plugin_settings", "One plugin's own settings: name, what it shows (like -3.0 dB) and the value from 0 to 1. Some plugins have hundreds, so search for the ones you need.", R"~("plugin*": {"type": "string", "description": "Its id from get_mix"}, "search": {"type": "string", "description": "Words in the setting's name, like: band 1"}, "from": {"type": "integer", "description": "Skip this many, to see more"})~", true },
    { "find_plugins", "Plugins installed on this PC that could be added.", R"~("search": {"type": "string", "description": "Words in the name, maker or kind"})~", true },
    { "preview_scene", "What switching to a scene would change, without changing it.", R"~("scene*": {"type": "string"})~", true },
    { "analyse", "What the last few minutes of playing say about the balance: each part against its target, singers against each other, guitars against each other. Needs 15 seconds of the band.", "", true },
    { "get_setup", "How the mixer is set up: sound card and its choices, which input and output everything uses, output limits, splits, big knobs, solo output, scenes with their ticks, saved chains and recordings, with ids. Look here before do_action.", "", true },

    { "get_tuning", "How one speaker is tuned: its EQ bands, what the tuning mic heard before and after them against the target, in dB by frequency, and which frequency would ring first with the singers' mics and how far off it is (ring, in dB: 0 rings, -8 has 8 to spare). draft means the bands are a suggestion that isn't in use yet.", R"~("speaker*": {"type": "string", "description": "A monitor mix, or MAIN"}, "side": {"type": "string", "enum": ["left", "right"], "description": "For MAIN"})~", true },

    { "set_mix", "Move faders, pans, mutes and sends. With the sound on, anything louder goes up 6 dB at most in 10 seconds (a channel, its group and Main share that), a channel that's off comes in at -20 or below, and an unmute fades in over 4 seconds. Make small moves, then look at the levels or ask how it sounds.",
      R"~("changes*": {"type": "array", "items": {"type": "object", "required": ["channel", "control", "to"], "properties": {"channel": {"type": "string", "description": "A channel, FX return, MAIN, or a group: Vocals, Guitars, FX. For speaker, whose monitor it is"}, "control": {"type": "string", "description": "fader, pan, mute, trim, the name of an FX return (how much goes to it), monitor (how much of it is in someone's speaker), or speaker or speaker mute (one person's whole monitor). Also solo, plugins off, split a, split b, split hz, and limit (an output's limit in dBFS, -30 to -1, on MAIN or a monitor mix)"}, "monitor": {"type": "string", "description": "Whose speaker, when control is monitor"}, "to": {"description": "dB for levels (-100 is off), -1 to 1 for pan, true or false for mute, solo and plugins off"}}}})~", false },
    { "set_plugin_settings", "Change a plugin's own settings. Give each as it shows (like \"-3 dB\" or \"250 Hz\") or as a value from 0 to 1. The answer says what each became: check it, as some plugins read text differently.",
      R"~("plugin*": {"type": "string", "description": "Its id from get_mix"}, "settings*": {"type": "array", "items": {"type": "object", "required": ["name", "to"], "properties": {"name": {"type": "string", "description": "Exactly as get_plugin_settings gives it"}, "to": {"description": "Text as the plugin shows it, or a number from 0 to 1"}}}})~", false },
    { "switch_plugin", "Turn a plugin on or off, or take it out of its chain.", R"~("plugin*": {"type": "string", "description": "Its id from get_mix"}, "to*": {"type": "string", "enum": ["on", "off", "remove"]})~", false },
    { "add_plugin", "Add an installed plugin to the end of a channel's chain. One that adds delay goes in switched off, and the answer says how much.", R"~("channel*": {"type": "string", "description": "A channel, FX return, MAIN or a monitor mix"}, "plugin*": {"type": "string", "description": "Its name from find_plugins"}, "monitor": {"type": "boolean", "description": "true when you mean the monitor mix of that name, not the channel"})~", false },
    { "set_big_knob", "Turn one of a channel's big knobs. Each moves several plugin settings that Glen has tied to it.", R"~("channel*": {"type": "string"}, "knob*": {"type": "string", "description": "Its name from get_mix"}, "to*": {"type": "number", "description": "0 to 1"})~", false },
    { "set_target", "How loud a part should sit against the whole band without vocals, in dB. AUTO uses it at the next soundcheck. No fader moves.", R"~("channel*": {"type": "string"}, "to*": {"type": "number"})~", false },
    { "set_monitor_recipe", "Change one person's Auto recipe, in dB against the others. Nothing moves until their mix is built.", R"~("monitor*": {"type": "string"}, "part*": {"type": "string", "enum": ["me", "mine", "singers", "guitars", "low"], "description": "me: their own voice or instrument. mine: their instrument when they also sing. low: drums and bass"}, "to*": {"type": "number"})~", false },
    { "build_monitor_mix", "Build someone's monitor mix from their recipe and what's been heard lately. It replaces the sends they have now.", R"~("monitor*": {"type": "string"})~", false },
    { "switch_scene", "Switch to a saved scene. Look at preview_scene first. With the sound on, anything that comes up a long way fades up over a few seconds.", R"~("scene*": {"type": "string"})~", false },
    { "save_scene", "Save the mix as it is now as a new scene. To save over one, use do_action saveScene.", R"~("name*": {"type": "string"})~", false },
    { "soundcheck", "Start or stop the AUTO soundcheck. The band has to be playing. It moves faders 6 dB at most, then locks.", R"~("to*": {"type": "string", "enum": ["start", "stop"]}, "step_by_step": {"type": "boolean"}, "monitors": {"type": "boolean", "description": "Build the monitor mixes too. true if left out"})~", false },
    { "record", "Start or stop recording. It records every input, the main output or both, as set (recording_setup in get_setup).", R"~("to*": {"type": "string", "enum": ["start", "stop"]}, "name": {"type": "string"})~", false },
    { "get_192", "The Studio 192's own mixer, the one Glen sees in Universal Control: every input's fader, mute, preamp gain, 48V and level in each mix, the mixes, Main and what the headphones hear. It's separate from this program's mix: the PC's outputs come into it as DAW 1 to 8. With search, every setting of one channel, or all with those words in the name.",
      R"~("search": {"type": "string", "description": "A channel's name, like Mic 1, for all its settings, or words in a setting's name, like comp threshold"})~", true },
    { "set_192", "Change the Studio 192's own mixer. Louder is faded up over up to 4 seconds. The answer says what each really became, read back from the 192. Take care: 48V can harm gear that isn't a mic that needs it, so ask Glen what's plugged in first. Turning an input up in a mix that feeds its own microphone or cable makes a loop.",
      R"~("changes*": {"type": "array", "items": {"type": "object", "required": ["to"], "properties": {"channel": {"type": "string", "description": "A name from get_192, like Mic 1, DAW 3, Mix 1/2, FX A or Main"}, "control": {"type": "string", "description": "fader, mute, solo, pan, preamp, 48v, polarity, send, send mute, send pan (these three with mix), or without a channel: phones 1, phones 2, spdif"}, "mix": {"type": "string", "description": "Which mix a send goes to, like Mix 3/4"}, "setting": {"type": "string", "description": "Instead of channel and control: any setting by its full name from get_192 with search. Then to is from 0 to 1"}, "to": {"description": "dB for fader, send and preamp (-96 is off, preamp is 0 to 60), -1 to 1 for pans, true or false for switches, or what phones and spdif should hear, like Mix 1/2"}}}})~", false },
    { "undo_192", "Undo the last change you made to the Studio 192's own mixer. The other undo doesn't cover it.", "", false },
    { "undo", "Undo the last change to the mix, whoever made it. With the sound on, anything that comes back up a long way fades up over a few seconds.", "", false },
    { "stop_sound", "Turn all the sound off now.", "", false },
    { "switch_speakers", "Ask Home Assistant to turn the speakers on or off. Only when Glen asks. On is refused while the mixer is playing. Off fades this program's sound out first and leaves it off. What gets switched is set in Home Assistant, which doesn't say whether it worked.", R"~("to*": {"type": "string", "enum": ["on", "off"]})~", false },
    { "turn_sound_on", "Turn the sound on. It fades in over a second. Only when Glen has asked for sound in this conversation: people may be next to the speakers, or wearing in-ears. Check the levels in get_mix first.", "", false },
    { "do_action", "Everything else the screen can do. Only do one that removes, deletes or saves over something when Glen asked for that. Undo brings back a channel, mix, plugin or scene that was removed, but not a recording, a saved chain or a scene that was saved over. "
      "Actions, with what goes in 'with': "
      "addChannel {name}, addMix {name}, edit {name, part: v voice g guitar b bass d drums o other, in, out, stereo} (in and out count from 0, -1 is none, and in 100 is the PC's own sound, like Spotify), remove, move {by: -1 or 1}, copyMix {to: another monitor}, mine {strip: a channel, on} (whose own channels), soloOut {out}, "
      "card {name, type, rate, buffer} (turns the sound off), tone {out} (a quiet test tone, even with the sound off), tempo {bpm}, clearLate, "
      "saveScene (saves over the one in who), editScene {name, glide, ticks: [{strip, col: fader, mute, pan, plugins or monitors, on}]}, deleteScene, "
      "movePlugin {by}, openPlugin (its window, on the PC), retryPlugin, measure (its real delay), split {on, freq}, ab, setKnob {n: 0 to 7, name, targets: [{slot, index, lo, hi} or {fx, param, lo, hi}]}, copyChain {to}, loadChain {name}, saveChain {name}, deleteChain {name}, scan {again}, stopScan, "
      "bringUp, learn (saves the balance and every monitor mix as they are, for soundchecks to go back to), learnedSend {strip: a channel, to, or back: true} (touch up what was learned for the monitor in who), forgetMix (forget what was learned for a monitor, so it uses the recipe), analyse, fix, keep, clearFinds, check {button, step} (a soundcheck button), closeCheck, play, stopPlay, seek {to: seconds}, deleteTake, phones {on}, newKey (a new phone key for a monitor), startUp {on} (open the mixer when Windows starts), taping {inputs, main, folder} (what record records, and the folder it goes in, as a whole path), "
      "tune {kind: sound, ring or check, side, fresh} (measures one speaker, a monitor or MAIN, with a test sound: only when Glen asked, as it's played through the speaker. The sound has to be off. sound needs the tuning mic, and fresh starts again instead of adding a spot. ring uses the singers' own mics. check plays it through the EQ. Takes about 15 seconds, then get_tuning), "
      "tuneStop, tuneMic {in}, tuneUse {side, use: true or false} (the suggestion), tuneOn {on}, tuneShape {side, warm}, tuneBand {side, n, hz, db, q, on}, tuneAdd {side, hz, db, q}, tuneDrop {side, n}, tuneClear {side} (side is 0, or 1 for the right of MAIN; n counts from 0).",
      R"~("action*": {"type": "string"}, "who": {"type": "string", "description": "What it's done to: a channel, monitor or scene by name, or a plugin, recording or find by id"}, "monitor": {"type": "boolean", "description": "true when who is the monitor mix of that name, not the channel"}, "with": {"type": "object", "description": "What the action needs, as listed"})~", false },
};

constexpr auto about = "The rehearsal mixer for the band 0.05 (The Point 0 Five), open on this PC. Glen runs it and plays bass. Stew, Chris and Jamie sing, Jamie and Chris play guitar, Callen (CAL) drums. "
    "Everyone listens on monitor speakers in the same room as the mics, so turning things up can cause feedback: change little by little. You can't hear anything: use get_levels, and ask how it sounds. "
    "Tell Glen what you changed in plain words. Undo works on nearly all of it. Never turn the sound on, raise an output limit or delete anything unless he asked for it in this conversation.";

var schema (const Tool& t)
{
    auto p = juce::JSON::parse ("{" + String (t.takes) + "}");
    auto props = obj ({});
    juce::Array<var> must;
    if (auto* o = p.getDynamicObject())
        for (auto& [k, v] : o->getProperties()) { const auto n = k.toString(); put (props, n.trimCharactersAtEnd ("*"), v); if (n.endsWithChar ('*')) must.add (n.dropLastCharacters (1)); }
    return obj ({ { "type", "object" }, { "properties", props }, { "required", must } });
}

var error (const var& id, int code, const String& why) { return obj ({ { "jsonrpc", "2.0" }, { "id", id }, { "error", obj ({ { "code", code }, { "message", why } }) } }); }
}

var mcp::answer (const var& q, const std::function<var (const var&)>& ask)
{
    if (! q.isObject() || q["jsonrpc"].toString() != "2.0") return error ({}, -32600, "Not a request");
    const var id = q["id"], params = q["params"];
    const String method = q["method"];
    if (! q.hasProperty ("id")) return {};               // a notice, nothing to answer
    auto result = [&] (const var& r) { return obj ({ { "jsonrpc", "2.0" }, { "id", id }, { "result", r } }); };

    if (method == "ping") return result (obj ({}));
    if (method == "initialize")
    {
        const String wants = params["protocolVersion"];
        const bool known = juce::StringArray { "2024-11-05", "2025-03-26", "2025-06-18" }.contains (wants);
        return result (obj ({ { "protocolVersion", known ? wants : String ("2025-06-18") }, { "capabilities", obj ({ { "tools", obj ({}) } }) },
                              { "serverInfo", obj ({ { "name", serverName }, { "title", "0.05 Studio Mix Live" }, { "version", APP_VERSION } }) }, { "instructions", about } }));
    }
    if (method == "tools/list")
    {
        juce::Array<var> list;
        for (auto& t : tools)
            list.add (obj ({ { "name", t.name }, { "description", t.about }, { "inputSchema", schema (t) }, { "annotations", obj ({ { "readOnlyHint", t.looks }, { "destructiveHint", false }, { "openWorldHint", false } }) } }));
        return result (obj ({ { "tools", list } }));
    }
    if (method == "tools/call")
    {
        const String name = params["name"];
        if (std::none_of (std::begin (tools), std::end (tools), [&] (auto& t) { return name == t.name; })) return error (id, -32602, "No such tool: " + name);
        const auto a = ask (obj ({ { "tool", name }, { "with", params["arguments"].isObject() ? params["arguments"] : obj ({}) } }));
        const bool ok = a["ok"];
        const auto text = ok ? juce::JSON::toString (a["answer"], true) : a["error"].toString();
        return result (obj ({ { "content", juce::Array<var> { obj ({ { "type", "text" }, { "text", text } }) } }, { "isError", ! ok } }));
    }
    return error (id, -32601, "Don't know " + method);
}

int mcp::run (const File& folder, int port)
{
   #if JUCE_WINDOWS
    _setmode (_fileno (stdin), _O_BINARY);
    _setmode (_fileno (stdout), _O_BINARY);
   #endif
    auto ask = [&] (const var& what) -> var
    {
        const int at = port > 0 ? port : juce::jmax (1, folder.getChildFile ("port.txt").loadFileAsString().getIntValue());
        httplib::Client http ("127.0.0.1", at);
        http.set_connection_timeout (3);
        http.set_read_timeout (150);
        const auto r = http.Post ("/api/claude", httplib::Headers { { "X-Studio", "1" } }, juce::JSON::toString (what, true).toStdString(), "application/json");
        if (! r || r->status != 200) return obj ({ { "ok", false }, { "error", "0.05 Studio Mix Live isn't open on this PC. Ask Glen to open it." } });
        return juce::JSON::parse (String::fromUTF8 (r->body.data(), (int) r->body.size()));
    };
    for (std::string line; std::getline (std::cin, line);)
    {
        const auto text = String::fromUTF8 (line.data(), (int) line.size()).trim();
        if (text.isEmpty()) continue;
        var q;
        const auto bad = juce::JSON::parse (text, q);
        const auto a = bad.failed() ? error ({}, -32700, "Couldn't read that") : answer (q, ask);
        if (! a.isVoid()) std::cout << juce::JSON::toString (a, true).toStdString() << '\n' << std::flush;
    }
    return 0;
}

int mcp::setUp (bool remove)
{
    // the standard Claude app, the Microsoft Store one, and newer ones that keep their settings in Claude-Data
    juce::Array<File> found;
    const auto standard = File::getSpecialLocation (File::userApplicationDataDirectory).getChildFile ("Claude/claude_desktop_config.json");
    if (standard.existsAsFile()) found.add (standard);
   #if JUCE_WINDOWS
    for (auto& d : File::getSpecialLocation (File::windowsLocalAppData).getChildFile ("Packages").findChildFiles (File::findDirectories, false, "Claude_*"))
        if (const auto f = d.getChildFile ("LocalCache/Roaming/Claude/claude_desktop_config.json"); f.existsAsFile()) found.add (f);
    for (auto& d : File::getSpecialLocation (File::windowsLocalAppData).getChildFile ("Claude-Data").findChildFiles (File::findDirectories, false, "claude_*"))
        found.add (d.getChildFile ("claude_desktop_config.json"));
   #endif
    if (found.isEmpty() && standard.getParentDirectory().isDirectory()) found.add (standard);

    int bad = 0;
    for (auto& f : found)
    {
        const auto text = f.loadFileAsString().trim();
        var all = obj ({});
        if (text.isNotEmpty() && (juce::JSON::parse (text, all).failed() || ! all.isObject())) { bad = 1; continue; }       // not something we understand, so leave it
        auto servers = all["mcpServers"];
        if (servers.isVoid()) { servers = obj ({}); put (all, "mcpServers", servers); }
        if (! servers.isObject()) { bad = 1; continue; }
        if (remove) { if (! servers.hasProperty (serverName)) continue; servers.getDynamicObject()->removeProperty (serverName); }
        else put (servers, serverName, obj ({ { "command", File::getSpecialLocation (File::currentExecutableFile).getFullPathName() }, { "args", juce::Array<var> { "--mcp" } } }));
        if (f.existsAsFile() && ! f.copyFileTo (f.getSiblingFile (f.getFileName() + ".bak"))) { bad = 1; continue; }
        if (! f.replaceWithText (juce::JSON::toString (all), false, false, "\n")) bad = 1;
    }
    return bad;
}
