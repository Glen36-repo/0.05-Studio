// Asks Home Assistant to turn the speakers on or off, through a webhook. What gets switched is up to Home Assistant.
// The address works like a password: it's kept in a file of its own, and never shown, logged or given to Claude.
#pragma once
#include <juce_core/juce_core.h>

class Speakers
{
public:
    explicit Speakers (const juce::File& folder);
    juce::String use (const juce::String& address);      // nothing to forget it. Returns what went wrong, or nothing
    juce::String send (bool on);                         // waits for an answer, so not on the message thread
    juce::var toVar() const;                             // {set, at, last}: at is only the first part of the address

private:
    struct Place { juce::String host, path; int port = 80; };
    static juce::String read (const juce::String& address, Place&);
    const juce::File file;
    mutable juce::CriticalSection lock;
    Place place;
    juce::var last;                                      // what was last asked for, as nothing says if it's still so
};
