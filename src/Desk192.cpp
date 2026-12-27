#include "Desk192.h"
#include "Json.h"
#include <cmath>
#if JUCE_WINDOWS
 #include <winsock2.h>
 #include <ws2tcpip.h>
 #include <iphlpapi.h>
 #include <tlhelp32.h>
#endif
using juce::String; using juce::var; using juce::Array;
using namespace json;

static var fail (const String& e) { return obj ({ { "ok", false }, { "error", e } }); }
static String db (double v) { return v <= -95.5 ? String ("off") : (v > 0.05 ? "+" : "") + String (v, 1) + " dB"; }

static bool isLevel (const String& key) { const auto k = key.fromLastOccurrenceOf ("/", false, false); return k == "volume" || k == "FXA" || k == "FXB" || (k.length() == 4 && k.startsWith ("aux") && juce::CharacterFunctions::isDigit (k[3])); }
static bool isGain (const String& key) { return key.endsWith ("/preampgain") || key.endsWith ("/talkback_gain"); }

//---------------------------------------------------------------- the scale
static const std::pair<float, float> curve[] { { 0.0f, -96 }, { 0.0013f, -78 }, { 0.045f, -51 }, { 0.143f, -40.5f }, { 0.27f, -28.8f }, { 0.371f, -20 }, { 0.5f, -9 }, { 0.735f, 0 }, { 1.0f, 10 } };

float Desk192::toDb (float raw)
{
    if (raw <= 0.0014f) return -96;                      // it calls 0.00133 off
    for (size_t i = 1; i < std::size (curve); ++i)
        if (raw <= curve[i].first) return juce::jmap (raw, curve[i - 1].first, curve[i].first, curve[i - 1].second, curve[i].second);
    return 10;
}

float Desk192::toRaw (float v)
{
    if (v <= -90) return 0;
    for (size_t i = 1; i < std::size (curve); ++i)
        if (v <= curve[i].second) return juce::jmap (v, curve[i - 1].second, curve[i].second, curve[i - 1].first, curve[i].first);
    return 1;
}

//---------------------------------------------------------------- packets
// "UC", 00 01, length, a two letter code, who from (68 00, us), who to (the 192's mixer, whose number changes), then the data
juce::MemoryBlock Desk192::packet (int to, const char* code, const void* data, size_t size)
{
    juce::MemoryOutputStream o;
    o.write ("UC\0\1", 4);
    o.writeShort ((short) (6 + size));
    o.write (code, 2);
    o.write ("\x68\0", 2);
    o.writeShort ((short) to);
    o.write (data, size);
    return o.getMemoryBlock();
}

static juce::MemoryBlock words (int to, const String& text)
{
    juce::MemoryOutputStream o;
    o.writeInt ((int) text.getNumBytesAsUTF8());
    o.write (text.toRawUTF8(), text.getNumBytesAsUTF8());
    return Desk192::packet (to, "JM", o.getData(), o.getDataSize());
}

static juce::MemoryBlock value (int to, const String& key, float v)
{
    juce::MemoryOutputStream o;
    o.write (key.toRawUTF8(), key.getNumBytesAsUTF8());
    o.write ("\0\0\0", 3);
    o.writeFloat (v);
    return Desk192::packet (to, "PV", o.getData(), o.getDataSize());
}

static void flatten (const var& node, const String& at, Desk192::State& s, int deep = 0)
{
    if (deep > 8 || at.startsWith ("permissions")) return;
    if (auto* v = node["values"].getDynamicObject())
        for (auto& [k, x] : v->getProperties())
        {
            const auto key = at + k.toString();
            if (x.isString()) s.texts[key] = x.toString();
            else if ((x.isDouble() || x.isInt() || x.isInt64() || x.isBool()) && std::isfinite ((double) x)) { s.numbers[key] = (float) (double) x; s.order.push_back (key); }
        }
    if (auto* c = node["children"].getDynamicObject()) for (auto& [k, x] : c->getProperties()) flatten (x, at + k.toString() + "/", s, deep + 1);
}

bool Desk192::unpack (const void* zipped, size_t size, State& into)
{
    juce::MemoryInputStream in (zipped, size, false);
    juce::GZIPDecompressorInputStream z (&in, false, juce::GZIPDecompressorInputStream::zlibFormat);
    juce::MemoryOutputStream text;
    text.writeFromInputStream (z, 8 << 20);
    const auto all = juce::JSON::parse (text.toUTF8());
    if (all["id"].toString() != "Synchronize") return false;
    into = {};
    flatten (all, {}, into);
    return true;
}

//---------------------------------------------------------------- talking to the service
int Desk192::findPort() const
{
    if (fixed > 0) return fixed;
   #if JUCE_WINDOWS
    // the port changes when the PC restarts, so look for what the service is listening on
    DWORD pid = 0;
    if (const auto snap = CreateToolhelp32Snapshot (TH32CS_SNAPPROCESS, 0); snap != INVALID_HANDLE_VALUE)
    {
        PROCESSENTRY32W p {};
        p.dwSize = sizeof (p);
        for (BOOL more = Process32FirstW (snap, &p); more && pid == 0; more = Process32NextW (snap, &p))
            if (String (p.szExeFile).equalsIgnoreCase ("PreSonusHardwareAccessService.exe")) pid = p.th32ProcessID;
        CloseHandle (snap);
    }
    if (pid == 0) return 0;
    ULONG size = 0;
    GetExtendedTcpTable (nullptr, &size, FALSE, AF_INET, TCP_TABLE_OWNER_PID_LISTENER, 0);
    juce::HeapBlock<char> room (size + 4096);
    size += 4096;
    auto* table = reinterpret_cast<MIB_TCPTABLE_OWNER_PID*> (room.get());
    if (GetExtendedTcpTable (table, &size, FALSE, AF_INET, TCP_TABLE_OWNER_PID_LISTENER, 0) != NO_ERROR) return 0;
    for (DWORD i = 0; i < table->dwNumEntries; ++i) if (table->table[i].dwOwningPid == pid) return ntohs ((u_short) table->table[i].dwLocalPort);
   #endif
    return 0;
}

static bool sendAll (juce::StreamingSocket& s, const juce::MemoryBlock& b) { return s.write (b.getData(), (int) b.getSize()) == (int) b.getSize(); }

namespace
{
// One connection, asking one address if it's the 192's mixer.
struct Call
{
    std::unique_ptr<juce::StreamingSocket> s = std::make_unique<juce::StreamingSocket>();
    int to = 0;
    bool open = false;
    juce::MemoryBlock got;

    bool start (int port, int address)
    {
        to = address;
        return open = s->connect ("127.0.0.1", port, 2000)
            && sendAll (*s, words (to, juce::JSON::toString (obj ({ { "id", "Subscribe" }, { "clientName", "Studio Mix Live" }, { "clientInternalName", "ucapp" }, { "clientType", "PC" }, { "clientDescription", "Studio Mix Live" },
                                                                    { "clientIdentifier", "studio-mix-live" }, { "clientOptions", "perm users" }, { "clientEncoding", 23117 } }), true)));
    }

    // Reads what's come. True once it's the settings of a Studio 192: a StudioLive's look much the same, but it has no headphone sources.
    bool settings (int wait, Desk192::State& state)
    {
        if (! open) return false;
        const int ready = s->waitUntilReady (true, wait);
        if (ready == 0) return false;
        char some[16384];
        const int n = ready < 0 ? -1 : s->read (some, sizeof (some), false);
        if (n <= 0 || got.getSize() > (4 << 20)) return open = false;
        got.append (some, (size_t) n);
        while (got.getSize() >= 12)
        {
            const auto* d = static_cast<const juce::uint8*> (got.getData());
            if (std::memcmp (d, "UC\0\1", 4) != 0) return open = false;
            const size_t whole = 6u + juce::ByteOrder::littleEndianShort (d + 4);
            if (got.getSize() < whole) break;
            // 12 bytes of header, 4 of length, then it's zipped
            if (std::memcmp (d + 6, "ZM", 2) == 0 && whole > 16 && Desk192::unpack (d + 16, whole - 16, state) && state.has ("line/ch1/volume") && state.has ("main/ch1/volume") && state.has ("global/phones1_src")) return true;
            got.removeSection (0, whole);
        }
        return false;
    }
};
}

// The mixer's address changes when Universal Control restarts (69, then 66), and nothing says what it is. So the last one
// that worked is tried first, then the ones around it, a few at a time.
String Desk192::signOn (std::unique_ptr<juce::StreamingSocket>& s, State& state)
{
    const int port = findPort();
    if (port == 0) return "PreSonus's service isn't running on this PC, so the Studio 192's own mixer can't be reached. Open Universal Control and try again";
    std::vector<std::vector<int>> goes { { address } };
    for (int first = 0x64; first < 0x78; first += 4) goes.push_back ({ first, first + 1, first + 2, first + 3 });
    bool reached = false;
    for (auto& go : goes)
    {
        std::vector<Call> calls (go.size());
        for (size_t i = 0; i < go.size(); ++i) reached = calls[i].start (port, go[i]) || reached;
        if (! reached) return "The Studio 192's own mixer can't be reached. Check that Universal Control is open";
        const auto until = juce::Time::getMillisecondCounter() + 1500;
        while (juce::Time::getMillisecondCounter() < until && std::any_of (calls.begin(), calls.end(), [] (auto& c) { return c.open; }))
            for (auto& c : calls)
                if (c.settings (20, state)) { address = c.to; s = std::move (c.s); return {}; }
    }
    return "The Studio 192 didn't send its settings. Check that it's switched on and showing in Universal Control";
}

String Desk192::read (State& state) { std::unique_ptr<juce::StreamingSocket> s; return signOn (s, state); }

// Sends the changes, then signs on again to see what the 192 really has now.
String Desk192::change (const Moves& moves, State& before, State& after)
{
    {
        std::unique_ptr<juce::StreamingSocket> s;
        if (const auto e = signOn (s, before); e.isNotEmpty()) return e;
        for (auto& m : moves) if (! before.has (m.key)) return "The Studio 192 has no " + m.key + ". Nothing was changed";
        // Louder is faded up over up to 4 seconds, preamps too. Everything else goes straight there.
        const auto in = [] (const Move& m, float raw) { return isGain (m.key) ? raw * 60 : toDb (raw); };
        const auto out = [] (const Move& m, float d) { return isGain (m.key) ? d / 60 : toRaw (d); };
        std::vector<std::pair<Move, float>> rising;                 // and the dB it starts from
        float secs = 0;
        for (auto& m : moves)
        {
            const float from = juce::jmax (-40.0f, in (m, before.at (m.key))), rise = in (m, m.to) - from;
            if (m.level && rise > 1) { rising.push_back ({ m, from }); secs = juce::jmax (secs, juce::jmin (4.0f, rise / 12)); }
            else if (! sendAll (*s, value (address, m.key, m.to))) return "The Studio 192 hung up part way. Look at it again before changing more";
        }
        const int steps = (int) std::ceil (secs * 15);
        for (int i = 1; i <= steps; ++i)
        {
            for (auto& [m, from] : rising)
                if (! sendAll (*s, value (address, m.key, i == steps ? m.to : out (m, from + (in (m, m.to) - from) * (float) i / (float) steps)))) return "The Studio 192 hung up part way. Look at it again before changing more";
            if (i % 15 == 0) sendAll (*s, packet (address, "KA", nullptr, 0));
            juce::Thread::sleep (66);
        }
        juce::Thread::sleep (300);
    }
    for (int go = 0; go < 3; ++go)                                  // it can take a moment to show
    {
        if (const auto e = read (after); e.isNotEmpty()) return "The changes were sent, but it couldn't be read again to check them: " + e;
        if (std::all_of (moves.begin(), moves.end(), [&] (auto& m) { return std::abs (after.at (m.key) - m.to) < 0.006f; })) break;
        juce::Thread::sleep (300);
    }
    return {};
}

//---------------------------------------------------------------- what Claude sees
static const juce::StringArray sources { "Main Mix", "Mix 1/2", "Mix 3/4", "Mix 5/6", "Mix 7/8", "ADAT 1/2", "ADAT 3/4", "ADAT 5/6", "ADAT 7/8" };


// Names like these do something when they're set, and what exactly hasn't been seen. The rest only report.
static bool leaveAlone (const String& key)
{
    const auto k = key.fromLastOccurrenceOf ("/", false, false);
    return key.startsWith ("mixscene") || key.startsWith ("mutegroup") || key.startsWith ("uipreview") || key.startsWith ("permissions")
        || juce::StringArray { "resetEQDyn", "memab", "link", "linkmaster", "loaded_num", "loaded_type", "slot_type", "tap", "clip", "reduction", "preampactive", "dspactive", "disabled" }.contains (k);
}

static String shows (const String& key, float v)
{
    if (isLevel (key)) return db (Desk192::toDb (v));
    if (isGain (key)) return String (v * 60, 0) + " dB";
    if (key.endsWith ("_src") && ! key.contains ("talkback")) return sources[juce::roundToInt (v * 8)];
    if (key.endsWith ("/pan") || key.endsWith ("_pan")) return String (v * 2 - 1, 2);
    const auto k = key.fromLastOccurrenceOf ("/", false, false);
    if (juce::StringArray { "mute", "solo", "48v", "polarity", "mono", "dim", "talk", "on", "eqallon", "limiteron" }.contains (k) || k.startsWith ("assign_")) return v > 0.5f ? "on" : "off";
    return String (v, 3);
}

// The other side of a linked pair. The 192 doesn't move it along by itself (tried on the real one): Universal Control sends both.
static String partner (const Desk192::State& s, const String& key)
{
    const auto at = key.upToLastOccurrenceOf ("/", false, false), k = key.fromLastOccurrenceOf ("/", false, false);
    if (! at.startsWith ("line/ch") || ! (isLevel (key) || k == "mute" || k == "solo" || k.startsWith ("assign_aux"))) return {};
    const int n = at.fromFirstOccurrenceOf ("ch", false, false).getIntValue();
    const auto other = "line/ch" + String (n % 2 == 1 ? n + 1 : n - 1);
    return s.at (at + "/link") > 0.5f && s.at (other + "/link") > 0.5f && s.has (other + "/" + k) ? other + "/" + k : String();
}

// "MIC 1", "1 - Mic 1" or "line/ch1", whichever Claude used
static String strip (const Desk192::State& s, const String& name)
{
    const auto want = name.trim();
    if (want.equalsIgnoreCase ("main")) return "main/ch1";
    if (want.isEmpty()) return {};
    for (auto& [k, t] : s.texts)
    {
        if (! k.endsWith ("/username")) continue;
        const auto at = k.upToLastOccurrenceOf ("/", false, false);
        if (at.startsWith ("fxbus") || at.startsWith ("fx/")) continue;
        if (want == at || t.equalsIgnoreCase (want) || t.fromFirstOccurrenceOf (" - ", false, false).equalsIgnoreCase (want)) return at;
    }
    return {};
}

var Desk192::changed (const Moves& moves, const State& before, const State& after, String& did)
{
    Array<var> list;
    juce::StringArray short_;
    Moves back;
    bool all = true;
    for (auto& m : moves)
    {
        const float was = before.at (m.key), now = after.at (m.key);
        const auto at = m.key.upToLastOccurrenceOf ("/", false, false);
        const auto name = after.texts.count (at + "/username") ? after.texts.at (at + "/username") : at;
        auto o = obj ({ { "setting", m.key }, { "on", name }, { "was", shows (m.key, was) }, { "now", shows (m.key, now) } });
        if (std::abs (now - m.to) > 0.006f) { put (o, "problem", "It didn't take: asked for " + shows (m.key, m.to)); all = false; }
        list.add (o);
        if (std::abs (now - was) > 0.0005f) { back.push_back ({ m.key, was, m.level }); short_.add (name + " " + m.key.fromLastOccurrenceOf ("/", false, false) + " " + shows (m.key, was) + " to " + shows (m.key, now)); }
    }
    if (! back.empty())
    {
        std::reverse (back.begin(), back.end());         // the same setting twice goes back to the first
        undos.push_back (back);
        if (undos.size() > 30) undos.erase (undos.begin());
        did = "on the Studio 192: " + (short_.size() > 3 ? String (short_.size()) + " changes" : short_.joinIntoString (", "));
    }
    return obj ({ { "ok", true }, { "answer", obj ({ { "changes", list }, { "all_took", all } }) } });
}

var Desk192::ask (const var& request, String& did)
{
    const juce::ScopedLock l (busy);
    const String tool = request["tool"];
    const var w = request["with"];
    State s;

    if (tool == "undo_192")
    {
        if (undos.empty()) return fail ("Nothing to undo on the Studio 192. Only changes made here since the mixer opened can be undone");
        const auto back = undos.back();
        State after;
        if (const auto e = change (back, s, after); e.isNotEmpty()) return fail (e);
        undos.pop_back();
        const auto keep = undos;
        const auto a = changed (back, s, after, did);
        undos = keep;
        if (did.isNotEmpty()) did = "undid the last change " + did;
        return a;
    }

    if (const auto e = read (s); e.isNotEmpty()) return fail (e);
    if (tool == "get_192")
    {
        const String search = w["search"].toString().trim();
        if (search.isNotEmpty())
        {
            const auto one = strip (s, search);
            Array<var> out;
            int n = 0;
            for (auto& k : s.order)
            {
                bool yes = one.isNotEmpty() && k.startsWith (one + "/");
                if (one.isEmpty()) { yes = true; for (auto& x : juce::StringArray::fromTokens (search, " ,", "")) yes = yes && k.containsIgnoreCase (x); }
                if (yes && ++n <= 120) out.add (obj ({ { "setting", k }, { "value", std::round (s.at (k) * 10000) / 10000 }, { "shows", shows (k, s.at (k)) }, { "can_change", ! leaveAlone (k) } }));
            }
            return obj ({ { "ok", true }, { "answer", obj ({ { "settings", out }, { "how_many_match", n } }) } });
        }
        auto name = [&] (const String& at) { const auto i = s.texts.find (at + "/username"); return i == s.texts.end() ? at : i->second; };
        Array<var> in, fx, mixes;
        for (auto* kind : { "line", "fxreturn" })
            for (int c = 1; c <= 64; ++c)
            {
                const auto at = String (kind) + "/ch" + String (c);
                if (! s.has (at + "/volume")) break;
                auto o = obj ({ { "name", name (at) }, { "fader", shows (at + "/volume", s.at (at + "/volume")) }, { "muted", s.at (at + "/mute") > 0.5f }, { "solo", s.at (at + "/solo") > 0.5f } });
                if (c <= 8 && s.has (at + "/preampgain") && String (kind) == "line") { put (o, "preamp", shows (at + "/preampgain", s.at (at + "/preampgain"))); put (o, "48v", s.at (at + "/48v") > 0.5f); put (o, "clipping", s.at (at + "/clip") > 0.5f); }
                auto sends = obj ({});
                for (int a = 1; a <= 8; ++a) if (s.has (at + "/aux" + String (a))) put (sends, name ("aux/ch" + String (a)), s.at (at + "/assign_aux" + String (a), 1) > 0.5f ? shows (at + "/aux" + String (a), s.at (at + "/aux" + String (a))) : String ("muted"));
                put (o, "in_mixes", sends);
                (String (kind) == "line" ? in : fx).add (o);
            }
        for (int c = 1; s.has ("aux/ch" + String (c) + "/volume"); ++c) { const auto at = "aux/ch" + String (c); mixes.add (obj ({ { "name", name (at) }, { "fader", shows (at + "/volume", s.at (at + "/volume")) }, { "muted", s.at (at + "/mute") > 0.5f } })); }
        auto text = [&] (const String& k) { const auto i = s.texts.find (k); return i == s.texts.end() ? String() : i->second; };
        return obj ({ { "ok", true }, { "answer", obj ({ { "inputs", in }, { "fx_returns", fx }, { "mixes", mixes }, { "main", obj ({ { "fader", shows ("main/ch1/volume", s.at ("main/ch1/volume")) }, { "muted", s.at ("main/ch1/mute") > 0.5f } }) },
            { "phones_1", shows ("global/phones1_src", s.at ("global/phones1_src")) }, { "phones_2", shows ("global/phones2_src", s.at ("global/phones2_src")) }, { "spdif", shows ("global/spdif_src", s.at ("global/spdif_src")) },
            { "sample_rate", text ("global/samplerate") }, { "note", "dB for faders and sends is close from -9 up, and a guess below that. DAW 1 and 2 are the PC's outputs 1 and 2, and so on" } }) } });
    }

    //---------------- set_192
    auto* list = w["changes"].getArray();
    if (list == nullptr || list->isEmpty()) return fail ("Nothing to change");
    if (list->size() > 200) return fail ("200 changes at once is the most");
    Moves moves;
    for (auto& c : *list)
    {
        const String control = c["control"].toString().trim().toLowerCase();
        String key = c["setting"].toString().trim();
        const var v = c["to"];
        if (key.isEmpty())
        {
            const String who = c["channel"];
            if (control == "phones 1" || control == "phones 2") key = "global/phones" + control.getLastCharacters (1) + "_src";
            else if (control == "spdif") key = "global/spdif_src";
            else
            {
                const auto at = strip (s, who);
                if (at.isEmpty()) return fail ("The Studio 192 has no channel called " + who + ". get_192 has the names. Nothing was changed");
                if (control == "send" || control == "send mute" || control == "send pan")
                {
                    const auto mix = strip (s, c["mix"]);
                    if (! mix.startsWith ("aux/ch")) return fail ("The Studio 192 has no mix called " + c["mix"].toString() + ". Nothing was changed");
                    const auto n = mix.fromFirstOccurrenceOf ("ch", false, false);
                    key = at + (control == "send" ? "/aux" + n : control == "send pan" ? "/aux" + n + "_pan" : "/assign_aux" + n);
                }
                else
                {
                    static const std::map<String, const char*> names { { "fader", "volume" }, { "mute", "mute" }, { "solo", "solo" }, { "pan", "pan" }, { "preamp", "preampgain" }, { "48v", "48v" }, { "polarity", "polarity" } };
                    const auto i = names.find (control);
                    if (i == names.end()) return fail ("Don't know the control " + control + ". Nothing was changed");
                    key = at + "/" + i->second;
                }
            }
        }
        if (! s.has (key)) return fail ("The Studio 192 has no " + key + ". Nothing was changed");
        if (leaveAlone (key)) return fail (key + " is left alone: it isn't known what setting it does. Use Universal Control for that one. Nothing was changed");
        const bool plain = c["setting"].toString().trim().isNotEmpty(), number = v.isDouble() || v.isInt() || v.isInt64();
        float to;
        if (v.isBool()) to = (bool) v != (control == "send mute") ? 1.0f : 0.0f;         // a muted send is one that isn't assigned
        else if (key.endsWith ("_src") && v.isString()) { const int i = sources.indexOf (v.toString().trim(), true); if (i < 0) return fail ("Pick from " + sources.joinIntoString (", ") + ". Nothing was changed"); to = (float) i / 8; }
        else if (! number || ! std::isfinite ((double) v)) return fail ("Give " + key + " a number, or true or false. Nothing was changed");
        else if (plain) { to = (float) (double) v; if (to < 0 || to > 1) return fail ("With setting, to is from 0 to 1. Nothing was changed"); }
        else if (isLevel (key)) to = toRaw (juce::jlimit (-96.0f, 10.0f, (float) (double) v));
        else if (isGain (key)) to = std::round (juce::jlimit (0.0f, 60.0f, (float) (double) v)) / 60;
        else if (control.endsWith ("pan")) to = (juce::jlimit (-1.0f, 1.0f, (float) (double) v) + 1) / 2;
        else return fail ("Give " + control + " true or false. Nothing was changed");
        std::erase_if (moves, [&] (auto& m) { return m.key == key; });          // the last one asked for wins
        moves.push_back ({ key, to, isLevel (key) || isGain (key) });
        if (const auto other = partner (s, key); ! plain && other.isNotEmpty())
        {
            std::erase_if (moves, [&] (auto& m) { return m.key == other; });
            moves.push_back ({ other, to, isLevel (other) });
        }
    }
    State before, after;
    if (const auto e = change (moves, before, after); e.isNotEmpty()) return fail (e);
    return changed (moves, before, after, did);
}
