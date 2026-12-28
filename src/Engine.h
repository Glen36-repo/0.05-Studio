// The sound: strips, plugin chains, mixes and limits. Knows nothing about files, screens or the sound card.
// process() runs on the audio thread and never locks, waits or allocates. Everything else is called from the message thread.
#pragma once
#include "Reduction.h"
#include "Tune.h"
#include "Clock.h"

constexpr int maxMixes = 8, numFx = 2, maxInputs = 16, numGroups = 3;
constexpr int pcIn = 100;                              // an input number for the PC's own sound (PcSound), left then right. Past any sound card's
constexpr float offDb = -100.0f, topDb = 10.0f;

// A value the screen sets and the sound glides to, so nothing clicks.
struct Param
{
    explicit Param (float v = 0) : target (v), cur (v) {}
    std::atomic<float> target, glide { 0.03f }, from { -1000.0f };
    // startAt: a rise begins no lower than this, so a long fade-in isn't spent below what anyone can hear
    void set (float v, float secs = 0.03f, float startAt = -1000.0f)
    {
        if (juce::exactlyEqual (v, target.load()) && juce::exactlyEqual (secs, glide.load()) && juce::exactlyEqual (startAt, from.load())) return;
        glide = secs; from = startAt; target = v; ++stamp;      // the stamp last: the audio thread reads it first
    }
    float get() const { return target; }
    void start (float v) { target = v; cur = v; ++stamp; } // before the audio thread knows about it

    // audio thread only: the value at the start and the end of this block
    struct Ramp { float from, to; };
    Ramp step (double secs)
    {
        const int s = stamp;
        const float t = target;
        if (s != seen)
        {
            seen = s;
            if (const float f = from; t > cur && cur < f) cur = juce::jmin (f, t);
            perSec = std::abs (t - cur) / juce::jmax (0.001f, glide.load());
        }
        const float was = cur, most = perSec * (float) secs;
        cur = std::abs (t - cur) <= most ? t : cur + (t > cur ? most : -most);
        return { was, cur };
    }
private:
    std::atomic<int> stamp { 0 };
    float cur, perSec = 0;
    int seen = 0;
};

inline float dbGain (float db) { return db <= offDb + 0.5f ? 0.0f : std::pow (10.0f, db * 0.05f); }

// One plugin in a chain.
struct Slot : private juce::AudioProcessorListener
{
    enum Fault { fine, crashed, badSound, tooLoud };
    ~Slot() override;
    juce::String id;
    juce::PluginDescription desc;
    std::unique_ptr<juce::AudioPluginInstance> inst;    // empty if it couldn't be loaded
    std::unique_ptr<Reduction> reduction;                // empty if it doesn't say how far it turns down
    std::atomic<float> less { 0 };                       // that, in dB, 0 or below
    void lookAtReduction (bool quiet);                   // message thread. Quiet: nothing's coming in
    juce::String problem;                                // why it couldn't
    juce::MemoryBlock keptState;                         // its settings when they were last read
    std::atomic<bool> stale { true };                    // they've changed since
    std::atomic<bool> hold { false };                    // the audio thread leaves it alone
    Param on { 1.0f };
    std::atomic<int> fault { fine };
    std::atomic<int> latency { 0 }, measured { -1 };     // samples: what it says, and what we measured
    std::atomic<bool> changed { false };
    std::atomic<int> lane { 0 };                         // 0 before the split, 1 and 2 its two sides, 3 after it
    std::atomic<int> moved { -1 };                       // which of its own settings was last moved
    juce::AudioBuffer<float> work;
    juce::MidiBuffer midi;

    bool working() const { return inst != nullptr && fault == fine; }
    bool active() const { return working() && on.get() > 0.5f; }
    int delay() const { return juce::jmax (latency.load(), measured.load()); }
    void prepare (double rate, int block);
    void take (std::unique_ptr<juce::AudioPluginInstance>);
private:
    void audioProcessorParameterChanged (juce::AudioProcessor*, int which, float) override;
    void audioProcessorChanged (juce::AudioProcessor*, const ChangeDetails& d) override { stale = true; if (d.latencyChanged) changed = true; }
};

struct Meter
{
    std::atomic<float> peak[2] { 0.0f, 0.0f };
    void feed (int ch, float p, float fall) { peak[ch] = juce::jmax (p, peak[ch].load() * fall); }
};

// Splits the sound at a frequency so the two halves add back up flat (Linkwitz-Riley, 24 dB an octave).
struct Crossover
{
    void set (float hz, double rate);
    void run (float* low, float* high, int n, int ch);
    void clear() { for (auto& a : z) for (auto& b : a) for (auto& c : b) c = 0; }
private:
    float at = 0; double was = 0;
    double c[2][5] {}, z[2][4][2] {};                    // channel, the four filters, their memory
};

// The EQ that evens out a speaker: one set of bands for each side of Main, one for a monitor. Never changed once handed over.
struct Tuning
{
    Tuning() : num (++count) {}
    Tuning (const Tuning& o) : on (o.on), num (++count) { for (int i = 0; i < 2; ++i) bands[i] = o.bands[i]; }
    bool on = true;
    std::vector<tune::Band> bands[2];
    const int num;                                       // never used twice
private:
    static inline std::atomic<int> count { 0 };
};

// Runs those on the audio thread. A change fades from the old to the new, so it doesn't click.
struct TuneEq
{
    void run (const Tuning*, juce::AudioBuffer<float>&, int chans, int n, double rate);
private:
    struct Set { tune::Biquad f[2][tune::maxBands]; double z[2][tune::maxBands][2] {}; int size[2] {}; };
    static float one (Set& s, int c, float v)
    {
        double x = v;
        for (int b = 0; b < s.size[c]; ++b) { auto& f = s.f[c][b]; auto& z = s.z[c][b]; const double y = f.b0 * x + z[0]; z[0] = f.b1 * x - f.a1 * y + z[1]; z[1] = f.b2 * x - f.a2 * y; x = y; }
        return (float) x;
    }
    Set now, was;
    int num = 0, left = 0, fade = 1; double at = 0;
};

// Plays a test sound to one output and keeps what comes back in, for tuning. Only while the sound is off.
struct Probe
{
    std::vector<float> play;                             // as loud as it goes out
    int out = -1;
    std::vector<int> in;
    std::vector<std::vector<float>> heard;               // as long as play, one for each of in
    std::atomic<int> at { 0 };
    std::atomic<bool> stop { false }, done { false }, cut { false };     // cut: it was stopped before the end
    float fade = 1;                                      // audio thread only
};

struct Strip
{
    enum Kind { input, fx, main, mix };
    Strip (Kind k, juce::String i, juce::String n) : kind (k), id (std::move (i)), name (std::move (n)), stereo (k == fx || k == main), num (++count)
    {
        for (auto& p : send) p.start (offDb);
        for (auto& p : fxSend) p.start (offDb);
        for (auto& p : knob) p.start (0.5f);
    }
    const Kind kind;
    const juce::String id;
    juce::String name;                                   // message thread only
    std::atomic<char> part { 'o' };                      // v vocals, g guitars, b bass, d drums, f FX, o other
    std::atomic<int> in { -1 }, out { -1 };              // first channel on the sound card, from 0; -1 is none
    bool fromPc() const { return in >= pcIn; }           // music, not one of the band: nothing measures it or moves it
    std::atomic<bool> stereo;                            // takes or feeds two channels
    Param trim, fader { offDb }, pan, mute, solo, dry, send[maxMixes], fxSend[numFx], ceiling { -6.0f };
    Param duck { 1.0f };                                 // drops the strip for a moment while its chain changes
    Meter inMeter, outMeter;
    std::atomic<float> limiting { 1.0f };
    Param hz { 250.0f }, lane[2], knob[8];               // the split's crossover and side levels; big knobs, 0 to 1
    const int num;                                       // never used twice

    // audio thread only
    static constexpr int longest = 16384;                // most delay a split can make up, about a third of a second
    void prepare (int block);
    juce::AudioBuffer<float> buf, side[2], late[2];
    Crossover cross;
    int lateAt = 0;
    float limit = 1.0f, gate[2] { 1, 1 }, pass = 1;
    TuneEq eq;
    double energy = 0;
    float rawPeak = 0;
private:
    static inline std::atomic<int> count { 0 };
};

struct Split { bool on = false, byFrequency = false; };
struct Node { std::shared_ptr<Strip> strip; std::vector<std::shared_ptr<Slot>> chain; Split split; std::shared_ptr<const Tuning> tuning; };

// Delay through a chain in samples. In a split the slowest side counts, as the other side is held back to match.
inline int chainDelay (const Node& n)
{
    int d[4] {};
    for (auto& s : n.chain) if (s->active()) d[n.split.on ? s->lane.load() : 0] += s->delay();
    return d[0] + juce::jmax (d[1], d[2]) + d[3];
}

// Levels for the soundcheck, 20 times a second: each channel after its plugins and before its fader.
struct LevelFrame { double secs = 0; int count = 0, num[maxInputs] {}; float db[maxInputs] {}, peak[maxInputs] {}; };

// Everything the audio thread needs, never changed once handed over: a change makes a new one.
struct Graph
{
    std::vector<Node> inputs, fx, mixes;
    Node main;
    std::vector<Node*> all() { std::vector<Node*> v; for (auto* l : { &inputs, &fx, &mixes }) for (auto& n : *l) v.push_back (&n); v.push_back (&main); return v; }
    Node* find (const juce::String& id) { for (auto* n : all()) if (n->strip->id == id) return n; return nullptr; }
};

class Engine : private juce::AudioPlayHead
{
public:
    Engine();
    ~Engine() override;

    void prepare (double rate, int block);
    void process (const float* const* in, int numIn, float* const* out, int numOut, int n, const float* const* pc = nullptr);    // pc: the PC's own sound, if there is any
    void stopped() { running = false; }

    const Graph& graph() const { return *mine; }
    void setGraph (Graph);                               // swaps it in, and lets go of the old one once it's safe
    void tidy();                                         // frees old graphs the audio thread has finished with
    void waitForAudio();                                 // until a block has started and finished since now
    bool isRunning() const { return running; }

    double rate() const { return sampleRate; }
    int block() const { return blockSize; }
    juce::AudioPlayHead* playHead() { return this; }

    bool racks = false;                                  // the Plugin Host: each input goes back out by itself, and nothing is mixed. Set once, before any sound
    Param sound { 0.0f };                                // 0 off, 1 on. Always starts off.
    Param group[numGroups];                              // vocals, guitars, FX
    std::atomic<int> soloOut { -1 }, tone { -1 };
    std::atomic<Probe*> probe { nullptr };               // take it away, then waitForAudio, before letting go of it
    std::atomic<double> bpm { 120.0 };
    std::atomic<float> load { 0 }, worst { 0 };          // share of the time available, 0 to 1: averaged over about 2 s, and the slowest block of the last 5 to 10
    void timed (float share, int n);                     // one block took this share of its time
    std::atomic<float> peak { 0 };                       // the slowest block since clearHealth
    std::atomic<int> late { 0 }, lostIn { 0 }, lostOut { 0 };     // dropouts since clearHealth: the plugins took too long, sound from the card that never got here, and sound that got back to it too late
    void clearHealth() { late = 0; lostIn = 0; lostOut = 0; peak = 0; }
    std::atomic<juce::int64> blocks { 0 };
    std::vector<std::unique_ptr<std::atomic<float>>> inputPeaks;
    std::atomic<float> pcPeak { 0 };
    const float* const* mainMix (int n) const { return n <= mainCopy.getNumSamples() ? mainCopy.getArrayOfReadPointers() : nullptr; }    // audio thread, after process: Main as it goes out, whether the sound is on or not
    bool nextFrame (LevelFrame&);                        // message thread: false when there's no more

private:
    juce::Optional<PositionInfo> getPosition() const override;
    void chunk (const float* const* in, int numIn, float* const* out, int numOut, int off, int n);
    void runChain (Node&, int n);
    void runSplit (Node&, int n, float dry);
    void runSlot (Slot&, juce::AudioBuffer<float>&, int width, int n, float dry);
    void runProbe (const float* const* in, int numIn, float* const* out, int numOut, int off, int n);
    void toOutput (Strip&, float* const* out, int numOut, int off, int n, bool mono);
    int groupOf (char part) const { return part == 'v' ? 0 : part == 'g' ? 1 : part == 'f' ? 2 : -1; }

    std::unique_ptr<Graph> mine;                         // the newest, owned here
    std::atomic<Graph*> live { nullptr };
    std::vector<std::pair<std::unique_ptr<Graph>, juce::int64>> old;
    std::atomic<bool> running { false };
    const float* const* pcNow = nullptr;                 // audio thread, during process
    BlockClock clock;                                    // audio thread, or while nothing is running
    float worstNow = 0, worstBefore = 0; double worstFor = 0;     // timed
    double sampleRate = 48000;
    int blockSize = 128;
    float fall = 1;
    juce::AudioBuffer<float> fxBus[numFx], mixBus, soloBus, mainCopy;
    Param::Ramp groupRamp[numGroups] {}, soundRamp {};
    double toneAt = 0, beat = 0;
    juce::int64 samples = 0;
    int toneLeft = 0, toneOut = -1, frameSamples = 0;
    float soloLimit = 1.0f, copyLimit = 1.0f;
    juce::AbstractFifo fifo { 64 };
    LevelFrame frames[64];
};
