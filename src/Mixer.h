// Joins the sound to everything around it: the sound card, plugins, scenes, undo and what's saved.
// set(), meters() and state() can be called from any thread. do_() runs on the message thread.
#pragma once
#include "Engine.h"
#include "Plugins.h"
#include "Soundcheck.h"
#include "Tape.h"
#include "Which.h"
#include "Pc.h"
#include "PcSound.h"
#include <juce_audio_devices/juce_audio_devices.h>
#include <juce_gui_basics/juce_gui_basics.h>
#include <array>
#include <deque>
#include <future>
#include <optional>

class Mixer : private juce::AudioIODeviceCallback, private juce::Timer, private juce::ChangeListener
{
public:
    Mixer (const juce::File& folder, bool pretend, const juce::String& extraPlugins = {});
    ~Mixer() override;

    const bool host = app::host;                                // the Plugin Host: a rack for each vocal, back to the desk by itself, and no mix
    juce::var state();
    juce::var meters();
    juce::var pluginList() const { return plugins.toVar(); }
    juce::String set (const juce::var& changes, float glide = 0.03f);         // [{at: "ch1/fader", to: -6}], returns what went wrong, or nothing
    juce::var act (const juce::var& what);               // {do: "addPlugin", ...}, message thread. {ok, error, ...}
    bool soundIsOn() const { return engine.sound.get() > 0.5f; }
    bool isLocked() { const juce::ScopedLock l (lock); return locked; }
    bool claudeMayChange() { const juce::ScopedLock l (lock); return claudeMay; }
    void tell (const juce::String& did);                 // shows Glen what Claude just did
    void saveNow();
    juce::String whyNotClose() { const juce::ScopedLock l (lock); return soundIsOn() || soundBackBy != 0 ? "Turn the sound off first" : tape.recording() ? "Stop recording first" : tape.playing() ? "Stop playing first" : tuning ? "Wait for the tuning to finish first" : delaying ? "Wait a second: it's timing the USB delay" : ""; }
    void aboutToClose (bool yes) { leaving = yes; }      // for an update: nothing may start
    juce::var asItIs();                                  // {sound, locked, phones}, for opening again after a crash
    void comeBack (const juce::var& was, const juce::String& crashedIn);
    void changed() { ++rev; }                            // something the screen shows, kept elsewhere
    juce::var claude (const juce::var& request);         // {tool, with}, message thread (Claude.cpp). {ok, answer} or {ok, error}

    // the tablet's plugin controls, message thread (Tablet.cpp)
    juce::var plugSettings (const juce::var& w);         // {id, want: [index]}, or every setting without want
    juce::var turnSetting (const juce::var& w);          // {id, index, to: 0 to 1, or by: presses}
    std::pair<juce::String, juce::String> lastUndo() const;  // its label and what it was about

    // a phone sees and changes one monitor mix, the one its key belongs to
    juce::var phone (const juce::String& key);
    juce::String phoneSet (const juce::String& key, const juce::var& body);
    std::function<int (bool)> phones;                    // opens or closes the way in for phones, returns its port

    // Before a plugin is added or tried again: opens it in a separate copy of the program, once each time the mixer runs.
    // Any thread but the message thread, as it takes a few seconds. Returns what went wrong, or nothing.
    juce::String tryFirst (const juce::var& what, const std::function<bool()>& stop);
    static void fit (Slot&, const Strip&);

    static juce::var fail (const juce::String& why);

private:
    using SlotPtr = std::shared_ptr<Slot>;
    using StripPtr = std::shared_ptr<Strip>;

    // sound card
    void audioDeviceIOCallbackWithContext (const float* const*, int, float* const*, int, int, const juce::AudioIODeviceCallbackContext&) override;
    void audioDeviceAboutToStart (juce::AudioIODevice*) override;
    void audioDeviceStopped() override;
    void audioDeviceError (const juce::String& e) override { const juce::ScopedLock l (lock); cardProblem = e; ++rev; }
    void changeListenerCallback (juce::ChangeBroadcaster*) override { ++rev; }
    juce::String openCard (const juce::var& want);
    juce::String sharesOut (const Strip&, int out, bool stereo);          // host: who already goes back on those channels
    void lookAtCard();
    void mindPcSound();                                  // only listens to Windows while a channel wants it
    void mindCard (juce::uint32 now);                    // looks for a card that was off or has gone

    void timerCallback() override;

    // finding things
    Param* param (const juce::String& at, float& lo, float& hi);
    StripPtr strip (const juce::String& id);
    SlotPtr slot (const juce::String& id, Node** node = nullptr, int* at = nullptr);
    juce::String newId (const juce::String& kind);

    // changing things
    void change (const juce::StringArray& strips, const std::function<void (Graph&)>&);   // those strips go quiet for a moment
    SlotPtr makeSlot (const juce::PluginDescription&, const Strip&, const juce::MemoryBlock* settings, juce::String& error);
    void putState (const SlotPtr&, const Strip&, const juce::MemoryBlock&);
    double measure (const SlotPtr&, const Strip&);
    juce::String reviveSlot (const SlotPtr&, const Strip&);           // returns what went wrong, or nothing
    void closeWindow (const juce::String& slotId);
    void addUndo (const juce::String& label, std::function<void()>, const juce::String& key = {});
    void freshStart();

    // the soundcheck, Learn, Analyse, monitors, big knobs (Auto.cpp)
    struct MixInfo { Recipe recipe; juce::StringArray mine; juce::String key; bool built = false; };
    MixInfo& mixInfo (const Strip&);
    void takeFrames();
    float targetOf (const juce::String& id);
    void keepTargets();                                  // in the scene that's in use
    void undoTargets (const juce::String& label, const juce::String& key = {});     // the targets and what was learned, as they are now
    static juce::var tidyLearned (const juce::var&);     // from a file: only what makes sense
    void learnMonitors (juce::StringArray& names);
    std::vector<Source> sources (bool fromCheck, double secs);
    std::vector<std::pair<std::string, float>> mixFor (const Strip& mix, std::vector<Source>, bool asLearned);
    bool followMonitors();                               // on the fly: one small move towards what each monitor should be. true once they're all there
    Balance balance (double secs);
    juce::var startSoundcheck (const juce::var&);
    void endSoundcheck (const juce::String& why = {});
    juce::var soundcheckVar();
    juce::String buildMixes (const juce::StringArray& ids, bool undoable, bool asLearned);
    void applyKnobs();
    juce::var knobsVar (const Strip&);
    juce::var actAuto (const juce::var&);                // void if it isn't one of these
    juce::var abFor (const Node&);

    // a chain with its split and knobs, to save, copy or swap
    struct Shape { std::vector<SlotPtr> chain; std::vector<int> lanes; Split split; };
    Shape shapeOf (const juce::String& id);
    void putShape (const juce::String& id, const Shape&);
    juce::var pack (const Node&);
    void unpack (const StripPtr&, const juce::var&, bool newIds, Node&, juce::StringArray* problems);

    // speaker tuning (Tuning.cpp). A speaker is a monitor mix, or one side of Main
    struct Tuned                                         // what's been heard of it, and a suggestion that isn't in use yet
    {
        std::vector<tune::Curve> spots;                  // from the tuning mic, one for each place it was put
        tune::Curve noise, checked;
        std::vector<std::pair<juce::String, tune::Curve>> loops;   // from the singers' own mics, by channel
        bool warm = false;
        std::optional<std::vector<tune::Band>> draft;
    };
    struct TuneRun                                       // while the test sound is playing
    {
        enum Stage { quiet, level, sweeping, sums } stage = quiet;
        juce::String id, what;                           // sound, ring or check
        int side = 0, out = -1, at = -1;
        bool fresh = false;
        float db = 0, loudest = tune::loudestDb;
        double rate = 48000;
        std::vector<int> ins;
        juce::StringArray mics;
        std::vector<tune::Band> eq;                      // played through these
        std::vector<float> room, unit;                   // each mic with nothing playing, and what's playing at full scale
        std::unique_ptr<Probe> probe;
        juce::uint32 moved = 0;
        std::future<std::vector<tune::Heard>> work;
    };
    struct DelayRun                                      // while the USB delay is being timed (the Plugin Host)
    {
        std::unique_ptr<Probe> probe;
        int ch = -1, at = -1, buffer = 0, burst = 0;
        double rate = 48000;
        juce::uint32 moved = 0;
    };
    std::unique_ptr<DelayRun> delaying;
    juce::var usbDelay;                                  // the last one timed: ms, samples, ch, buffer, rate. Void until then
    juce::String usbSaid;
    juce::String startDelay (const juce::String& id);
    void mindDelay();
    void endDelay (const juce::String& why);
    juce::var usbState() const;
    juce::var actTune (const juce::var&);
    juce::String startTune (const juce::String& id, int side, const juce::String& what, bool fresh);
    void playTune (std::vector<float>, float db);
    void mindTune();
    void finishTune (const std::vector<tune::Heard>&);
    void endTune (const juce::String& why);
    std::vector<tune::Band> currentBands (const juce::String& id, int side);
    void suggestTone (const juce::String& id, int side);
    std::vector<tune::Curve> loopsNow (const juce::String& id, int side, const std::vector<tune::Band>&, bool* guess = nullptr);
    void putTuning (const juce::String& id, std::shared_ptr<const Tuning>);
    juce::var seeTune (const juce::String& id, int side);
    juce::var tuningVar (const Node&) const;
    static std::shared_ptr<const Tuning> tuningFrom (const juce::var&);
    juce::var tunedVar() const;
    void loadTuned (const juce::var&);
    juce::var tuneState() const;
    juce::var tuneProgress() const;

    // saving
    juce::var stripVar (const Node&, bool forFile);
    juce::var chainVar (const std::vector<SlotPtr>&);
    StripPtr stripFrom (const juce::var&, Strip::Kind, const juce::String& id);
    std::vector<SlotPtr> chainFrom (const juce::var&, const Strip&, bool newIds, juce::StringArray* problems = nullptr);
    juce::var sessionVar();
    bool load (const juce::var&);
    const juce::MemoryBlock& stateOf (Slot&);

    // scenes
    juce::var capture();
    juce::Array<juce::var> sceneMoves (const juce::var& scene, bool doIt);
    juce::var* scene (const juce::String& id);

    juce::File folder;
    const bool pretend;
    juce::CriticalSection lock;                          // the graph's shape, names, scenes, undo
    Engine engine;
    Plugins plugins;
    PcSound pcSound;
    int pcSeen = 0;
    std::unique_ptr<juce::AudioDeviceManager> card;
    juce::String cardProblem;
    juce::var scenes, chains, cardWant, cardNow;
    juce::String sceneNow;
    struct Undo { juce::String label, key; std::function<void()> back; juce::uint32 when; };
    std::deque<Undo> undos, gone;
    std::map<juce::String, std::unique_ptr<juce::DocumentWindow>> windows;
    juce::StringArray openIds;                           // which of them are open, for other threads
    Tape tape;
    bool tapeInputs = true, tapeMain = true;             // what RECORD records
    std::unique_ptr<juce::FileChooser> picking;
    std::unique_ptr<Soundcheck> check;
    std::vector<int> checkNums;                          // which strip each of its parts is
    std::map<int, std::vector<float>> history;           // each input's level, ten a second, the last few minutes
    std::map<int, double> half;                          // between the two frames that make a tenth
    std::map<int, std::deque<double>> recent;            // each input's last 0.4 s
    int halves = 0, historyTicks = 0;
    std::map<juce::String, MixInfo> mixes;
    std::map<juce::String, juce::var> knobs, ab;         // by strip
    std::map<juce::String, std::array<float, 8>> knobsAt;
    std::atomic<bool> knobsWaiting { false }, turning { false };
    juce::var targets, finds, offTarget;
    // What Learn found, never changed in place. was: the targets as learned, before any touching up.
    // mon: by mix, sends: by channel, { send, was (the same before touching up), level (what the channel was putting out, in dB) }.
    juce::var learned;
    std::vector<std::pair<juce::String, float>> guard;   // where the monitor sends were, in case turning them up starts feedback
    double guardLeft = 0;
    // the soundcheck's own moves of monitor sends: where it left each, which have got there, and which somebody else has moved since
    std::map<juce::String, float> followed;
    juce::StringArray arrived, letGo;
    int followTicks = 0;
    std::map<int, double> fullFor;
    int phonePort = 0;
    std::atomic<bool> leaving { false };
    juce::uint32 soundBackBy = 0;                        // after a crash: the sound comes back once the card runs, if it does by then
    bool claudeMay = true, locked = false;
    juce::String claudeSaid;
    int claudeCount = 0;
    struct Rise { juce::String at; float db; juce::uint32 when; };
    std::vector<Rise> claudeRises;                       // what Claude has turned up in the last ten seconds
    std::map<int, levels::Vals> raw;                     // each input's last few seconds as they came, to spot a howl
    juce::uint32 lastSettingsSave = 0;
    std::atomic<int> rev { 1 };
    std::atomic<bool> dirty { false };
    std::atomic<double> cardIn { 0 }, cardOut { 0 };     // ms, what the sound card says
    juce::int64 lastBlocks = -1;
    Pc pc;
    juce::uint32 lastHeard = 0, lastLook = 0, lastPc = 0;
    int looks = 0;
    bool cardRan = false;                                // since the program started, or a card was picked
    juce::uint32 dirtySince = 0, lastWindowSave = 0;
    std::atomic<bool> cardLost { false };
    std::vector<double> taps;
    juce::String note;                                   // something to tell Glen, shown once
    std::map<juce::String, Tuned> tuned;                 // by strip and side
    std::unique_ptr<TuneRun> tuning;
    int tuneMic = -1;
    tune::Curve tuneMicCurve;
    juce::String tuneMicName, tuneSaid;
    juce::StringArray tried;                             // plugins that opened fine in a separate copy
    juce::String crashedOpening;                         // the plugin that was opening when the program last died
    int nextId = 1;
};
