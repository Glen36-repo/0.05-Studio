// How far a compressor is turning the sound down right now, for plugins that say so. VST3 has no standard way, so this
// is PreSonus's, which Studio One and Reaper read too. Pro-C 2, CLA-76, C4 and Renaissance Compressor all have it (tried on the
// studio PC, 27/12/2026). C4's is bigger than what really comes off, maybe its bands added up.
#pragma once
#include <juce_audio_processors/juce_audio_processors.h>

class Reduction
{
public:
    explicit Reduction (juce::AudioPluginInstance&);     // message thread, as everything here
    ~Reduction();
    bool known() const { return info != nullptr; }
    float read() const;                                  // dB, 0 or below
    void forget() { info = nullptr; }                    // it has crashed, so don't touch it again
private:
    void* info = nullptr;
    JUCE_DECLARE_NON_COPYABLE (Reduction)
};
