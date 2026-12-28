// The band's tablet: the Plugin Host's own way in for it, off until Glen turns it on (Glen, 28/12/2026). Studio Mix Live hasn't got one,
// and this isn't the phones' way in.
// - Home network only. A tablet is added once, with a PIN that's only on this PC's screen, works once and lasts five minutes.
//   It gets a long random key, and only a hash of that is kept.
// - It can work what's already in the racks: levels, mutes, dry, big knobs, a plugin's settings, on and off, A and B, undo. It
//   can't turn the sound on or off, add or take out plugins, or change limits, patching, scenes or the sound card. Lock stops it.
#pragma once
#include "Mixer.h"
#include <httplib.h>
#include <thread>

class Tablet
{
public:
    using Runner = std::function<juce::var (std::function<juce::var()>)>;    // runs something on the message thread and waits
    Tablet (Mixer&, const juce::File& data, int port, Runner);
    ~Tablet();
    juce::String act (const juce::var& w);               // from this PC's screen: {what: on, off, pin, forget, id}. What went wrong, or nothing
    juce::var toVar();                                   // {on, port, pin, left, tablets}
    static constexpr int port = 8830;
private:
    bool open();
    void close();
    void save();
    bool knows (const httplib::Request&);
    juce::String pair (const juce::String& pin, const juce::String& name);   // the key, or nothing
    juce::var view();
    juce::String undoes (const juce::var& state) const;  // what Undo would put back, or nothing if that isn't the tablet's to undo
    juce::var press (const juce::String& what, const juce::var& w);

    Mixer& mixer;
    juce::File file;
    int wantPort, at = 0;
    Runner run;
    juce::CriticalSection lock;
    bool on = false;
    juce::Array<juce::var> tablets;                      // {key (hashed), name, when}
    juce::String pin;
    juce::uint32 pinEnds = 0;
    int tries = 0;
    std::unique_ptr<httplib::Server> way;
    std::thread thread;
};
