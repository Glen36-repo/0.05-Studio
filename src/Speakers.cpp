#include "Speakers.h"
#include "Json.h"
#include <httplib.h>
using juce::String; using juce::var;
using namespace json;

Speakers::Speakers (const juce::File& folder) : file (folder.getChildFile ("speakers.json"))
{
    if (Place p; read (juce::JSON::parse (file)["webhook"].toString(), p).isEmpty()) place = p;
}

// Only somewhere on the home network, as it's sent without encryption.
String Speakers::read (const String& address, Place& p)
{
    const auto a = address.trim();
    if (a.startsWithIgnoreCase ("https://")) return "Use Home Assistant's address on your home network, the one that starts with http://";
    if (! a.startsWithIgnoreCase ("http://") || a.containsAnyOf (" \t\r\n@?#")) return "That doesn't look like a webhook address. It's like http://homeassistant.local:8123/api/webhook/ and then its name";
    const auto rest = a.substring (7), where = rest.upToFirstOccurrenceOf ("/", false, false);
    p.path = rest.substring (where.length());
    p.host = where.upToFirstOccurrenceOf (":", false, false).toLowerCase();
    p.port = where.contains (":") ? where.fromFirstOccurrenceOf (":", false, false).getIntValue() : 80;
    if (! p.path.startsWith ("/api/webhook/") || p.path.length() < 14) return "The address has to have /api/webhook/ and then the webhook's name";
    if (p.host.isEmpty() || p.host.containsAnyOf ("[]") || p.port < 1 || p.port > 65535) return "That address isn't right";
    bool home = ! p.host.containsChar ('.') || p.host.endsWith (".local") || p.host.endsWith (".lan") || p.host.endsWith (".home") || p.host.endsWith (".home.arpa") || p.host.endsWith (".internal");
    if (p.host.containsOnly ("0123456789."))
    {
        const juce::IPAddress ip (p.host);
        const auto* n = ip.address;
        home = ip.toString() == p.host && (n[0] == 10 || n[0] == 127 || (n[0] == 192 && n[1] == 168) || (n[0] == 172 && n[1] >= 16 && n[1] < 32));
    }
    return home ? String() : String ("That address isn't on your home network");
}

String Speakers::use (const String& address)
{
    Place p;
    if (address.trim().isNotEmpty()) if (const auto e = read (address, p); e.isNotEmpty()) return e;
    const juce::ScopedLock l (lock);
    if (p.host.isEmpty() ? file.existsAsFile() && ! file.deleteFile() : ! file.replaceWithText (juce::JSON::toString (obj ({ { "webhook", address.trim() } })))) return "Couldn't save the address. Is the disk full?";
    place = p;
    last = var();
    return {};
}

String Speakers::send (bool on)
{
    Place p;
    { const juce::ScopedLock l (lock); p = place; }
    if (p.host.isEmpty()) return "Put Home Assistant's webhook address in Setup first";
    httplib::Client http (p.host.toStdString(), p.port);
    http.set_connection_timeout (4);
    http.set_read_timeout (6);
    http.set_write_timeout (4);
    const auto r = http.Post (p.path.toStdString(), on ? "{\"speakers\":\"on\"}" : "{\"speakers\":\"off\"}", "application/json");
    if (! r) return "Home Assistant didn't answer";
    if (r->status < 200 || r->status > 299) return "Home Assistant said no (" + String (r->status) + ")";
    const juce::ScopedLock l (lock);
    last = on;
    return {};
}

var Speakers::toVar() const
{
    const juce::ScopedLock l (lock);
    return obj ({ { "set", place.host.isNotEmpty() }, { "at", place.host }, { "last", last } });
}
