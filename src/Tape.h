// Records the inputs, each to its own file, the main output, or both, and plays a rehearsal back through the mixer as if the band were there.
#pragma once
#include <juce_audio_formats/juce_audio_formats.h>

class Tape
{
public:
    struct Track { juce::String id, name; int first = 0; bool stereo = false; };

    explicit Tape (const juce::File& folder);
    ~Tape();

    // message thread. These return what went wrong, or nothing.
    juce::String record (const juce::String& name, const std::vector<Track>&, bool mainToo, double rate);
    juce::String keepIn (const juce::File&);             // where recordings go from now on. Ones already made stay where they are
    void startIn (const juce::File& f) { const juce::ScopedLock m (meta); folder = f; list = juce::var(); }     // as saved, even if its drive isn't in yet
    juce::File where() const { const juce::ScopedLock m (meta); return folder; }
    void stopRecording();
    juce::String play (const juce::String& take, const std::map<juce::String, int>& patch, double rate, int block);
    void stopPlaying();
    void seek (double secs);
    juce::String remove (const juce::String& take);
    void check();                                        // ends of files, a full disk. Call it now and then
    juce::var toVar();                                   // the list, only looked up again when it changes
    juce::var progress();
    bool recording() const { return isRecording; }
    bool playing() const { return isPlaying; }
    juce::String problem;                                // why it stopped by itself

    // audio thread
    const float* const* before (const float* const* in, int& numIn, int n);   // what the mixer should hear instead of the inputs
    void after (const float* const* in, int numIn, const float* const* main, int n);

private:
    struct Writer { std::unique_ptr<juce::AudioFormatWriter::ThreadedWriter> file; int first; bool stereo, main; };
    struct Reader { std::unique_ptr<juce::BufferingAudioReader> file; int first, chans; };
    juce::File folder;                                   // changed on the message thread, with meta held
    bool seen = false;                                   // it was there when the list was made
    juce::TimeSliceThread disk { "recorder" };
    juce::SpinLock lock;                                 // the audio thread only ever tries it
    std::vector<Writer> writers;
    std::vector<Reader> readers;
    std::vector<std::vector<float>> played;
    std::vector<const float*> ptrs;
    std::atomic<bool> isRecording { false }, isPlaying { false };
    std::atomic<juce::int64> done { 0 }, at { 0 };
    std::atomic<int> lost { 0 };
    juce::int64 length = 0;
    double rate = 48000;
    juce::File now;
    mutable juce::CriticalSection meta;                          // the list and what's playing, which the screen's requests read
    juce::var info, list;
    juce::String playingId;
    int size = 0;
};
