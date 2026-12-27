// The Studio 192's own mixer, the one in Universal Control: reading it and changing it, for Claude only.
// It goes through PreSonus's own background service on this PC, over UCNET. Notes on that are in docs/STUDIO192.md.
// Nothing stays connected: each ask signs on, does its work, looks again to see what really changed, and leaves.
#pragma once
#include <juce_core/juce_core.h>
#include <map>
#include <memory>
#include <vector>

class Desk192
{
public:
    // port: the service's, or 0 to look for it. Only tests give one.
    explicit Desk192 (int fixedPort = 0) : fixed (fixedPort) {}

    // {tool, with} as Claude asks it. {ok, answer} or {ok, error}. did: what to tell Glen, empty if nothing changed.
    // Usually takes a few seconds, up to half a minute if the 192 is slow, so never on the message thread.
    juce::var ask (const juce::var& request, juce::String& did);
    static bool knows (const juce::String& tool) { return tool == "get_192" || tool == "set_192" || tool == "undo_192"; }

    // Faders and sends. Straight from -9 dB up, which fits what's been read off it. Below that it's a guess from the StudioLive's.
    static float toDb (float raw);
    static float toRaw (float db);

    struct State
    {
        std::map<juce::String, float> numbers;          // line/ch1/volume and so on, all 0 to 1
        std::map<juce::String, juce::String> texts;
        std::vector<juce::String> order;                // as the 192 lists them
        float at (const juce::String& key, float otherwise = 0) const { const auto i = numbers.find (key); return i == numbers.end() ? otherwise : i->second; }
        bool has (const juce::String& key) const { return numbers.count (key) > 0; }
    };
    static juce::MemoryBlock packet (int to, const char* code, const void* data, size_t size);
    static bool unpack (const void* zipped, size_t size, State& into);      // the block that holds every setting

private:
    struct Move { juce::String key; float to; bool level; };       // level: louder is faded up
    using Moves = std::vector<Move>;

    int findPort() const;
    juce::String signOn (std::unique_ptr<juce::StreamingSocket>&, State&);
    juce::String read (State&);
    juce::String change (const Moves&, std::unique_ptr<juce::StreamingSocket>, State& before, State& after);
    juce::var changed (const Moves&, const State& before, const State& after, juce::String& did);

    int fixed;
    int address = 0x69;                                  // the mixer's, as last found
    juce::CriticalSection busy;
    std::vector<Moves> undos;
};
