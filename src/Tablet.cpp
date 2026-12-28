#include "Tablet.h"
#include "Which.h"
#include <juce_cryptography/juce_cryptography.h>
#include <random>
using juce::String; using juce::var;

static void json (httplib::Response& r, const var& v) { r.set_content (juce::JSON::toString (v, true).toStdString(), "application/json"); }
static var obj (std::initializer_list<std::pair<const char*, var>> list) { auto* o = new juce::DynamicObject(); for (auto& [k, v] : list) o->setProperty (k, v); return var (o); }
static String hashOf (const String& key) { return juce::SHA256 (key.toUTF8()).toHexString(); }
// What the tablet may set, taken apart: a rack's level, mute, dry and big knobs, and a plugin on or off
static bool may (const juce::StringArray& p)
{
    return (p.size() == 3 && ((p[0] == "slot" && p[2] == "on") || (p[0].startsWith ("ch") && p[1] == "knob")))
        || (p.size() == 2 && p[0].startsWith ("ch") && juce::StringArray { "fader", "mute", "dry" }.contains (p[1]));
}
// Takes as long whether the first letter's wrong or the last.
static bool same (const String& a, const String& b)
{
    const auto x = a.toStdString(), y = b.toStdString();
    unsigned d = x.size() == y.size() ? 0 : 1;
    for (size_t i = 0; i < juce::jmin (x.size(), y.size()); ++i) d |= (unsigned) (x[i] ^ y[i]);
    return d == 0;
}

Tablet::Tablet (Mixer& m, const juce::File& data, int p, Runner r) : mixer (m), file (data.getChildFile ("tablet.json")), wantPort (p), run (std::move (r))
{
    const var v = juce::JSON::parse (file);
    if (auto* a = v["tablets"].getArray()) for (auto& t : *a) if (t["key"].toString().length() == 64) tablets.add (t);
    if ((bool) v["on"]) on = open();
}
Tablet::~Tablet() { close(); }

void Tablet::save() { file.replaceWithText (juce::JSON::toString (obj ({ { "on", on }, { "tablets", tablets } }))); }

void Tablet::close()
{
    if (way) { way->stop(); if (thread.joinable()) thread.join(); way.reset(); }
    at = 0;
}

String Tablet::act (const var& w)
{
    const String what = w["what"];
    if (what == "on" || what == "off")
    {
        close();
        const bool opened = what == "on" && open();
        const juce::ScopedLock l (lock);
        on = opened; pin = {};
        save();
        return what == "on" && ! opened ? "Something else on this PC is using port " + String (wantPort) : String();
    }
    const juce::ScopedLock l (lock);
    if (what == "pin")
    {
        if (! on) return "Turn the tablet on first";
        std::random_device r;                            // the PC's own secure one
        pin = String (std::uniform_int_distribution<int> (0, 999999) (r)).paddedLeft ('0', 6);
        pinEnds = juce::Time::getMillisecondCounter() + 300000; tries = 5;
        return {};
    }
    if (what == "forget") { tablets.removeIf ([&] (const var& t) { return t["key"].toString().substring (0, 12) == w["id"].toString(); }); save(); return {}; }
    return "Didn't understand that";
}

var Tablet::toVar()
{
    const juce::ScopedLock l (lock);
    const int left = pin.isEmpty() ? 0 : (int) (pinEnds - juce::Time::getMillisecondCounter()) / 1000;
    if (left <= 0) pin = {};
    juce::Array<var> list;
    for (auto& t : tablets) list.add (obj ({ { "id", t["key"].toString().substring (0, 12) }, { "name", t["name"] }, { "when", t["when"] } }));
    return obj ({ { "on", on }, { "port", at }, { "pin", pin }, { "left", juce::jmax (0, left) }, { "tablets", list } });
}

String Tablet::pair (const String& tried, const String& name)
{
    const juce::ScopedLock l (lock);
    if (pin.isEmpty() || (int) (pinEnds - juce::Time::getMillisecondCounter()) <= 0) return {};
    if (! same (tried, pin)) { if (--tries <= 0) pin = {}; return {}; }
    pin = {};
    std::random_device r;
    String key;
    for (int i = 0; i < 8; ++i) key << String::toHexString ((int) r()).paddedLeft ('0', 8);
    tablets.add (obj ({ { "key", hashOf (key) }, { "name", name.trim().substring (0, 30) }, { "when", juce::Time::getCurrentTime().formatted ("%d/%m/%Y") } }));
    while (tablets.size() > 8) tablets.remove (0);
    save();
    return key;
}

bool Tablet::knows (const httplib::Request& q)
{
    const auto said = String (q.get_header_value ("Authorization"));
    if (! said.startsWith ("Bearer ")) return false;
    const auto h = hashOf (said.substring (7).trim());
    const juce::ScopedLock l (lock);
    for (auto& t : tablets) if (same (h, t["key"].toString())) return true;
    return false;
}

bool Tablet::open()
{
    way = std::make_unique<httplib::Server>();
    way->set_pre_routing_handler ([this] (const httplib::Request& q, httplib::Response& r)
    {
        const juce::IPAddress a (String (q.remote_addr));
        const bool home = a.address[0] == 127 || a.address[0] == 10 || (a.address[0] == 192 && a.address[1] == 168) || (a.address[0] == 172 && a.address[1] >= 16 && a.address[1] < 32) || (a.address[0] == 169 && a.address[1] == 254);
        // by address only, so a web page can't get here with a made-up name. The app sends no Origin, web pages do
        const bool named = ! String (q.get_header_value ("Host")).upToLastOccurrenceOf (":", false, false).containsOnly ("0123456789.");
        r.set_header ("Cache-Control", "no-store");
        if (! home || named || q.has_header ("Origin") || (q.method != "GET" && ! (q.method == "POST" && q.get_header_value ("X-Studio") == "1"))) { r.status = 403; return httplib::Server::HandlerResponse::Handled; }
        if (q.path == "/tablet/hello" || q.path == "/tablet/pair" || knows (q)) return httplib::Server::HandlerResponse::Unhandled;
        r.status = 401;
        json (r, Mixer::fail ("This tablet needs adding again: Plugin Host, Setup, Add a tablet"));
        return httplib::Server::HandlerResponse::Handled;
    });
    way->set_payload_max_length (20000);
    way->set_read_timeout (10);
    way->set_tcp_nodelay (true);
    auto body = [] (const httplib::Request& q) { return juce::JSON::parse (String::fromUTF8 (q.body.data(), (int) q.body.size())); };
    way->Get ("/tablet/hello", [this] (auto& q, auto& r) { json (r, obj ({ { "app", "plugin-host" }, { "name", "Plugin Host" }, { "version", mixer.state()["version"] }, { "pc", juce::SystemStats::getComputerName() }, { "known", knows (q) } })); });
    way->Post ("/tablet/pair", [this, body] (auto& q, auto& r)
    {
        const var w = body (q);
        const auto key = pair (w["pin"].toString(), w["name"].toString());
        if (key.isNotEmpty()) { mixer.changed(); json (r, obj ({ { "key", key } })); return; }
        std::this_thread::sleep_for (std::chrono::seconds (1));
        r.status = 401;
        json (r, Mixer::fail ("That PIN is wrong or has run out. Get a new one on the PC"));
    });
    way->Get ("/tablet/state", [this] (auto&, auto& r) { json (r, view()); });
    way->Get ("/tablet/meters", [this] (auto&, auto& r) { const var m = mixer.meters(); json (r, obj ({ { "strips", m["strips"] }, { "sound", m["sound"] }, { "less", m["less"] } })); });
    way->Post ("/tablet/settings", [this, body] (auto& q, auto& r) { const var w = body (q); json (r, w.isObject() ? run ([this, w] { return mixer.plugSettings (w); }) : Mixer::fail ("Didn't understand that")); });
    way->Post (R"(/tablet/do/(\w+))", [this, body] (auto& q, auto& r)
    {
        const var a = press (String (q.matches[1].str()), body (q));
        if (! (bool) a["ok"]) r.status = 409;
        json (r, a);
    });
    if (! way->bind_to_port ("0.0.0.0", wantPort)) { way.reset(); return false; }
    at = wantPort;
    thread = std::thread ([w = way.get()] { w->listen_after_bind(); });
    return true;
}

// Levels, switches and settings, whoever moved them. Never a plugin or a rack that went in or came out: that waits for the PC.
String Tablet::undoes (const var& s) const
{
    const auto [label, key] = mixer.lastUndo();
    if (key.startsWith ("tablet/")) return label;
    const auto all = juce::StringArray::fromTokens (key.trim(), " ", "");
    String name;
    for (auto& at : all)
    {
        const auto p = juce::StringArray::fromTokens (at, "/", "");
        if (! may (p)) return {};
        for (auto& x : *s["inputs"].getArray())
        {
            if (p[0] == "slot") { for (auto& y : *x["plugins"].getArray()) if (y["id"].toString() == p[1]) name = y["name"].toString() + " on or off"; }
            else if (x["id"].toString() == p[0]) name = x["name"].toString() + " " + (p[1] == "fader" ? "level" : p[1] == "knob" ? x["knobs"][p[2].getIntValue()]["name"].toString() : p[1]);
        }
    }
    return all.size() > 1 ? "all dry" : name;
}

// What's in the racks, less anything the tablet has no use for.
var Tablet::view()
{
    const var s = mixer.state();
    juce::Array<var> racks;
    if (auto* a = s["inputs"].getArray())
        for (auto& x : *a)
        {
            juce::Array<var> plugs;
            if (auto* p = x["plugins"].getArray()) for (auto& y : *p) plugs.add (obj ({ { "id", y["id"] }, { "name", y["name"] }, { "maker", y["maker"] }, { "on", y["on"] }, { "fault", y["fault"] } }));
            racks.add (obj ({ { "id", x["id"] }, { "name", x["name"] }, { "part", x["part"] }, { "fader", x["fader"] }, { "mute", x["mute"] }, { "dry", x["dry"] }, { "knobs", x["knobs"] }, { "ab", x["ab"] }, { "plugins", plugs } }));
        }
    return obj ({ { "rev", s["rev"] }, { "sound", s["sound"] }, { "locked", s["locked"] }, { "undo", undoes (s) }, { "note", s["note"] }, { "card", obj ({ { "name", s["card"]["name"] }, { "problem", s["card"]["problem"] } }) }, { "racks", racks } });
}

var Tablet::press (const String& what, const var& w)
{
    if (! w.isObject()) return Mixer::fail ("Didn't understand that");
    if (mixer.isLocked()) return Mixer::fail ("The Plugin Host is locked. Unlock it on its PC");
    if (what == "set")                                   // {at, to}: only these, whatever else the screen itself can set
    {
        const auto p = juce::StringArray::fromTokens (w["at"].toString(), "/", "");
        if (! may (p)) return Mixer::fail ("The tablet can't change that");
        const auto e = mixer.set (juce::Array<var> { obj ({ { "at", w["at"] }, { "to", w["to"] } }) });
        return e.isEmpty() ? obj ({ { "ok", true } }) : Mixer::fail (e);
    }
    if (what == "dry")                                   // every rack at once
    {
        juce::Array<var> all;
        for (const var s = mixer.state(); auto& x : *s["inputs"].getArray()) all.add (obj ({ { "at", x["id"].toString() + "/dry" }, { "to", (bool) w["on"] ? 1 : 0 } }));
        const auto e = all.isEmpty() ? String ("There are no racks") : mixer.set (all);
        return e.isEmpty() ? obj ({ { "ok", true } }) : Mixer::fail (e);
    }
    if (what == "turn") return run ([this, w] { return mixer.turnSetting (w); });
    if (what == "undo" && undoes (mixer.state()).isEmpty()) return Mixer::fail ("Nothing the tablet can undo");
    if (what == "ab" || what == "undo") return run ([this, what, id = w["id"]] { return mixer.act (obj ({ { "do", what }, { "id", id } })); });
    return Mixer::fail ("The tablet can't do that");
}
