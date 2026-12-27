// Opens the mixer again if it crashes. A second copy of the program (--watch) waits for the first to end, and starts it
// again unless it was closed: by its window, by an installer, or from Task Manager.
#pragma once
#include "Mixer.h"

class Again : private juce::Timer
{
public:
    Again (Mixer&, const juce::File& folder);            // starts the second copy, so make this before anything listens on a port
    ~Again() override { closing(); }
    void closing();                                      // it's meant to end now, whatever happens on the way out
    void comeBack();                                     // after a crash: puts the lock, the phones and the sound back

    static void watch (int pid, const juce::File& folder);      // the second copy's whole job. Any thread but the message thread
private:
    void timerCallback() override;
    Mixer& mixer;
    const juce::File running;
    juce::var wrote, crashes;
};
