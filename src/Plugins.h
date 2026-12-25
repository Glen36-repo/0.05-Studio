// Finding VST3 plugins. Each file is opened in a separate copy of this program, so one that crashes only fails itself.
#pragma once
#include <juce_audio_processors/juce_audio_processors.h>

class Plugins : private juce::Thread
{
public:
    explicit Plugins (const juce::File& dataFolder);
    ~Plugins() override;

    void scan (bool again);                              // again: also the ones that failed or haven't changed
    void cancel() { signalThreadShouldExit(); }
    bool scanning() const { return isThreadRunning(); }

    juce::var toVar() const;                             // the list for the screen
    juce::var progress() const;
    std::unique_ptr<juce::PluginDescription> find (const juce::String& id) const;

    juce::AudioPluginFormatManager formats;
    std::function<void()> onChange;                      // called from the scan
    juce::StringArray extraFolders;

    // What the separate copy does: writes what it finds in one file as XML.
    static int scanOne (const juce::String& file, const juce::File& out);

private:
    void run() override;
    void save() const;
    struct Found { juce::int64 when = 0; bool ok = false; juce::String why; juce::OwnedArray<juce::PluginDescription> list; };
    juce::File store;
    mutable juce::CriticalSection lock;
    std::map<juce::String, std::shared_ptr<Found>> files;
    juce::String now;
    int done = 0, total = 0;
    std::atomic<bool> all { false };
};
