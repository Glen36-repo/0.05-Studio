// Opens a plugin in a separate copy of this program first, so one that crashes takes that copy down and not the mix.
#pragma once
#include <juce_audio_processors/juce_audio_processors.h>

namespace trial
{
// Any thread but the message thread. Returns what went wrong, or nothing. Every try is noted in plugin-tries.txt.
juce::String run (const juce::PluginDescription&, double rate, int block, const juce::File& folder, const std::function<bool()>& stop);

// What the separate copy does: opens the plugin in `in`, sends silence through it, and writes how far it got to `out`.
void child (const juce::File& in, const juce::File& out);
}
