#include "Server.h"
#include "Startup.h"
#include <WebData.h>
using juce::String; using juce::var;

static void json (httplib::Response& r, const var& v) { r.set_content (juce::JSON::toString (v, true).toStdString(), "application/json"); }

// Where phones can find this PC, likeliest first.
static var addresses()
{
    juce::Array<var> a;
    for (auto& ip : juce::IPAddress::getAllAddresses (false))
        if (const auto s = ip.toString(); s.startsWith ("192.168.") || s.startsWith ("10.") || s.startsWith ("172.") || s.startsWith ("169.254.")) a.insert (s.startsWith ("192.168.") ? 0 : -1, s);
    return a;
}

static bool asset (const String& name, const char* type, httplib::Response& r)
{
    for (int i = 0; i < web::namedResourceListSize; ++i)
        if (name == web::getNamedResourceOriginalFilename (web::namedResourceList[i]))
        {
            int size = 0;
            const auto* d = web::getNamedResource (web::namedResourceList[i], size);
            r.set_content (d, (size_t) size, type);
            return true;
        }
    return false;
}

// Runs on the message thread, where plugins and the sound card have to be handled, and waits for the answer.
static std::atomic<bool> closing { false };              // the program is shutting: nothing more is started, and nobody waits
static var onMessageThread (std::function<var()> f)
{
    struct Job { var answer; juce::WaitableEvent done; };
    auto job = std::make_shared<Job>();
    if (closing || ! juce::MessageManager::callAsync ([job, f] { if (! closing) job->answer = f(); job->done.signal(); })) return Mixer::fail ("Closing");
    for (int i = 0; i < 1800; ++i)
    {
        if (job->done.wait (100)) return closing ? Mixer::fail ("Closing") : job->answer;
        if (closing) return Mixer::fail ("Closing");
    }
    return Mixer::fail ("That's taking too long. Check for a plugin's own message window.");
}

// Lock is for the whole mixer, not just the screen that pressed it. These still work.
static bool worksWhenLocked (const String& what) { return juce::StringArray { "stop", "lock", "sound", "noted", "clearLate", "previewScene", "tuneSee", "tuneStop", "crash" }.contains (what); }
static const char* const lockedText = "The mixer is locked. Unlock it at the top right";

Server::Server (Mixer& m, const juce::File& data, int port, juce::File folder, int port192, int tabletPort) : mixer (m), desk (port192), speakers (data),
    update (data, ! (bool) m.state()["pretend"], { [&m] { return m.whyNotClose(); }, [&m] (bool on) { m.aboutToClose (on); },
            [] { juce::MessageManager::callAsync ([] { if (auto* a = juce::JUCEApplicationBase::getInstance()) a->quit(); }); }, [&m] { m.changed(); } }), real192 (port192 > 0 || ! (bool) m.state()["pretend"])
{
    closing = false;
    // Only pages this program served may use it, so a web page open in a browser can't touch the mix.
    http.set_pre_routing_handler ([] (const httplib::Request& q, httplib::Response& r)
    {
        const auto host = String (q.get_header_value ("Host")).upToFirstOccurrenceOf (":", false, false);
        const auto origin = q.get_header_value ("Origin");
        const bool ours = (host == "127.0.0.1" || host == "localhost") && (origin.empty() || origin == "http://" + q.get_header_value ("Host"));
        if (ours && (q.method == "GET" || q.get_header_value ("X-Studio") == "1")) return httplib::Server::HandlerResponse::Unhandled;
        r.status = 403;
        return httplib::Server::HandlerResponse::Handled;
    });
    http.set_payload_max_length (1 << 20);
    http.set_keep_alive_max_count (100000);
    http.set_tcp_nodelay (true);

    http.Get ("/api/state", [this] (auto&, auto& r) { auto s = mixer.state(); s.getDynamicObject()->setProperty ("screens", screens.load()); s.getDynamicObject()->setProperty ("inWindow", windowed.load()); s.getDynamicObject()->setProperty ("speakers", speakers.toVar()); s.getDynamicObject()->setProperty ("update", update.toVar()); if (tablet) s.getDynamicObject()->setProperty ("tablet", tablet->toVar()); auto a = addresses(); if ((bool) s["pretend"]) a.append ("127.0.0.1"); s.getDynamicObject()->setProperty ("addresses", a); json (r, s); });
    http.Get ("/api/meters", [this] (auto&, auto& r) { json (r, mixer.meters()); });
    http.Get ("/api/plugins", [this] (auto&, auto& r) { json (r, mixer.pluginList()); });
    http.Post ("/api/set", [this] (auto& q, auto& r)
    {
        if (mixer.isLocked()) { json (r, Mixer::fail (lockedText)); return; }
        const auto e = mixer.set (juce::JSON::parse (String::fromUTF8 (q.body.data(), (int) q.body.size())));
        json (r, e.isEmpty() ? juce::JSON::parse ("{\"ok\":true}") : Mixer::fail (e));
    });
    http.Post ("/api/do", [this] (auto& q, auto& r)
    {
        const var w = juce::JSON::parse (String::fromUTF8 (q.body.data(), (int) q.body.size()));
        if (w.isObject() && mixer.isLocked() && ! worksWhenLocked (w["do"].toString())) { json (r, Mixer::fail (lockedText)); return; }
        if (tablet && w["do"].toString() == "tablet")
        {
            const auto e = tablet->act (w);
            mixer.changed();
            json (r, e.isEmpty() ? juce::JSON::parse ("{\"ok\":true}") : Mixer::fail (e));
            return;
        }
        if (const auto what = w["do"].toString(); (! mixer.host && (what == "speakers" || what == "speakersAt")) || what == "updateCheck" || what == "updateNow")    // waits on the network, so not on the message thread
        {
            const auto e = what == "speakers" ? switchSpeakers ((bool) w["on"]) : what == "speakersAt" ? speakers.use (w["address"])
                : what == "updateCheck" ? update.check() : update.install();
            mixer.changed();
            json (r, e.isEmpty() ? juce::JSON::parse ("{\"ok\":true}") : Mixer::fail (e));
            return;
        }
        if (const auto what = w["do"].toString(); what == "addPlugin" || what == "retryPlugin")
            if (const auto e = mixer.tryFirst (w, [] { return closing.load(); }); e.isNotEmpty()) { json (r, Mixer::fail (e)); return; }
        json (r, w.isObject() ? onMessageThread ([this, w] { return mixer.act (w); }) : Mixer::fail ("Didn't understand that"));
    });
    http.Post ("/api/claude", [this] (auto& q, auto& r)
    {
        if (mixer.host) { json (r, Mixer::fail ("Claude can't work the Plugin Host yet")); return; }
        const var w = juce::JSON::parse (String::fromUTF8 (q.body.data(), (int) q.body.size()));
        if (w["tool"].toString() == "get_levels")        // the loudest of a few seconds, as one look could fall between notes
        {
            const double secs = w["with"].hasProperty ("seconds") ? juce::jlimit (1.0, 10.0, (double) w["with"]["seconds"]) : 3.0;
            json (r, loudest (secs));
            return;
        }
        if (Desk192::knows (w["tool"]))                  // waits on the network, so not on the message thread
        {
            const bool looks = w["tool"].toString() == "get_192";
            if (! looks && ! mixer.claudeMayChange()) { json (r, Mixer::fail ("Glen has set Claude to look only, in Setup")); return; }
            if (! looks && mixer.isLocked()) { json (r, Mixer::fail ("The mixer is locked. Glen can unlock it at the top right")); return; }
            if (! real192) { json (r, Mixer::fail ("This is the pretend mixer, so it leaves the Studio 192 alone")); return; }
            String did;
            const auto a = desk.ask (w, did);
            if (did.isNotEmpty()) mixer.tell (did);
            json (r, a);
            return;
        }
        if (w["tool"].toString() == "switch_speakers")
        {
            const auto to = w["with"]["to"].toString();
            if (! mixer.claudeMayChange()) { json (r, Mixer::fail ("Glen has set Claude to look only, in Setup")); return; }
            if (mixer.isLocked()) { json (r, Mixer::fail ("The mixer is locked. Glen can unlock it at the top right")); return; }
            if (to != "on" && to != "off") { json (r, Mixer::fail ("to is on or off")); return; }
            if (const auto e = switchSpeakers (to == "on"); e.isNotEmpty()) { json (r, Mixer::fail (e)); return; }
            mixer.tell ("asked Home Assistant to turn the speakers " + to);
            auto* o = new juce::DynamicObject();
            o->setProperty ("ok", true); o->setProperty ("answer", "Home Assistant was asked to turn the speakers " + to + ". It doesn't say whether they did." + (to == "off" ? " This program's sound is off too." : ""));
            json (r, var (o));
            return;
        }
        if (w["tool"].toString() == "add_plugin" && ! mixer.isLocked())
            if (const auto e = mixer.tryFirst (w["with"], [] { return closing.load(); }); e.isNotEmpty()) { json (r, Mixer::fail (e)); return; }
        if (w["tool"].toString() == "do_action" && w["with"]["action"].toString() == "retryPlugin" && ! mixer.isLocked())
        {
            auto* o = new juce::DynamicObject();
            o->setProperty ("id", w["with"]["who"]);
            if (const auto e = mixer.tryFirst (var (o), [] { return closing.load(); }); e.isNotEmpty()) { json (r, Mixer::fail (e)); return; }
        }
        json (r, w.isObject() ? onMessageThread ([this, w] { return mixer.claude (w); }) : Mixer::fail ("Didn't understand that"));
    });
    http.Get ("/(.*)", [this, folder] (auto& q, auto& r)
    {
        String name = q.matches[1].str();
        if (name == "app.js") ++screens;
        if (name.isEmpty() && q.has_param ("window")) ++windowed;
        if (name.isEmpty()) name = "index.html";
        const char* type = name.endsWith (".html") ? "text/html; charset=utf-8" : name.endsWith (".css") ? "text/css" : name.endsWith (".js") ? "text/javascript" : name.endsWith (".woff2") ? "font/woff2" : "application/octet-stream";
        r.set_header ("Cache-Control", "no-store");
        if (folder.isDirectory() && ! name.containsAnyOf ("/\\"))
        {
            juce::MemoryBlock b;
            if (folder.getChildFile (name).loadFileAsData (b)) { r.set_content ((const char*) b.getData(), b.getSize(), type); return; }
        }
        if (! asset (name, type, r)) r.status = 404;
    });

    mixer.phones = [this] (bool on) { return phones (on); };
    for (int p = port; p < port + 20 && at == 0; ++p) if (http.bind_to_port ("127.0.0.1", p)) at = p;
    if (at != 0) thread = std::thread ([this] { http.listen_after_bind(); });
    if (mixer.host) tablet = std::make_unique<Tablet> (mixer, data, tabletPort, onMessageThread);
}

// Speakers thump if they're switched with sound going through them: they come on to silence, and go off after a fade.
String Server::switchSpeakers (bool on)
{
    const juce::ScopedTryLock one (switching);
    if (! one.isLocked()) return "Still busy with the last one";
    if (! (bool) speakers.toVar()["set"]) return "Put Home Assistant's webhook address in Setup first";
    if (on)
    {
        for (int i = 0; i < 12 && mixer.soundIsOn(); ++i)
        {
            const auto m = mixer.meters(), s = mixer.state();
            juce::Array<var> outs { s["main"] };
            if (auto* a = s["mixes"].getArray()) outs.addArray (*a);
            for (auto& o : outs)
                if (const var v = m["strips"][juce::Identifier (o["id"].toString())]; (double) v[2] > -60 || (double) v[3] > -60) return "The mixer is playing. Press STOP first, so the speakers don't thump";
            juce::Thread::sleep (50);
        }
        return speakers.send (true);
    }
    const bool was = mixer.soundIsOn();
    if (const auto a = onMessageThread ([this] { return mixer.act (juce::JSON::parse ("{\"do\":\"sound\",\"on\":false,\"over\":1}")); }); ! (bool) a["ok"]) return a["error"];
    juce::Thread::sleep (was ? 1200 : 100);
    if (mixer.soundIsOn()) return "The sound was turned back on, so the speakers were left on";
    const auto e = speakers.send (false);
    return e.isEmpty() || ! was ? e : e + ". The sound is off, but the speakers may still be on";
}

var Server::loudest (double secs)
{
    std::map<String, double> in, out, most, total;       // the last two: how far each compressor turned down
    int looks = 0;
    var last;
    for (int i = 0; i < (int) (secs * 20); ++i)
    {
        last = mixer.meters();
        if (auto* o = last["strips"].getDynamicObject())
            for (auto& [id, v] : o->getProperties())
            {
                const auto k = id.toString();
                auto& a = in.try_emplace (k, -100.0).first->second; auto& b = out.try_emplace (k, -100.0).first->second;
                a = juce::jmax (a, (double) v[0], (double) v[1]); b = juce::jmax (b, (double) v[2], (double) v[3]);
            }
        ++looks;
        if (auto* o = last["less"].getDynamicObject()) for (auto& [id, v] : o->getProperties()) { auto& m = most[id.toString()]; m = juce::jmin (m, (double) v); total[id.toString()] += (double) v; }
        juce::Thread::sleep (50);
    }
    const auto s = mixer.state();
    juce::Array<var> list;
    for (auto* kind : { "inputs", "fx", "mixes", "main" })
    {
        const var v = s[kind];
        juce::Array<var> some;
        if (auto* a = v.getArray()) some = *a; else some.add (v);
        for (auto& x : some)
        {
            const String id = x["id"];
            auto* o = new juce::DynamicObject();
            o->setProperty ("name", x["name"]); o->setProperty ("what", String (kind) == "mixes" ? "monitor speaker" : String (kind) == "inputs" ? "channel" : String (kind) == "fx" ? "FX return" : "main");
            o->setProperty ("in_dbfs", in[id]); o->setProperty ("after_plugins_dbfs", out[id]);
            if (const auto off = last["off"][juce::Identifier (id)]; ! off.isVoid()) o->setProperty ("db_from_target", off);
            juce::Array<var> less;
            if (auto* plugs = x["plugins"].getArray())
                for (auto& p : *plugs)
                    if (const String pid = p["id"]; most.count (pid) > 0)
                    {
                        auto* c = new juce::DynamicObject();
                        c->setProperty ("plugin", p["name"]); c->setProperty ("id", pid); c->setProperty ("most_db", most[pid]); c->setProperty ("average_db", std::round (10 * total[pid] / looks) / 10);
                        less.add (var (c));
                    }
            if (! less.isEmpty()) o->setProperty ("gain_reduction", less);
            list.add (var (o));
        }
    }
    auto* o = new juce::DynamicObject();
    o->setProperty ("listened_seconds", secs); o->setProperty ("sound_is_on", last["sound"]); o->setProperty ("levels", list); o->setProperty ("load_percent", last["load"]); o->setProperty ("slowest_block_percent", last["worst"]); o->setProperty ("dropouts", last["late"]); o->setProperty ("dropouts_in", last["lostIn"]); o->setProperty ("dropouts_out", last["lostOut"]);
    auto* a = new juce::DynamicObject();
    a->setProperty ("ok", true); a->setProperty ("answer", var (o));
    return var (a);
}

Server::~Server() { closing = true; tablet.reset(); mixer.phones = nullptr; phones (false); http.stop(); if (thread.joinable()) thread.join(); }

// Serves one page and one address, and nothing works without a mix's own key. Off until Glen turns it on.
int Server::phones (bool on)
{
    if (way) { way->stop(); if (wayThread.joinable()) wayThread.join(); way.reset(); }
    if (! on) return 0;
    way = std::make_unique<httplib::Server>();
    way->set_pre_routing_handler ([] (const httplib::Request& q, httplib::Response& r)
    {
        const juce::IPAddress a (String (q.remote_addr));
        const bool home = a.address[0] == 127 || a.address[0] == 10 || (a.address[0] == 192 && a.address[1] == 168) || (a.address[0] == 172 && a.address[1] >= 16 && a.address[1] < 32) || (a.address[0] == 169 && a.address[1] == 254);
        if (home && (q.method == "GET" || (q.method == "POST" && q.get_header_value ("X-Studio") == "1"))) return httplib::Server::HandlerResponse::Unhandled;
        r.status = 403;
        return httplib::Server::HandlerResponse::Handled;
    });
    way->set_payload_max_length (20000);
    way->set_tcp_nodelay (true);
    auto page = [] (const char* name, const char* type) { return [name, type] (const httplib::Request&, httplib::Response& r) { r.set_header ("Cache-Control", "no-store"); r.set_header ("Referrer-Policy", "no-referrer"); asset (name, type, r); }; };
    way->Get ("/", page ("phone.html", "text/html; charset=utf-8"));
    way->Get ("/phone.js", page ("phone.js", "text/javascript"));
    auto refuse = [] (httplib::Response& r) { std::this_thread::sleep_for (std::chrono::milliseconds (300)); r.status = 403; };
    way->Get ("/api/me", [this, refuse] (const httplib::Request& q, httplib::Response& r) { const auto v = mixer.phone (String (q.get_header_value ("X-Key"))); if (v.isObject()) json (r, v); else refuse (r); });
    way->Post ("/api/me", [this, refuse] (const httplib::Request& q, httplib::Response& r)
    {
        const String key (q.get_header_value ("X-Key"));
        if (! mixer.phone (key).isObject()) return refuse (r);
        const auto e = mixer.phoneSet (key, juce::JSON::parse (String::fromUTF8 (q.body.data(), (int) q.body.size())));
        json (r, e.isEmpty() ? juce::JSON::parse ("{\"ok\":true}") : Mixer::fail (e));
    });
    int p = 8776;
    while (p < 8786 && ! way->bind_to_port ("0.0.0.0", p)) ++p;
    if (p == 8786) { way.reset(); return 0; }
    wayThread = std::thread ([this] { way->listen_after_bind(); });
    return p;
}
