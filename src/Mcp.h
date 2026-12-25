// Claude's way in: this program run with --mcp talks to Claude Desktop and passes what it asks on to the mixer that's open.
#pragma once
#include <juce_core/juce_core.h>

namespace mcp
{
int run (const juce::File& settingsFolder, int port);        // until Claude closes it. port 0: whatever the open mixer is using
int setUp (bool remove);                                     // adds this program to Claude Desktop's settings, or takes it out
juce::var answer (const juce::var& request, const std::function<juce::var (const juce::var&)>& ask);     // one message. Void when there's nothing to say back
}
