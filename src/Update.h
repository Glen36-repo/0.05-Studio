// Updates: looks for a newer release on GitHub, and installs it when Glen presses Update. The same design as Auto Mix Live's
// auto_mix/update.py. The repo is public, so it needs no key: GitHub answers 60 times an hour for each home, so it looks once
// when it opens and when asked.
// Each program only sees its own releases, by the tag and the file's name (Which.h).
// Handing over: the installer makes the mutex 0.05StudioMixUpdate (0.05PluginHostUpdate) once Windows has had its Yes, then waits for
// 0.05StudioMixClosing (0.05PluginHostClosing), which this program holds until it has really gone, installs, and opens the new one (studio-mix.iss).
#pragma once
#include <juce_core/juce_core.h>
#include <functional>
#include <memory>

class Update
{
public:
    // inTheWay: why it can't close now, or nothing. closing: true once the installer is asked for (nothing may start), false
    // if it came to nothing. close: ends the program. changed: something the screen shows is different.
    struct Hooks { std::function<juce::String()> inTheWay; std::function<void (bool)> closing; std::function<void()> close, changed; };

    Update (const juce::File& folder, bool real, Hooks);     // a pretend mixer doesn't look, unless a test says where
    ~Update();
    juce::String check();                                // these two: what went wrong, or nothing. Not on the message thread
    juce::String install();                              // starts it and comes back. toVar says how it's going
    juce::var toVar() const;                             // {on, found, state, text, looked}

    static bool newer (const juce::String& a, const juce::String& b);       // is a after b
private:
    struct State;
    std::shared_ptr<State> s;                            // shared with the threads, which may outlive this
};
