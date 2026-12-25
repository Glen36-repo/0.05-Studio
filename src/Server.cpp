#include "Server.h"
#include <WebData.h>
using juce::String; using juce::var;

static void json (httplib::Response& r, const var& v) { r.set_content (juce::JSON::toString (v, true).toStdString(), "application/json"); }

// Runs on the message thread, where plugins and the sound card have to be handled, and waits for the answer.
static var onMessageThread (std::function<var()> f)
{
    struct Job { var answer; juce::WaitableEvent done; };
    auto job = std::make_shared<Job>();
    if (! juce::MessageManager::callAsync ([job, f] { job->answer = f(); job->done.signal(); })) return Mixer::fail ("Closing");
    if (! job->done.wait (180000)) return Mixer::fail ("That's taking too long. Check for a plugin's own message window.");
    return job->answer;
}

Server::Server (Mixer& m, int port, juce::File folder) : mixer (m)
{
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

    http.Get ("/api/state", [this] (auto&, auto& r) { auto s = mixer.state(); s.getDynamicObject()->setProperty ("screens", screens.load()); json (r, s); });
    http.Get ("/api/meters", [this] (auto&, auto& r) { json (r, mixer.meters()); });
    http.Get ("/api/plugins", [this] (auto&, auto& r) { json (r, mixer.pluginList()); });
    http.Post ("/api/set", [this] (auto& q, auto& r)
    {
        const auto e = mixer.set (juce::JSON::parse (String::fromUTF8 (q.body.data(), (int) q.body.size())));
        json (r, e.isEmpty() ? juce::JSON::parse ("{\"ok\":true}") : Mixer::fail (e));
    });
    http.Post ("/api/do", [this] (auto& q, auto& r)
    {
        const var w = juce::JSON::parse (String::fromUTF8 (q.body.data(), (int) q.body.size()));
        json (r, w.isObject() ? onMessageThread ([this, w] { return mixer.act (w); }) : Mixer::fail ("Didn't understand that"));
    });
    http.Get ("/(.*)", [this, folder] (auto& q, auto& r)
    {
        String name = q.matches[1].str();
        if (name == "app.js") ++screens;
        if (name.isEmpty()) name = "index.html";
        const char* type = name.endsWith (".html") ? "text/html; charset=utf-8" : name.endsWith (".css") ? "text/css" : name.endsWith (".js") ? "text/javascript" : name.endsWith (".woff2") ? "font/woff2" : "application/octet-stream";
        r.set_header ("Cache-Control", "no-store");
        if (folder.isDirectory() && ! name.containsAnyOf ("/\\"))
        {
            juce::MemoryBlock b;
            if (folder.getChildFile (name).loadFileAsData (b)) { r.set_content ((const char*) b.getData(), b.getSize(), type); return; }
        }
        for (int i = 0; i < web::namedResourceListSize; ++i)
            if (name == web::getNamedResourceOriginalFilename (web::namedResourceList[i]))
            {
                int size = 0;
                const auto* d = web::getNamedResource (web::namedResourceList[i], size);
                r.set_content (d, (size_t) size, type);
                return;
            }
        r.status = 404;
    });

    for (int p = port; p < port + 20 && at == 0; ++p) if (http.bind_to_port ("127.0.0.1", p)) at = p;
    if (at != 0) thread = std::thread ([this] { http.listen_after_bind(); });
}

Server::~Server() { http.stop(); if (thread.joinable()) thread.join(); }
