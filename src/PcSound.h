// What Windows is playing, Spotify say, for a channel to listen to. While the mixer has the Studio 192 open, its driver
// lets nothing else through, so this takes a copy of whatever goes to Windows' own output and hands it to the mixer.
#pragma once
#include "PcFeed.h"
#include <juce_core/juce_core.h>

class PcSound : private juce::Thread
{
public:
    explicit PcSound (const juce::File& pretend);        // pretend: a made-up tone while this file is there, never Windows. An empty one is the real thing
    ~PcSound() override;

    void want (bool on, double rate);                    // message thread, as often as you like. rate: the sound card's
    juce::var toVar() const;                             // {from, problem}
    int changes() const { return count; }                // goes up when that has changed

    const float* const* block (int n);                   // audio thread: two channels, or nothing

private:
    void run() override;
    void listen();
    void open (double from);
    void say (const juce::String& from, const juce::String& problem);

    const juce::File pretend;
    std::atomic<double> rate { 0 };
    std::atomic<int> count { 0 };
    juce::SpinLock lock;                                 // the audio thread only ever tries it
    std::unique_ptr<PcFeed> feed;                        // swapped by this thread
    static constexpr int most = 8192;
    std::vector<float> out[2] { std::vector<float> (most), std::vector<float> (most) };
    const float* ptrs[2] { out[0].data(), out[1].data() };
    juce::CriticalSection words;
    juce::String from, problem;
};
