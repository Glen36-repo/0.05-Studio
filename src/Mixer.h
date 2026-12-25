// Joins the sound to everything around it: the sound card, plugins, scenes, undo and what's saved.
// set(), meters() and state() can be called from any thread. do_() runs on the message thread.
#pragma once
#include "Engine.h"
#include "Plugins.h"
#include <juce_audio_devices/juce_audio_devices.h>
#include <juce_gui_basics/juce_gui_basics.h>
#include <array>
#include <deque>

class Mixer : private juce::AudioIODeviceCallback, private juce::Timer, private juce::ChangeListener
{
public:
    Mixer (const juce::File& folder, bool pretend, const juce::String& extraPlugins = {});
    ~Mixer() override;

    juce::var state();
    juce::var meters();
    juce::var pluginList() const { return plugins.toVar(); }
    juce::String set (const juce::var& changes);         // [{at: "ch1/fader", to: -6}], returns what went wrong, or nothing
    juce::var act (const juce::var& what);               // {do: "addPlugin", ...}, message thread. {ok, error, ...}
    bool soundIsOn() const { return engine.sound.get() > 0.5f; }
    void saveNow();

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
    void lookAtCard();

    void timerCallback() override;

    // finding things
    Param* param (const juce::String& at, float& lo, float& hi);
    StripPtr strip (const juce::String& id);
    SlotPtr slot (const juce::String& id, Node** node = nullptr, int* at = nullptr);
    juce::String newId (const juce::String& kind);

    // changing things
    void change (const juce::StringArray& strips, const std::function<void (Graph&)>&);   // those strips go quiet for a moment
    SlotPtr makeSlot (const juce::PluginDescription&, const Strip&, const juce::MemoryBlock* settings, juce::String& error);
    void fit (Slot&, const Strip&);
    void putState (const SlotPtr&, const Strip&, const juce::MemoryBlock&);
    double measure (const SlotPtr&, const Strip&);
    void reviveSlot (const SlotPtr&, const Strip&);
    void closeWindow (const juce::String& slotId);
    void addUndo (const juce::String& label, std::function<void()>, const juce::String& key = {});
    void freshStart();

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
    std::unique_ptr<juce::AudioDeviceManager> card;
    juce::String cardProblem;
    juce::var scenes, chains, cardWant, cardNow;
    juce::String sceneNow;
    struct Undo { juce::String label, key; std::function<void()> back; juce::uint32 when; };
    std::deque<Undo> undos, gone;
    std::map<juce::String, std::unique_ptr<juce::DocumentWindow>> windows;
    juce::StringArray openIds;                           // which of them are open, for other threads
    std::atomic<int> rev { 1 };
    std::atomic<bool> dirty { false };
    std::atomic<double> cardIn { 0 }, cardOut { 0 };     // ms, what the sound card says
    juce::uint32 dirtySince = 0, lastWindowSave = 0;
    std::atomic<bool> cardLost { false };
    std::vector<double> taps;
    juce::String note;                                   // something to tell Glen, shown once
    juce::String crashedOpening;                         // the plugin that was opening when the program last died
    int nextId = 1;
};
