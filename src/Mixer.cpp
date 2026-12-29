#include "Mixer.h"
#include "Trial.h"
#include "Pretend.h"
#include "Front.h"
#include "Json.h"
#include "Startup.h"
using juce::File; using juce::String; using juce::var; using juce::Array; using juce::MemoryBlock;
using namespace json;

namespace
{
double meterDb (float p) { return p < 1e-5f ? -100.0 : std::round (200.0 * std::log10 (p)) / 10.0; }
const char* const groupNames[] = { "Vocals", "Guitars", "FX" };
const char* const cols[] = { "fader", "mute", "pan", "plugins", "monitors" };

struct Card : juce::AudioDeviceManager
{
    Card (bool p, const File& f, bool h) : pretend (p), host (h), folder (f) {}
    void createAudioDeviceTypes (juce::OwnedArray<juce::AudioIODeviceType>& list) override
    {
        if (pretend) list.add (new PretendType (host ? "Pretend StudioLive 24R" : "Pretend Studio 192", folder.getChildFile ("card-off"))); else AudioDeviceManager::createAudioDeviceTypes (list);
    }
    const bool pretend, host;
    const File folder;
};

class PluginWindow : public juce::DocumentWindow
{
public:
    PluginWindow (const String& title, juce::AudioPluginInstance& p, int nth, std::function<void()> c)
        : DocumentWindow (title, juce::Colour (0xff121218), closeButton), onClose (std::move (c))
    {
        setUsingNativeTitleBar (true);
        auto* ed = p.createEditorIfNeeded();      // not hasEditor() first: that opens and closes a window of its own, which some plugins mind
        if (ed == nullptr) ed = new juce::GenericAudioProcessorEditor (p);
        const bool sizes = ed->isResizable();
        setContentOwned (ed, true);
        setResizable (sizes, false);
        setAlwaysOnTop (true);                  // so it doesn't vanish behind the mixer
        const auto area = nearMixer();
        setBounds (getBounds().withPosition (area.getPosition().translated (120 + 36 * (nth % 8), 60 + 36 * (nth % 8))).constrainedWithin (area));
        setVisible (true);
        show();
    }
    void closeButtonPressed() override { juce::MessageManager::callAsync (onClose); }
    void show()
    {
        // back where it can be seen, if it was left on a screen that's gone or dragged nearly all the way off
        const auto title = getBounds().withHeight (40).reduced (30, 0);
        bool seen = false;
        for (auto& d : juce::Desktop::getInstance().getDisplays().displays) seen = seen || d.userArea.getIntersection (title).getWidth() > 60;
        if (! seen) { const auto area = nearMixer(); setBounds (getBounds().withCentre (area.getCentre()).constrainedWithin (area)); }
        bringForward (*this);
    }
private:
    // the screen the mixer is on
    static juce::Rectangle<int> nearMixer()
    {
        const auto& all = juce::Desktop::getInstance().getDisplays();
        const juce::Displays::Display* d = all.getPrimaryDisplay();
        for (int i = 0; i < juce::TopLevelWindow::getNumTopLevelWindows(); ++i)
            if (auto* w = juce::TopLevelWindow::getTopLevelWindow (i); w->isVisible() && dynamic_cast<PluginWindow*> (w) == nullptr) d = all.getDisplayForRect (w->getScreenBounds());
        return d != nullptr ? d->userArea.withTrimmedTop (40) : juce::Rectangle<int> (0, 40, 1280, 700);
    }

    std::function<void()> onClose;
};
}

var Mixer::fail (const String& why) { return obj ({ { "ok", false }, { "error", why } }); }

//================================================================ start and stop
Mixer::Mixer (const File& f, bool p, const String& extra) : folder (f), pretend (p), plugins (f), pcSound (p ? f.getChildFile ("pc-on") : File()), card (std::make_unique<Card> (p, f, host)), scenes (emptyList()), chains (emptyList()),
      tape (p || extra.isNotEmpty() ? f.getChildFile ("recordings") : File::getSpecialLocation (File::userMusicDirectory).getChildFile (app::name)), targets (obj ({})), learned (tidyLearned ({}))
{
    engine.racks = host;
    if (host) tapeMain = false;                          // there isn't one
    folder.createDirectory();
    if (extra.isNotEmpty()) plugins.extraFolders.add (extra);
    plugins.onChange = [this] { ++rev; };
    const auto marker = folder.getChildFile ("opening.txt");
    crashedOpening = marker.loadFileAsString();
    marker.deleteFile();

    const auto file = folder.getChildFile ("session.json");
    bool ok = false;
    if (file.existsAsFile())
    {
        ok = load (juce::JSON::parse (file));
        if (! ok)
        {
            file.copyFileTo (folder.getChildFile ("session.broken.json"));
            auto backups = folder.getChildFile ("backups").findChildFiles (File::findFiles, false, "session-*.json");
            backups.sort();
            for (int i = backups.size(); --i >= 0 && ! ok;) if (load (juce::JSON::parse (backups[i]))) { ok = true; note = "The saved mix was damaged, so this is the one from " + backups[i].getFileNameWithoutExtension().fromFirstOccurrenceOf ("-", false, false) + "."; }
        }
    }
    if (! ok) { freshStart(); if (file.existsAsFile()) note = "The saved mix was damaged, so this is a fresh start. The old file is kept as session.broken.json."; }
    if (crashedOpening.isNotEmpty() && note.isEmpty()) note = crashedOpening + " crashed the mixer while it was opening, so it's been left off.";

    card->addChangeListener (this);
    card->addAudioCallback (this);
    openCard (cardWant);
    startTimer (50);
}

Mixer::~Mixer()
{
    stopTimer();
    endTune ({});
    saveNow();
    engine.sound.set (0, 0.03f);
    engine.waitForAudio();
    juce::Thread::sleep (engine.isRunning() ? 40 : 0);
    windows.clear();
    card->removeChangeListener (this);
    card->removeAudioCallback (this);
    card->closeAudioDevice();
    pcSound.want (false, 0);
    plugins.onChange = nullptr;
}

// The band as it sets up in the rehearsal space. Every fader starts down.
void Mixer::freshStart()
{
    struct Ch { const char* name; char part; int in; bool stereo; };
    Graph g;
    nextId = 1;
    if (host)       // the three singers, as they are on the 24R, back on spare channels. At unity, but nothing leaves until the sound is on
    {
        int from = 0;
        for (auto* name : { "STEW", "CHRIS", "JAMIE" })
        {
            auto s = std::make_shared<Strip> (Strip::input, newId ("ch"), name);
            s->part = 'v'; s->in = from; s->out = 25 + from++; s->fader.start (0); s->ceiling.start (-1);
            g.inputs.push_back ({ s, {} });
        }
        g.main = { std::make_shared<Strip> (Strip::main, "main", "MAIN"), {} };
        const juce::ScopedLock l (lock);
        engine.setGraph (std::move (g));
        return;
    }
    int n = 0;
    for (auto c : { Ch { "STEW", 'v', 0, false }, { "CHRIS", 'v', 1, false }, { "JAMIE", 'v', 2, false }, { "JAMIE GTR", 'g', 3, false },
                    { "CHRIS GTR", 'g', 4, false }, { "BASS", 'b', 5, false }, { "DRUMS", 'd', 6, true } })
    {
        auto s = std::make_shared<Strip> (Strip::input, newId ("ch"), c.name);
        s->part = c.part; s->in = c.in; s->stereo = c.stereo;
        g.inputs.push_back ({ s, {} });
    }
    for (auto* name : { "REVERB", "DELAY" }) { auto s = std::make_shared<Strip> (Strip::fx, "fx" + String (++n), name); s->part = 'f'; g.fx.push_back ({ s, {} }); }
    int out = 2;
    for (auto* name : { "STEW", "CHRIS", "JAMIE", "GLEN", "CAL" })
    {
        auto s = std::make_shared<Strip> (Strip::mix, newId ("mix"), name);
        s->out = out++; s->fader.start (0);
        g.mixes.push_back ({ s, {} });
    }
    auto s = std::make_shared<Strip> (Strip::main, "main", "MAIN");
    s->out = 0;
    g.main = { s, {} };
    const juce::ScopedLock l (lock);
    engine.setGraph (std::move (g));
}

String Mixer::newId (const String& kind) { return kind + String (nextId++); }

//================================================================ the sound card
void Mixer::audioDeviceIOCallbackWithContext (const float* const* in, int ni, float* const* out, int no, int n, const juce::AudioIODeviceCallbackContext&)
{
    int heard = ni;
    const auto* const* from = tape.before (in, heard, n);
    engine.process (from, heard, out, no, n, pcSound.block (n));
    tape.after (in, ni, engine.mainMix (n), n);
}

void Mixer::audioDeviceAboutToStart (juce::AudioIODevice* d)
{
    const double r = d->getCurrentSampleRate();
    engine.prepare (r, d->getCurrentBufferSizeSamples());
    cardIn = 1000.0 * d->getInputLatencyInSamples() / r;
    cardOut = 1000.0 * d->getOutputLatencyInSamples() / r;
    cardLost = false;
    ++rev;
}

void Mixer::audioDeviceStopped()
{
    engine.stopped();
    tape.stopRecording();
    tape.stopPlaying();
    engine.sound.start (0);         // whatever stopped it, it comes back quiet
    cardLost = true;
    ++rev;
}

String Mixer::openCard (const var& want)
{
    String type = want["type"], name = want["name"];
    card->closeAudioDevice();
    engine.clearHealth();
    card->getAvailableDeviceTypes();        // looks for them the first time; nothing opens before that
    if (name.isEmpty())             // first time: the Studio 192 if it's there, or the desk for the Plugin Host
        for (auto* t : card->getAvailableDeviceTypes())
            if (pretend || t->getTypeName() == "ASIO")
                for (auto& n : t->getDeviceNames()) if (n.containsIgnoreCase (host ? "StudioLive" : "Studio 192")) { type = t->getTypeName(); name = n; }

    String problem;
    if (name.isEmpty()) problem = "Pick your sound card";
    else
    {
        card->setCurrentAudioDeviceType (type, true);
        juce::AudioDeviceManager::AudioDeviceSetup s;
        s.outputDeviceName = name;
        s.inputDeviceName = name;
        if (auto* t = card->getCurrentDeviceTypeObject())
        {
            t->scanForDevices();
            if (t->hasSeparateInputsAndOutputs()) s.inputDeviceName = t->getDeviceNames (true)[juce::jmax (0, t->getDefaultDeviceIndex (true))];
            if (! t->getDeviceNames().contains (name)) problem = name + " isn't there. Turn it on, plug it in, then try again.";
        }
        s.useDefaultInputChannels = s.useDefaultOutputChannels = false;
        s.inputChannels.setRange (0, 64, true);
        s.outputChannels.setRange (0, 64, true);
        s.sampleRate = want.hasProperty ("rate") ? (double) want["rate"] : 48000.0;
        s.bufferSize = want.hasProperty ("buffer") ? (int) want["buffer"] : 64;
        if (problem.isEmpty()) problem = card->setAudioDeviceSetup (s, true);
        if (problem.isEmpty() && card->getCurrentAudioDevice() == nullptr) problem = name + " didn't open.";
    }
    { const juce::ScopedLock l (lock); cardProblem = problem; if (name.isNotEmpty()) cardWant = obj ({ { "type", type }, { "name", name }, { "rate", want.getProperty ("rate", 48000.0) }, { "buffer", want.getProperty ("buffer", 64) } }); }
    lastLook = lastHeard = juce::Time::getMillisecondCounter();
    lookAtCard();
    return problem;
}

void Mixer::lookAtCard()
{
    Array<var> types, ins, outs, sizes, rates;
    for (auto* t : card->getAvailableDeviceTypes())
    {
        const auto tn = t->getTypeName();
        if (tn.contains ("DirectSound") || tn.contains ("Low Latency")) continue;
        for (auto& n : t->getDeviceNames()) types.add (obj ({ { "type", tn }, { "name", n } }));
    }
    auto o = obj ({ { "cards", types } });
    if (auto* d = card->getCurrentAudioDevice())
    {
        for (auto& n : d->getInputChannelNames()) ins.add (n);
        for (auto& n : d->getOutputChannelNames()) outs.add (n);
        for (auto n : d->getAvailableBufferSizes()) if (n <= 1024) sizes.add (n);
        for (auto n : d->getAvailableSampleRates()) if (n <= 96000) rates.add (n);
        put (o, "name", d->getName()); put (o, "type", d->getTypeName()); put (o, "rate", d->getCurrentSampleRate());
        put (o, "buffer", d->getCurrentBufferSizeSamples()); put (o, "panel", d->hasControlPanel());
        put (o, "inMs", cardIn.load()); put (o, "outMs", cardOut.load());
    }
    put (o, "ins", ins); put (o, "outs", outs); put (o, "sizes", sizes); put (o, "rates", rates);
    const juce::ScopedLock l (lock);
    cardNow = o;
    ++rev;
}

// The Studio 192 can be switched on after the program, or go off and come back. The sound stays off either way.
void Mixer::mindCard (juce::uint32 now)
{
    const auto b = engine.blocks.load();
    if (engine.isRunning())
    {
        if (b != lastBlocks) { lastBlocks = b; lastHeard = now; looks = 0; cardRan = true; return; }
        if (now - lastHeard < 4000) return;             // some drivers just go quiet when the card does
    }
    else if (cardWant["name"].toString().isEmpty() || now - lastLook < juce::jmin (30000u, 5000u << juce::jmin (looks, 3))) return;
    ++looks;
    engine.sound.start (0);
    if (openCard (cardWant.clone()).isNotEmpty() || ! cardRan) return;
    const juce::ScopedLock l (lock);
    note = "The sound card stopped and has come back. The sound is off until you turn it on.";
    ++rev;
}

// Only with an ASIO card: on Windows' own drivers the mixer's sound is part of what Windows plays, and it would feed back.
void Mixer::mindPcSound()
{
    const auto& in = engine.graph().inputs;
    const bool asio = pretend || (card->getCurrentAudioDevice() != nullptr && card->getCurrentAudioDevice()->getTypeName() == "ASIO");
    pcSound.want (engine.isRunning() && asio && std::any_of (in.begin(), in.end(), [] (auto& n) { return n.strip->fromPc(); }), engine.rate());
    if (const int c = pcSound.changes(); c != pcSeen) { pcSeen = c; ++rev; }
}

//================================================================ after a crash
var Mixer::asItIs()
{
    const juce::ScopedLock l (lock);
    return obj ({ { "sound", soundIsOn() || soundBackBy != 0 }, { "locked", locked }, { "phones", phonePort != 0 } });
}

void Mixer::comeBack (const var& was, const String& crashedIn)
{
    if ((bool) was["phones"]) act (obj ({ { "do", "phones" }, { "on", true } }));
    const bool twice = was["crashes"].size() > 1;
    const juce::ScopedLock l (lock);
    locked = (bool) was["locked"];
    if ((bool) was["sound"]) soundBackBy = juce::jmax (1u, juce::Time::getMillisecondCounter() + 60000);
    if (crashedOpening.isEmpty())
        note = String (host ? "The Plugin Host" : "The mixer") + " crashed" + (crashedIn.isEmpty() ? String() : " in " + crashedIn) + " and opened again by itself. "
             + (soundBackBy != 0 ? "The sound is fading back in." : twice ? "That's twice in a few minutes, so the sound is off until you turn it on." : "The sound was off, so it still is.");
    ++rev;
}

void Mixer::timerCallback()
{
    std::deque<Undo> old;               // a forgotten undo can hold the last of a removed plugin, which has to close on this thread
    { const juce::ScopedLock l (lock); engine.tidy(); std::swap (old, gone); }
    old.clear();
    takeFrames();
    mindTune();
    mindDelay();
    tape.check();
    if (tape.problem.isNotEmpty()) { const juce::ScopedLock l (lock); note = tape.problem; tape.problem = {}; ++rev; }
    const auto now = juce::Time::getMillisecondCounter();
    mindCard (now);
    mindPcSound();
    if (now - lastPc >= 1000) { lastPc = now; pc.look(); }
    if (soundBackBy != 0)
    {
        if (engine.isRunning() && engine.blocks > 20) { soundBackBy = 0; engine.sound.set (1, 4.0f); ++rev; }
        else if ((juce::int32) (now - soundBackBy) > 0) { const juce::ScopedLock l (lock); soundBackBy = 0; note = "It crashed and opened again, but the sound card isn't running, so the sound is off."; ++rev; }
    }
    for (auto* n : const_cast<Graph&> (engine.graph()).all())
        for (auto& s : n->chain)
        {
            s->lookAtReduction (juce::jmax (n->strip->inMeter.peak[0].load(), n->strip->inMeter.peak[1].load()) < 0.0003f);
            if (s->changed.exchange (false))
            {
                if (s->working()) { s->latency = juce::jmax (0, s->inst->getLatencySamples()); s->measured = -1; }
                else closeWindow (s->id);
                ++rev; dirty = true;
            }
            if (s->working() && s->stale && ! dirty && now - lastSettingsSave > 15000) { dirty = true; lastSettingsSave = now; }
        }
    // some plugins don't say when a setting changes, so look again while their window is open
    if (! windows.empty() && now - lastWindowSave > 20000) { lastWindowSave = now; for (auto& [id, w] : windows) if (auto s = slot (id)) s->stale = true; }
    if (! dirty) dirtySince = now;
    else if (now - dirtySince > 1500) saveNow();
}

//================================================================ finding things
Mixer::StripPtr Mixer::strip (const String& id)
{
    auto* n = const_cast<Graph&> (engine.graph()).find (id);
    return n ? n->strip : nullptr;
}

Mixer::SlotPtr Mixer::slot (const String& id, Node** node, int* at)
{
    for (auto* n : const_cast<Graph&> (engine.graph()).all())
        for (size_t i = 0; i < n->chain.size(); ++i)
            if (n->chain[i]->id == id) { if (node) *node = n; if (at) *at = (int) i; return n->chain[i]; }
    return nullptr;
}

Param* Mixer::param (const String& at, float& lo, float& hi)
{
    const auto p = juce::StringArray::fromTokens (at, "/", "");
    lo = offDb; hi = topDb;
    if (p[0] == "group") { const int i = p[1].getIntValue(); return i >= 0 && i < numGroups && p.size() == 2 ? &engine.group[i] : nullptr; }
    if (p[0] == "slot") { lo = 0; hi = 1; if (p[2] != "on") return nullptr; auto s = slot (p[1]); return s ? &s->on : nullptr; }
    auto s = strip (p[0]);
    if (s == nullptr || (host && (s->kind != Strip::input || juce::StringArray { "send", "fx", "pan", "solo" }.contains (p[1])))) return nullptr;
    const bool source = s->kind == Strip::input || s->kind == Strip::fx;
    if (p[1] == "fader") return &s->fader;
    if (p[1] == "send" && source) { const int i = p[2].getIntValue(); return i >= 0 && i < maxMixes ? &s->send[i] : nullptr; }
    if (p[1] == "fx" && s->kind == Strip::input) { const int i = p[2].getIntValue(); return i >= 0 && i < numFx ? &s->fxSend[i] : nullptr; }
    if (p[1] == "trim" && s->kind == Strip::input) { lo = -20; hi = 20; return &s->trim; }
    if (p[1] == "ceiling" && (! source || host)) { lo = -30; hi = -1; return &s->ceiling; }
    if (p[1] == "pan" && source) { lo = -1; hi = 1; return &s->pan; }
    if (p[1] == "lane") { const int i = p[2].getIntValue(); return i == 0 || i == 1 ? &s->lane[i] : nullptr; }
    if (p[1] == "hz") { lo = 40; hi = 8000; return &s->hz; }
    lo = 0; hi = 1;
    if (p[1] == "knob") { const int i = p[2].getIntValue(); return i >= 0 && i < 8 ? &s->knob[i] : nullptr; }
    if (p[1] == "mute") return &s->mute;
    if (p[1] == "dry") return &s->dry;
    if (p[1] == "solo" && source) return &s->solo;
    return nullptr;
}

String Mixer::set (const var& changes, float glide)
{
    const juce::ScopedLock l (lock);
    auto* list = changes.getArray();
    if (list == nullptr) return "Nothing to change";
    std::vector<std::pair<String, float>> was;
    String key;
    for (auto& c : *list)       // check them all before changing any
    {
        float lo, hi;
        const String at = c["at"];
        const double to = c["to"];
        auto* p = param (at, lo, hi);
        if (p == nullptr) return "No such control: " + at;
        if (! (c["to"].isDouble() || c["to"].isInt() || c["to"].isInt64() || c["to"].isBool()) || ! std::isfinite (to)) return "Not a number: " + at;
        if (! at.endsWith ("/solo")) { was.emplace_back (at, p->get()); key << at << ' '; }
    }
    for (auto& c : *list)
    {
        float lo, hi;
        const String at = c["at"];
        auto* p = param (at, lo, hi);
        p->set (juce::jlimit (lo, hi, (float) (double) c["to"]), c.hasProperty ("glide") ? juce::jlimit (0.001f, 10.0f, (float) (double) c["glide"]) : glide);
        if (check && at.endsWith ("/fader")) check->touched (at.upToFirstOccurrenceOf ("/", false, false).toStdString(), p->get());
    }
    if (key.contains ("/knob/") && ! knobsWaiting.exchange (true)) juce::MessageManager::callAsync ([this] { applyKnobs(); });
    if (! was.empty())
        addUndo (was.size() == 1 ? was[0].first : "changes", [this, was]
        {
            float lo, hi;
            for (auto& [at, v] : was) if (auto* p = param (at, lo, hi)) p->set (v, 0.3f);
            applyKnobs();
        }, key);
    dirty = true;
    ++rev;
    return {};
}

std::pair<String, String> Mixer::lastUndo() const
{
    const juce::ScopedLock l (lock);
    return undos.empty() ? std::pair<String, String>() : std::pair (undos.back().label, undos.back().key);
}

// Moves of the same control close together are one undo.
void Mixer::addUndo (const String& label, std::function<void()> back, const String& key)
{
    const juce::ScopedLock l (lock);
    const auto now = juce::Time::getMillisecondCounter();
    if (key.isNotEmpty() && ! undos.empty() && undos.back().key == key && now - undos.back().when < 1500) { undos.back().when = now; return; }
    undos.push_back ({ label, key, std::move (back), now });
    if (undos.size() > 100) { gone.push_back (std::move (undos.front())); undos.pop_front(); }
}

//================================================================ changing chains and channels
void Mixer::change (const juce::StringArray& ids, const std::function<void (Graph&)>& f)
{
    juce::Array<StripPtr> quiet;
    for (auto& id : ids) if (auto s = strip (id)) { s->duck.set (0, 0.01f); quiet.add (s); }
    if (engine.isRunning() && ! quiet.isEmpty()) { juce::Thread::sleep (12); engine.waitForAudio(); }
    {
        const juce::ScopedLock l (lock);
        Graph g = engine.graph();
        f (g);
        engine.setGraph (std::move (g));
    }
    engine.waitForAudio();
    for (auto& s : quiet) s->duck.set (1, 0.02f);
    dirty = true;
    ++rev;
}

// Mono in and out on a mono strip where the plugin can, stereo otherwise. Side-chains are switched off.
void Mixer::fit (Slot& s, const Strip& strip)
{
    auto& p = *s.inst;
    const auto mono = juce::AudioChannelSet::mono(), two = juce::AudioChannelSet::stereo();
    std::vector<std::pair<juce::AudioChannelSet, juce::AudioChannelSet>> tries;
    if (! strip.stereo) { tries.push_back ({ mono, mono }); tries.push_back ({ mono, two }); }
    tries.push_back ({ two, two }); tries.push_back ({ mono, two }); tries.push_back ({ mono, mono });
    for (const bool keepSides : { false, true })
        for (auto& [in, out] : tries)
        {
            auto l = p.getBusesLayout();
            if (l.inputBuses.isEmpty() || l.outputBuses.isEmpty()) return;
            for (int i = 0; i < l.inputBuses.size(); ++i) if (i == 0) l.inputBuses.set (0, in); else if (! keepSides) l.inputBuses.set (i, juce::AudioChannelSet::disabled());
            for (int i = 0; i < l.outputBuses.size(); ++i) if (i == 0) l.outputBuses.set (0, out); else if (! keepSides) l.outputBuses.set (i, juce::AudioChannelSet::disabled());
            if (p.checkBusesLayoutSupported (l) && p.setBusesLayout (l)) return;
        }
}

String Mixer::tryFirst (const var& w, const std::function<bool()>& stop)
{
    std::unique_ptr<juce::PluginDescription> d;
    if (const String want = w["plugin"].toString().trim(); want.isNotEmpty())
    {
        d = plugins.find (want);
        if (d == nullptr)                                 // Claude asks by name
        {
            const auto all = plugins.toVar();
            for (auto& p : *all["list"].getArray()) if (d == nullptr && p["name"].toString().equalsIgnoreCase (want)) d = plugins.find (p["id"]);
        }
    }
    else
    {
        const juce::ScopedLock l (lock);
        if (auto s = slot (w["id"].toString())) d = std::make_unique<juce::PluginDescription> (s->desc);
        if (d) if (auto newer = plugins.find (d->createIdentifierString())) d = std::move (newer);
    }
    if (d == nullptr) return {};                          // whatever comes next says why
    const auto id = d->createIdentifierString();
    { const juce::ScopedLock l (lock); if (tried.contains (id)) return {}; }
    const auto why = trial::run (*d, engine.rate(), engine.block(), folder, stop);
    if (why.isEmpty()) { const juce::ScopedLock l (lock); tried.addIfNotAlreadyThere (id); }
    return why;
}

Mixer::SlotPtr Mixer::makeSlot (const juce::PluginDescription& d, const Strip& strip, const MemoryBlock* settings, String& error)
{
    auto s = std::make_shared<Slot>();
    s->id = newId ("p");
    s->desc = d;
    if (settings != nullptr) s->keptState = *settings;
    // if it takes the whole program down, this file is still here next time and says who did it
    const auto marker = folder.getChildFile ("opening.txt");
    marker.replaceWithText (d.name);
    auto inst = plugins.formats.createPluginInstance (d, engine.rate(), engine.block(), error);
    if (inst != nullptr)
    {
        s->take (std::move (inst));
        s->inst->setPlayHead (engine.playHead());
        fit (*s, strip);
        if (s->inst->getMainBusNumInputChannels() == 0 || s->inst->getMainBusNumOutputChannels() == 0) { error = d.name + " doesn't take sound in, so it can't go on a channel."; marker.deleteFile(); return nullptr; }
        if (settings != nullptr && settings->getSize() > 0) s->inst->setStateInformation (settings->getData(), (int) settings->getSize());
        s->prepare (engine.rate(), engine.block());
        s->stale = settings == nullptr;
    }
    marker.deleteFile();
    if (s->inst == nullptr) { s->problem = error.isEmpty() ? "Didn't open" : error; return settings != nullptr ? s : nullptr; }
    return s;
}

const MemoryBlock& Mixer::stateOf (Slot& s)
{
    if (s.working() && s.stale.exchange (false)) { MemoryBlock m; s.inst->getStateInformation (m); if (m.getSize() > 0) s.keptState = m; }
    return s.keptState;
}

void Mixer::putState (const SlotPtr& s, const Strip& strip, const MemoryBlock& m)
{
    if (! s->working()) { s->keptState = m; return; }
    auto& st = const_cast<Strip&> (strip);
    st.duck.set (0, 0.01f);
    if (engine.isRunning()) { juce::Thread::sleep (12); engine.waitForAudio(); }
    s->hold = true;
    engine.waitForAudio();
    s->inst->setStateInformation (m.getData(), (int) m.getSize());
    s->keptState = m;
    s->stale = false;
    s->hold = false;
    st.duck.set (1, 0.02f);
    s->latency = juce::jmax (0, s->inst->getLatencySamples());
}

void Mixer::closeWindow (const String& id)
{
    auto w = windows.extract (id);      // closed at the end of this, without holding the lock
    if (auto s = slot (id); w && s && s->fault == Slot::crashed) { w.mapped()->setVisible (false); w.mapped().release(); }   // asking a crashed plugin to close its window can hang
    const juce::ScopedLock l (lock);
    openIds.removeString (id);
}

//================================================================ the USB delay, timed (the Plugin Host)
// Quiet noise goes out of a rack's way back and is listened for on the same channel number coming in. A desk channel whose
// input is USB, with its Digital Send on Pre, sends it straight back, so that is the PC to the desk and back: the same two
// trips a vocal makes through a rack. Only with the sound off, one output, a tenth of a second at -30 dB.
String Mixer::startDelay (const String& id)
{
    if (delaying) return "It's already timing it";
    if (! engine.isRunning()) return "The sound card isn't running. Look in Setup.";
    if (soundIsOn() || soundBackBy != 0) return "Turn the sound off first. The test sound goes down the same way back as a rack";
    const Node* n = nullptr;
    for (auto& c : engine.graph().inputs) if (c.strip->out >= 0 && (id.isEmpty() || c.strip->id == id)) { n = &c; break; }
    if (n == nullptr) return id.isEmpty() ? "No rack has a way back to the desk yet. Set one in Setup" : "That rack has no way back to the desk. Set one in Setup";
    const int ch = n->strip->out;
    if (ch >= cardNow["outs"].size() || ch >= cardNow["ins"].size()) return "The sound card has no channel " + String (ch + 1) + " both ways";

    auto d = std::make_unique<DelayRun>();
    d->ch = ch; d->rate = engine.rate(); d->buffer = engine.block();
    d->burst = (int) (0.1 * d->rate);
    auto p = std::make_unique<Probe>();
    p->out = ch; p->in = { ch };
    p->play.assign ((size_t) (0.5 * d->rate), 0.0f);     // the noise, then 0.4 s to hear it come back
    juce::Random rnd (29);
    const float level = dbGain (-30.0f);
    const int edge = (int) (0.002 * d->rate);
    for (int i = 0; i < d->burst; ++i)
        p->play[(size_t) i] = (rnd.nextFloat() * 2 - 1) * level * juce::jmin (1.0f, (float) i / edge, (float) (d->burst - 1 - i) / edge);
    p->heard.assign (1, std::vector<float> (p->play.size(), 0.0f));
    d->probe = std::move (p);
    d->moved = juce::Time::getMillisecondCounter();
    const juce::ScopedLock l (lock);
    delaying = std::move (d);
    usbSaid = {};
    engine.probe = delaying->probe.get();
    ++rev;
    return {};
}

void Mixer::endDelay (const String& why)
{
    if (! delaying) return;
    delaying->probe->stop = true;
    if (engine.isRunning()) { juce::Thread::sleep (12); engine.waitForAudio(); }
    engine.probe = nullptr;
    engine.waitForAudio();
    std::unique_ptr<DelayRun> old;
    { const juce::ScopedLock l (lock); old = std::move (delaying); usbSaid = why; ++rev; }
}

void Mixer::mindDelay()
{
    if (! delaying) return;
    auto& d = *delaying;
    auto& p = *d.probe;
    if (! engine.isRunning() || ! juce::exactlyEqual (engine.rate(), d.rate) || engine.block() != d.buffer) return endDelay ("The sound card stopped or changed, so it wasn't timed");
    const auto now = juce::Time::getMillisecondCounter();
    if (! p.done)
    {
        if (const int at = p.at; at != d.at) { d.at = at; d.moved = now; }
        else if (now - d.moved > 4000) endDelay ("The sound card stopped, so it wasn't timed");
        return;
    }
    if (p.cut) return endDelay ("The sound came on, so it wasn't timed");
    engine.probe = nullptr;
    engine.waitForAudio();

    // Where the noise sits in what came back: the lag with the most in common, and how much of what was heard there is the noise.
    const auto& play = p.play; const auto& heard = p.heard[0];
    const int burst = d.burst, most = (int) heard.size() - burst;
    double sent = 0;
    for (int i = 0; i < burst; ++i) sent += (double) play[(size_t) i] * play[(size_t) i];
    double best = 0, bestHeard = 0; int lag = -1;
    for (int k = 0; k <= most; ++k)
    {
        double sum = 0;
        for (int i = 0; i < burst; ++i) sum += (double) play[(size_t) i] * heard[(size_t) (i + k)];
        if (sum > best) { best = sum; lag = k; }
    }
    if (lag >= 0) for (int i = 0; i < burst; ++i) bestHeard += (double) heard[(size_t) (i + lag)] * heard[(size_t) (i + lag)];
    const double alike = lag < 0 || bestHeard <= 0 ? 0 : best / std::sqrt (sent * bestHeard);
    const double backDb = 10 * std::log10 (bestHeard / juce::jmax (1e-12, sent) + 1e-12);
    String why;
    var found;
    if (alike < 0.6 || backDb < -40)
        why = "Nothing came back on channel " + String (d.ch + 1) + ". On the desk that channel's input has to be USB, with its Digital Send on Pre";
    else
        found = obj ({ { "ms", std::round (100000.0 * lag / d.rate) / 100 }, { "samples", lag }, { "ch", d.ch }, { "buffer", d.buffer }, { "rate", d.rate }, { "backDb", std::round (backDb * 10) / 10 } });
    std::unique_ptr<DelayRun> old;
    const juce::ScopedLock l (lock);
    old = std::move (delaying);
    if (! found.isVoid()) usbDelay = found;
    usbSaid = why;
    ++rev;
}

var Mixer::usbState() const
{
    auto o = usbDelay.isObject() ? usbDelay.clone() : obj ({});
    put (o, "running", delaying != nullptr); put (o, "said", usbSaid);
    return o;
}

// Sends a click through a second copy with the same settings and times it. The band doesn't hear it.
double Mixer::measure (const SlotPtr& s, const Strip& strip)
{
    if (! s->working()) return -1;
    String error;
    auto state = stateOf (*s);
    auto copy = makeSlot (s->desc, strip, &state, error);
    if (copy == nullptr || copy->inst == nullptr) return -1;
    const int block = engine.block(), rate = (int) engine.rate();
    std::vector<float> heard;
    juce::MidiBuffer midi;
    const int settle = rate / 2 / block;
    for (int b = 0; b < settle + rate / 2 / block; ++b)
    {
        copy->work.clear();
        if (b == settle) for (int c = 0; c < copy->inst->getMainBusNumInputChannels(); ++c) copy->work.setSample (c, 0, 0.25f);
        copy->inst->processBlock (copy->work, midi);
        if (b >= settle) for (int i = 0; i < block; ++i) heard.push_back (std::abs (copy->work.getSample (0, i)));
    }
    // Where the click first comes out, not where it's loudest: an echo or a reverb's tail isn't delay.
    // Over a tenth of a second is an effect doing its job, so that isn't counted either.
    const float top = heard.empty() ? 0.0f : *std::max_element (heard.begin(), heard.end());
    int best = -1;
    if (top > 1e-4f) for (size_t i = 0; i < heard.size() && best < 0; ++i) if (heard[i] >= top * 0.25f) best = (int) i;
    if (best > rate / 10) best = -1;
    s->measured = best;
    ++rev; dirty = true;
    return best;
}

String Mixer::reviveSlot (const SlotPtr& s, const Strip& strip)
{
    const auto state = s->keptState;
    String error;
    const auto desc = plugins.find (s->desc.createIdentifierString());
    auto fresh = makeSlot (desc ? *desc : s->desc, strip, &state, error);
    if (fresh == nullptr) return error.isEmpty() ? s->desc.name + " didn't open" : error;
    fresh->on.start (s->on.get());
    closeWindow (s->id);
    change ({ strip.id }, [&] (Graph& g) { for (auto* n : g.all()) for (auto& x : n->chain) if (x == s) { x = fresh; } });
    return {};
}

//================================================================ to and from the file
var Mixer::chainVar (const std::vector<SlotPtr>& chain)
{
    Array<var> a;
    for (auto& s : chain)
    {
        auto xml = s->desc.createXml();
        a.add (obj ({ { "id", s->id }, { "plugin", xml->toString (juce::XmlElement::TextFormat().singleLine().withoutHeader()) }, { "on", s->on.get() > 0.5f }, { "lane", s->lane.load() },
                      { "measured", s->measured.load() }, { "settings", stateOf (*s).toBase64Encoding() } }));
    }
    return a;
}

std::vector<Mixer::SlotPtr> Mixer::chainFrom (const var& v, const Strip& strip, bool newIds, juce::StringArray* problems)
{
    std::vector<SlotPtr> chain;
    if (auto* list = v.getArray())
        for (auto& e : *list)
        {
            juce::PluginDescription d;
            auto xml = juce::parseXML (e["plugin"].toString());
            if (xml == nullptr || ! d.loadFromXml (*xml)) continue;
            MemoryBlock m;
            m.fromBase64Encoding (e["settings"].toString());
            String error;
            SlotPtr s;
            if (d.name == crashedOpening) { s = std::make_shared<Slot>(); s->desc = d; s->keptState = m; s->id = newId ("p"); s->problem = "Crashed the mixer last time it opened"; }
            else s = makeSlot (d, strip, &m, error);
            if (s == nullptr) { if (problems) problems->add (error); continue; }
            if (problems && s->problem.isNotEmpty()) problems->add (d.name + ": " + s->problem);
            if (! newIds) s->id = e["id"].toString();
            s->on.start ((bool) e["on"] ? 1.0f : 0.0f);
            s->measured = (int) e.getProperty ("measured", -1);
            s->lane = juce::jlimit (0, 3, (int) e["lane"]);
            chain.push_back (s);
        }
    return chain;
}

var Mixer::stripVar (const Node& n, bool forFile)
{
    auto& s = *n.strip;
    Array<var> sends, fx, plugs;
    for (auto& p : s.send) sends.add (tidyDb (p.get()));
    for (auto& p : s.fxSend) fx.add (tidyDb (p.get()));
    auto o = obj ({ { "id", s.id }, { "name", s.name }, { "part", String::charToString ((juce::juce_wchar) s.part.load()) }, { "in", s.in.load() }, { "out", s.out.load() },
                    { "stereo", s.stereo.load() }, { "trim", tidyDb (s.trim.get()) }, { "fader", tidyDb (s.fader.get()) }, { "pan", tidyDb (s.pan.get()) },
                    { "split", obj ({ { "on", n.split.on }, { "freq", n.split.byFrequency }, { "hz", std::round (s.hz.get()) }, { "levels", Array<var> { tidyDb (s.lane[0].get()), tidyDb (s.lane[1].get()) } } }) },
                    { "mute", s.mute.get() > 0.5f }, { "dry", s.dry.get() > 0.5f }, { "ceiling", tidyDb (s.ceiling.get()) }, { "sends", sends }, { "fx", fx } });
    put (o, "knobs", knobsVar (s));
    if (const auto t = tuningVar (n); ! t.isVoid()) put (o, "tuning", t);
    if (forFile) { put (o, "plugins", chainVar (n.chain)); return o; }
    put (o, "solo", s.solo.get() > 0.5f);
    const double ms = 1000.0 / engine.rate();
    const double total = s.dry.get() < 0.5f ? chainDelay (n) * ms : 0;
    static const char* const faults[] = { "", "Crashed", "Made bad sound", "Got far too loud" };
    for (auto& p : n.chain)
    {
        plugs.add (obj ({ { "id", p->id }, { "name", p->desc.name }, { "maker", p->desc.manufacturerName }, { "kind", p->desc.category }, { "on", p->on.get() > 0.5f }, { "lane", n.split.on ? p->lane.load() : 0 },
                          { "fault", p->inst == nullptr ? p->problem : String (faults[p->fault.load()]) }, { "missing", p->inst == nullptr },
                          { "ms", p->latency * ms }, { "measuredMs", p->measured < 0 ? var() : var (p->measured * ms) }, { "open", openIds.contains (p->id) }, { "says", p->reduction != nullptr } }));
    }
    put (o, "plugins", plugs);
    put (o, "ms", total);
    if (ab.count (s.id)) put (o, "ab", ab[s.id]["now"]);
    if (s.kind == Strip::mix)
    {
        auto& m = mixInfo (s);
        Array<var> mine;
        for (auto& i : m.mine) mine.add (i);
        put (o, "mine", mine); put (o, "built", m.built); put (o, "key", m.key);
        put (o, "recipe", obj ({ { "me", m.recipe.me }, { "mine", m.recipe.mine }, { "singers", m.recipe.singers }, { "guitars", m.recipe.guitars }, { "low", m.recipe.low } }));
    }
    if (s.kind == Strip::input) put (o, "target", tidyDb (targetOf (s.id)));
    return o;
}

var Mixer::sessionVar()
{
    auto& g = engine.graph();
    Array<var> in, fx, mix, groups;
    for (auto& n : g.inputs) in.add (stripVar (n, true));
    for (auto& n : g.fx) fx.add (stripVar (n, true));
    for (auto& n : g.mixes) mix.add (stripVar (n, true));
    for (auto& p : engine.group) groups.add (tidyDb (p.get()));
    auto abs = obj ({}), info = obj ({});
    for (auto& [id, v] : ab) put (abs, id, v);
    for (auto& n : g.mixes)
    {
        auto& m = mixInfo (*n.strip);
        Array<var> mine;
        for (auto& i : m.mine) mine.add (i);
        put (info, n.strip->id, obj ({ { "me", m.recipe.me }, { "own", m.recipe.mine }, { "singers", m.recipe.singers }, { "guitars", m.recipe.guitars }, { "low", m.recipe.low }, { "mine", mine }, { "key", m.key }, { "built", m.built } }));
    }
    return obj ({ { "version", 2 }, { "targets", targets }, { "learned", learned }, { "ab", abs }, { "mixInfo", info }, { "nextId", nextId }, { "inputs", in }, { "fx", fx }, { "mixes", mix }, { "main", stripVar (g.main, true) }, { "groups", groups },
                  { "soloOut", engine.soloOut.load() }, { "bpm", engine.bpm.load() }, { "scenes", scenes }, { "sceneNow", sceneNow }, { "chains", chains }, { "card", cardWant }, { "claude", claudeMay }, { "tuned", tunedVar() },
                  { "taping", obj ({ { "folder", tape.where().getFullPathName() }, { "inputs", tapeInputs }, { "main", tapeMain } }) } });
}

Mixer::StripPtr Mixer::stripFrom (const var& v, Strip::Kind kind, const String& id)
{
    auto s = std::make_shared<Strip> (kind, id, v["name"].toString());
    auto num = [] (const var& x, float lo, float hi, float d) { const double y = x; return x.isVoid() || ! std::isfinite (y) ? d : juce::jlimit (lo, hi, (float) y); };
    const auto part = v["part"].toString();
    s->part = part.isNotEmpty() && String ("vgbdfo").containsChar (part[0]) ? (char) part[0] : 'o';
    s->in = (int) v.getProperty ("in", -1); s->out = (int) v.getProperty ("out", -1);
    if (kind == Strip::input) s->stereo = (bool) v["stereo"];
    s->trim.start (num (v["trim"], -20, 20, 0)); s->fader.start (num (v["fader"], offDb, topDb, offDb)); s->pan.start (num (v["pan"], -1, 1, 0));
    s->mute.start ((bool) v["mute"] ? 1.0f : 0.0f); s->dry.start ((bool) v["dry"] ? 1.0f : 0.0f); s->ceiling.start (num (v["ceiling"], -30, -1, -6));
    for (int i = 0; i < maxMixes; ++i) s->send[i].start (num (nth (v["sends"], i), offDb, topDb, offDb));
    for (int i = 0; i < numFx; ++i) s->fxSend[i].start (num (nth (v["fx"], i), offDb, topDb, offDb));
    s->hz.start (num (v["split"]["hz"], 40, 8000, 250));
    for (int i = 0; i < 2; ++i) s->lane[i].start (num (nth (v["split"]["levels"], i), offDb, topDb, 0));
    if (v["knobs"].isArray()) { knobs[id] = v["knobs"]; for (int i = 0; i < 8; ++i) { s->knob[i].start (num (nth (v["knobs"], i)["value"], 0, 1, 0.5f)); knobsAt[id][(size_t) i] = s->knob[i].get(); } }
    return s;
}

bool Mixer::load (const var& v)
{
    if (! v["inputs"].isArray() || ! v["mixes"].isArray() || ! v["main"].isObject()) return false;
    nextId = juce::jmax (1, (int) v["nextId"]);
    Graph g;
    auto node = [this] (const var& x, Strip::Kind k) { auto s = stripFrom (x, k, x["id"].toString()); return Node { s, chainFrom (x["plugins"], *s, false), { (bool) x["split"]["on"], (bool) x["split"]["freq"] }, tuningFrom (x["tuning"]) }; };
    for (auto& x : *v["inputs"].getArray()) if ((int) g.inputs.size() < maxInputs) g.inputs.push_back (node (x, Strip::input));
    for (int i = 0; i < numFx && ! host; ++i) { auto x = nth (v["fx"], i); if (! x.isObject()) x = obj ({ { "id", "fx" + String (i + 1) }, { "name", i ? "DELAY" : "REVERB" }, { "part", "f" } }); g.fx.push_back (node (x, Strip::fx)); }
    for (auto& x : *v["mixes"].getArray()) if ((int) g.mixes.size() < maxMixes) g.mixes.push_back (node (x, Strip::mix));
    g.main = node (v["main"], Strip::main);
    for (int i = 0; i < numGroups; ++i) engine.group[i].start (juce::jlimit (offDb, topDb, (float) nth (v["groups"], i)));
    engine.soloOut = (int) v.getProperty ("soloOut", -1);
    engine.bpm = juce::jlimit (40.0, 240.0, (double) v.getProperty ("bpm", 120.0));
    const juce::ScopedLock l (lock);
    if (v["scenes"].isArray())
    {
        scenes = v["scenes"];
        scenes.getArray()->removeIf ([] (const var& s) { return ! s.isObject(); });
        // Scenes used to keep monitor sends by place in the list of mixes, which went wrong once a mix was removed.
        for (auto& s : *scenes.getArray())
            if (auto* vals = s["values"].getDynamicObject())
                for (auto& p : vals->getProperties())
                    if (p.value.isObject() && p.value["sends"].isArray() && ! p.value["sendsBy"].isObject())
                    {
                        auto by = obj ({});
                        for (size_t i = 0; i < g.mixes.size(); ++i) if (const auto x = nth (p.value["sends"], (int) i); ! x.isVoid()) put (by, g.mixes[i].strip->id, x);
                        put (p.value, "sendsBy", by);
                        p.value.getDynamicObject()->removeProperty ("sends");
                    }
    }
    if (v["chains"].isArray()) { chains = v["chains"]; chains.getArray()->removeIf ([] (const var& c) { return ! c["plugins"].isArray(); }); }
    sceneNow = v["sceneNow"]; cardWant = v["card"];
    claudeMay = (bool) v.getProperty ("claude", true);
    if (const var t = v["taping"]; t.isObject())
    {
        tapeInputs = (bool) t["inputs"]; tapeMain = (bool) t["main"] || ! tapeInputs;
        if (const String f = t["folder"]; File::isAbsolutePath (f)) tape.startIn (File (f));
    }
    loadTuned (v["tuned"]);
    if (v["targets"].isObject()) targets = v["targets"];
    learned = tidyLearned (v["learned"]);
    if (auto* o = v["ab"].getDynamicObject()) for (auto& p : o->getProperties()) ab[p.name.toString()] = p.value;
    if (auto* o = v["mixInfo"].getDynamicObject())
        for (auto& p : o->getProperties())
        {
            auto& m = mixes[p.name.toString()];
            auto db = [&] (const char* k, float d) { const auto x = p.value[k]; return x.isVoid() ? d : juce::jlimit (-30.0f, 15.0f, (float) (double) x); };
            m.recipe = { db ("me", 6), db ("own", 3), db ("singers", -4), db ("guitars", -3), db ("low", -5) };
            m.key = p.value["key"]; m.built = p.value["built"];
            if (auto* a = p.value["mine"].getArray()) for (auto& i : *a) m.mine.add (i.toString());
        }
    engine.setGraph (std::move (g));
    return true;
}

void Mixer::saveNow()
{
    dirty = false;
    var v;
    { const juce::ScopedLock l (lock); v = sessionVar(); }
    const auto file = folder.getChildFile ("session.json");
    // yesterday's mix is kept, for two weeks
    const auto keep = folder.getChildFile ("backups");
    if (file.existsAsFile())
    {
        const auto day = keep.getChildFile ("session-" + file.getLastModificationTime().formatted ("%Y-%m-%d") + ".json");
        if (file.getLastModificationTime().formatted ("%j") != juce::Time::getCurrentTime().formatted ("%j") && ! day.exists())
        {
            keep.createDirectory();
            file.copyFileTo (day);
            auto all = keep.findChildFiles (File::findFiles, false, "session-*.json");
            all.sort();
            for (int i = 0; i < all.size() - 14; ++i) all[i].deleteFile();
        }
    }
    if (! file.replaceWithText (juce::JSON::toString (v))) { const juce::ScopedLock l (lock); note = "Couldn't save the mix. Is the disk full?"; ++rev; }
}

//================================================================ what the screen sees
var Mixer::state()
{
    const juce::ScopedLock l (lock);
    auto& g = engine.graph();
    Array<var> in, fx, mix, groups, sc, ch;
    for (auto& n : g.inputs) in.add (stripVar (n, false));
    for (auto& n : g.fx) fx.add (stripVar (n, false));
    for (auto& n : g.mixes) mix.add (stripVar (n, false));
    for (int i = 0; i < numGroups; ++i) groups.add (obj ({ { "name", groupNames[i] }, { "level", tidyDb (engine.group[i].get()) } }));
    for (auto& s : *scenes.getArray()) sc.add (obj ({ { "id", s["id"] }, { "name", s["name"] }, { "when", s["when"] }, { "ticks", s["ticks"].clone() }, { "glide", s["glide"] } }));
    for (auto& c : *chains.getArray()) { Array<var> names; for (auto& p : *c["plugins"].getArray()) if (auto x = juce::parseXML (p["plugin"].toString())) names.add (x->getStringAttribute ("name")); ch.add (obj ({ { "name", c["name"] }, { "plugins", names } })); }
    auto c = cardNow.clone();
    put (c, "problem", cardProblem); put (c, "stopped", cardLost.load()); put (c, "want", cardWant["name"]);
    return obj ({ { "rev", rev.load() }, { "version", APP_VERSION }, { "host", host }, { "pretend", pretend }, { "sound", soundIsOn() }, { "inputs", in }, { "fx", fx }, { "mixes", mix }, { "main", stripVar (g.main, false) },
                  { "groups", groups }, { "scenes", sc }, { "sceneNow", sceneNow }, { "chains", ch }, { "card", c }, { "pc", pcSound.toVar() }, { "plugins", plugins.progress() }, { "bpm", engine.bpm.load() },
                  { "soloOut", engine.soloOut.load() }, { "undo", undos.empty() ? var() : var (undos.back().label) }, { "note", note },
                  { "check", check ? var (true) : var() }, { "finds", finds.clone() }, { "learned", learned }, { "tape", tape.toVar() }, { "taping", obj ({ { "folder", tape.where().getFullPathName() }, { "inputs", tapeInputs }, { "main", tapeMain } }) }, { "phones", phonePort }, { "tune", tuneState() }, { "usb", usbState() }, { "startsUp", startup::isOn() }, { "locked", locked }, { "claude", obj ({ { "may", claudeMay }, { "said", claudeSaid }, { "count", claudeCount } }) } });
}

var Mixer::meters()
{
    const juce::ScopedLock l (lock);
    auto o = obj ({});
    for (auto* n : const_cast<Graph&> (engine.graph()).all())
    {
        auto& s = *n->strip;
        Array<var> a { meterDb (s.inMeter.peak[0]), meterDb (s.stereo ? s.inMeter.peak[1].load() : s.inMeter.peak[0].load()),
                       meterDb (s.outMeter.peak[0]), meterDb (s.stereo ? s.outMeter.peak[1].load() : s.outMeter.peak[0].load()), meterDb (s.limiting) };
        put (o, s.id, a);
    }
    auto less = obj ({});                                // how far each compressor that says so is turning down
    for (auto* n : const_cast<Graph&> (engine.graph()).all()) for (auto& s : n->chain) if (s->reduction && s->active()) put (less, s->id, std::round (s->less * 10) / 10);
    Array<var> ins;
    for (auto& p : engine.inputPeaks) ins.add (meterDb (*p));
    return obj ({ { "rev", rev.load() }, { "sound", soundIsOn() }, { "running", engine.isRunning() }, { "load", std::round (engine.load * 1000) / 10 }, { "worst", std::round (engine.worst * 1000) / 10 }, { "peak", std::round (engine.peak * 1000) / 10 }, { "late", engine.late.load() }, { "lostIn", engine.lostIn.load() }, { "lostOut", engine.lostOut.load() }, { "cpu", pc.cpu.load() }, { "memory", pc.memory.load() },
                   { "strips", o }, { "less", less }, { "ins", ins }, { "pc", meterDb (engine.pcPeak) },
                  { "off", offTarget }, { "check", soundcheckVar() }, { "tape", tape.progress() }, { "tune", tuneProgress() } });
}

//================================================================ scenes
var Mixer::capture()
{
    auto o = obj ({});
    auto& g = const_cast<Graph&> (engine.graph());
    for (auto* n : g.all())
    {
        if (n->strip->kind == Strip::mix) continue;
        auto v = stripVar (*n, true);
        auto slots = obj ({});
        for (auto& p : *v["plugins"].getArray()) put (slots, p["id"].toString(), obj ({ { "on", p["on"] }, { "settings", p["settings"] } }));
        auto by = obj ({});                              // by mix, not by its place in the list: places shift when a mix is removed
        for (size_t i = 0; i < g.mixes.size(); ++i) put (by, g.mixes[i].strip->id, nth (v["sends"], (int) i));
        put (o, n->strip->id, obj ({ { "fader", v["fader"] }, { "mute", v["mute"] }, { "pan", v["pan"] }, { "fx", v["fx"] }, { "sendsBy", by }, { "split", v["split"] }, { "knobs", v["knobs"] }, { "slots", slots } }));
    }
    return o;
}

var* Mixer::scene (const String& id)
{
    for (auto& s : *scenes.getArray()) if (s["id"].toString() == id) return &s;
    return nullptr;
}

Array<var> Mixer::sceneMoves (const var& sc, bool doIt)
{
    Array<var> moves;
    const float glide = juce::jlimit (0.1f, 10.0f, (float) (double) sc["glide"]);
    std::vector<std::pair<String, float>> was;
    std::vector<std::pair<String, MemoryBlock>> settings;
    Graph g = engine.graph();
    for (auto* n : g.all())
    {
        const auto& s = *n->strip;
        const auto v = sc["values"][juce::Identifier (s.id)], t = sc["ticks"][juce::Identifier (s.id)];
        if (! v.isObject()) continue;
        auto say = [&] (const String& what, const var& from, const var& to) { moves.add (obj ({ { "strip", s.id }, { "name", s.name }, { "part", String::charToString ((juce::juce_wchar) s.part.load()) }, { "what", what }, { "from", from }, { "to", to } })); };
        auto one = [&] (const String& at, const String& what, const var& to, float secs, float same)
        {
            float lo, hi;
            auto* p = param (s.id + "/" + at, lo, hi);
            if (p == nullptr || to.isVoid()) return;
            const float want = juce::jlimit (lo, hi, (float) (double) to), now = p->get();
            if (std::abs (want - now) < same) return;
            say (what, tidyDb (now), tidyDb (want));
            if (doIt) { was.emplace_back (s.id + "/" + at, now); p->set (want, secs); }
        };
        if (t["mute"]) one ("mute", "mute", (bool) v["mute"] ? 1.0 : 0.0, 0.3f, 0.5f);
        if (t["fader"])
        {
            one ("fader", "fader", v["fader"], glide, 0.05f);
            for (int i = 0; i < (int) g.fx.size(); ++i) one ("fx/" + String (i), g.fx[(size_t) i].strip->name, nth (v["fx"], i), glide, 0.05f);
        }
        if (t["pan"]) one ("pan", "pan", v["pan"], glide, 0.01f);
        if (t["monitors"]) for (int i = 0; i < (int) g.mixes.size(); ++i) one ("send/" + String (i), "in " + g.mixes[(size_t) i].strip->name + "'s mix", v["sendsBy"][juce::Identifier (g.mixes[(size_t) i].strip->id)], glide, 0.05f);
        if (t["plugins"])
        {
            if (n->split.on) for (int i = 0; i < 2; ++i) one ("lane/" + String (i), i ? "side B" : "side A", nth (v["split"]["levels"], i), glide, 0.05f);
            if (n->split.on && n->split.byFrequency) one ("hz", "split at", v["split"]["hz"], 0.5f, 1.0f);
            if (doIt) for (int i = 0; i < 8; ++i) if (const auto k = nth (v["knobs"], i)["value"]; ! k.isVoid()) { was.emplace_back (s.id + "/knob/" + String (i), s.knob[i].get()); const_cast<Strip&> (s).knob[i].set ((float) (double) k); knobsAt[s.id][(size_t) i] = (float) (double) k; }     // the settings they turn come back below
            for (auto& p : n->chain)
            {
                const auto w = v["slots"][juce::Identifier (p->id)];
                if (! w.isObject()) continue;
                const float on = (bool) w["on"] ? 1.0f : 0.0f;
                if (std::abs (on - p->on.get()) > 0.5f)
                {
                    say (p->desc.name, on > 0.5f ? "off" : "on", on > 0.5f ? "on" : "off");
                    if (doIt) { was.emplace_back ("slot/" + p->id + "/on", p->on.get()); p->on.set (on); }
                }
                const auto now = stateOf (*p);
                if (now.toBase64Encoding() == w["settings"].toString()) continue;
                say (p->desc.name, "settings", "");
                if (doIt) { settings.emplace_back (p->id, now); MemoryBlock m; m.fromBase64Encoding (w["settings"].toString()); putState (p, s, m); }
            }
        }
    }
    if (doIt && ! moves.isEmpty())
        addUndo ("scene", [this, was, settings, from = sceneNow, targetsWas = targets.clone(), learnedWas = learned]
        {
            float lo, hi;
            for (auto& [at, v] : was)
                if (auto* p = param (at, lo, hi)) { p->set (v, 1.0f); if (at.contains ("/knob/")) knobsAt[at.upToFirstOccurrenceOf ("/", false, false)][(size_t) at.getLastCharacters (1).getIntValue()] = v; }
            for (auto& [id, m] : settings) { Node* n = nullptr; if (auto s = slot (id, &n)) putState (s, *n->strip, m); }
            sceneNow = from;
            targets = targetsWas; learned = learnedWas;
        });
    return moves;
}

//================================================================ everything else the screen can ask for
String Mixer::sharesOut (const Strip& s, int out, bool stereo)
{
    if (out < 0) return {};
    for (auto& n : engine.graph().inputs)
        if (const auto& o = *n.strip; &o != &s && o.out >= 0 && out < o.out + (o.stereo ? 2 : 1) && o.out < out + (stereo ? 2 : 1)) return o.name;
    return {};
}

var Mixer::act (const var& w)
{
    JUCE_ASSERT_MESSAGE_THREAD
    const String what = w["do"], id = w["id"];
    const auto done = [this] { dirty = true; ++rev; return good(); };
    const auto name = [&] { return w["name"].toString().trim().substring (0, 18); };

    if (leaving && what != "stop" && what != "noted") return fail ("It's updating. Wait until it opens again");
    if (host && (what.startsWith ("tune") || juce::StringArray { "addMix", "copyMix", "soloOut", "startCheck", "stopCheck", "closeCheck", "check", "bringUp", "target", "learn", "analyse", "fix", "keep", "clearFinds",
                                    "recipe", "mine", "buildMix", "newKey", "phones", "learnedSend", "forgetMix" }.contains (what))) return fail ("The Plugin Host doesn't do that. The desk does the mixing");
    if (what.startsWith ("tune")) return actTune (w);
    if (tuning && ! juce::StringArray { "stop", "noted", "lock", "claude", "crash" }.contains (what)) return fail ("It's tuning a speaker. Wait for it to finish, or stop it");
    if (what == "delay")
    {
        if (! host) return fail ("Only the Plugin Host times the USB delay");
        const auto e = startDelay (id);
        return e.isEmpty() ? good() : fail (e);
    }
    if (delaying && ! juce::StringArray { "stop", "noted", "lock", "crash" }.contains (what)) return fail ("It's timing the USB delay. That takes a second");
    if (const auto a = actAuto (w); ! a.isVoid()) return a;
    if (what == "stop" || what == "sound") soundBackBy = 0;
    if (what == "crash" && pretend) { juce::Thread::launch ([] { juce::Thread::sleep (200); volatile int* nowhere = nullptr; *nowhere = 1; }); return good(); }      // for the tests
    if (what == "stop") { endDelay ("STOP was pressed"); endTune ("STOP was pressed"); endSoundcheck ("STOP was pressed"); engine.sound.set (0, 0.05f); engine.tone = -2; ++rev; return good(); }
    if (what == "sound")
    {
        if (! engine.isRunning() && (bool) w["on"]) return fail ("The sound card isn't running. Look in Setup.");
        if ((bool) w["on"]) engine.clearHealth();
        engine.sound.set ((bool) w["on"] ? 1.0f : 0.0f, (bool) w["on"] ? 1.0f : juce::jlimit (0.05f, 2.0f, (float) w["over"]));
        ++rev;
        return good();
    }
    if (what == "undo")
    {
        if (undos.empty()) return fail ("Nothing to undo");
        endSoundcheck ("Undone");
        Undo u;
        { const juce::ScopedLock l (lock); u = undos.back(); undos.pop_back(); }
        u.back();
        return done();
    }
    if (what == "lock" || what == "claude") { const juce::ScopedLock l (lock); (what == "lock" ? locked : claudeMay) = (bool) w["on"]; return done(); }
    if (what == "noted") { const juce::ScopedLock l (lock); note = {}; ++rev; return good(); }

    //---------------- plugins
    if (what == "scan") { plugins.scan ((bool) w["again"]); ++rev; return good(); }
    if (what == "stopScan") { plugins.cancel(); return good(); }
    if (what == "addPlugin")
    {
        auto s = strip (id);
        auto d = plugins.find (w["plugin"].toString());
        if (s == nullptr) return fail ("That channel's gone");
        if (d == nullptr) return fail ("That plugin isn't in the list any more. Find plugins again in Setup.");
        if (const_cast<Graph&> (engine.graph()).find (id)->chain.size() >= 8) return fail ("Eight plugins is the most on one channel");
        String error;
        auto p = makeSlot (*d, *s, nullptr, error);
        if (p == nullptr) return fail (error.isEmpty() ? d->name + " didn't open" : error);
        const double ms = 1000.0 * p->latency / engine.rate();
        // delay on a live channel is worth asking about first; on an FX return nobody hears it
        const bool ask = ms > 0.5 && s->kind != Strip::fx;
        if (ask) p->on.start (0);
        p->lane = const_cast<Graph&> (engine.graph()).find (id)->split.on ? juce::jlimit (0, 3, (int) w["lane"]) : 0;
        change ({ id }, [&] (Graph& g) { auto& c = g.find (id)->chain; c.push_back (p); std::stable_sort (c.begin(), c.end(), [] (auto& a, auto& b) { return a->lane < b->lane; }); });
        addUndo ("adding " + d->name, [this, pid = p->id, id] { closeWindow (pid); change ({ id }, [&] (Graph& g) { if (auto* n = g.find (id)) std::erase_if (n->chain, [&] (auto& x) { return x->id == pid; }); }); });
        return obj ({ { "ok", true }, { "slot", p->id }, { "askMs", ask ? var (ms) : var() }, { "name", d->name } });
    }
    if (what == "removePlugin" || what == "movePlugin" || what == "openPlugin" || what == "retryPlugin" || what == "turn")
    {
        Node* n = nullptr; int at = 0;
        auto p = slot (id, &n, &at);
        if (p == nullptr) return fail ("That plugin's gone");
        const auto s = n->strip;
        if (what == "openPlugin")
        {
            if (! p->working()) return fail (p->desc.name + " isn't working. Try it again first.");
            if (windows.count (id)) { static_cast<PluginWindow*> (windows[id].get())->show(); return good(); }
            windows[id] = std::make_unique<PluginWindow> (p->desc.name + "  |  " + s->name, *p->inst, (int) windows.size(), [this, id] { if (auto x = slot (id)) x->stale = true; closeWindow (id); ++rev; });
            { const juce::ScopedLock l (lock); openIds.add (id); }
            ++rev;
            return good();
        }
        if (what == "retryPlugin") { if (crashedOpening == p->desc.name) crashedOpening = {}; const auto e = reviveSlot (p, *s); return e.isEmpty() ? done() : fail (e); }
        if (what == "turn")         // moves one of the plugin's own settings, 0 to 1
        {
            if (! p->working()) return fail ("Not working");
            auto* q = p->inst->getParameters()[(int) w["index"]];
            if (q == nullptr) return fail ("No such setting");
            q->setValueNotifyingHost (juce::jlimit (0.0f, 1.0f, (float) (double) w["to"]));
            return done();
        }
        if (what == "movePlugin")       // one place earlier or later. At the end of a side, on to the next one
        {
            const auto was = shapeOf (s->id);
            const int by = (int) w["by"] < 0 ? -1 : 1, to = at + by;
            change ({ s->id }, [&] (Graph& g)
            {
                auto* x = g.find (s->id);
                auto& c = x->chain;
                if (to >= 0 && to < (int) c.size() && c[(size_t) to]->lane == p->lane) std::swap (c[(size_t) at], c[(size_t) to]);
                else if (x->split.on && p->lane + by >= 0 && p->lane + by <= 3)
                {
                    const int from = p->lane;
                    c.erase (c.begin() + at);
                    p->lane = from + by;
                    auto spot = std::find_if (c.begin(), c.end(), [&] (auto& y) { return by > 0 ? y->lane >= p->lane : y->lane > p->lane; });
                    c.insert (spot, p);
                }
            });
            addUndo ("moving " + p->desc.name, [this, was, sid = s->id] { putShape (sid, was); });
            return done();
        }
        closeWindow (id);
        change ({ s->id }, [&] (Graph& g) { std::erase_if (g.find (s->id)->chain, [&] (auto& x) { return x == p; }); });
        addUndo ("removing " + p->desc.name, [this, p, sid = s->id, at] { change ({ sid }, [&] (Graph& g) { if (auto* x = g.find (sid)) { p->prepare (engine.rate(), engine.block()); x->chain.insert (x->chain.begin() + juce::jmin (at, (int) x->chain.size()), p); } }); });
        return done();
    }
    if (what == "measure")
    {
        auto* n = const_cast<Graph&> (engine.graph()).find (id);
        if (n == nullptr) return fail ("That channel's gone");
        for (auto& p : n->chain) measure (p, *n->strip);
        return done();
    }
    if (what == "copyChain" || what == "loadChain")
    {
        auto s = strip (what == "copyChain" ? w["to"].toString() : id);
        var from;
        if (what == "copyChain") { if (auto* n = const_cast<Graph&> (engine.graph()).find (id)) from = pack (*n); }
        else for (auto& c : *chains.getArray()) if (c["name"].toString() == w["name"].toString()) from = c;
        if (s == nullptr || ! from["plugins"].isArray()) return fail ("That's gone");
        const auto was = shapeOf (s->id);
        const auto knobsWere = knobs.count (s->id) ? knobs[s->id].clone() : var();
        juce::StringArray problems;
        Node fresh { s, {}, {} };
        unpack (s, from, true, fresh, &problems);
        for (auto& p : was.chain) closeWindow (p->id);
        change ({ s->id }, [&] (Graph& g) { auto* n = g.find (s->id); n->chain = fresh.chain; n->split = fresh.split; });
        addUndo ("the plugins on " + s->name, [this, was, knobsWere, sid = s->id] { putShape (sid, was); const juce::ScopedLock l (lock); if (knobsWere.isArray()) knobs[sid] = knobsWere; else knobs.erase (sid); });
        done();
        return problems.isEmpty() ? good() : obj ({ { "ok", true }, { "note", problems.joinIntoString (". ") } });
    }
    if (what == "saveChain" || what == "deleteChain")
    {
        const juce::ScopedLock l (lock);
        auto fresh = what == "saveChain" ? const_cast<Graph&> (engine.graph()).find (id) : nullptr;
        const auto called = what == "saveChain" ? name() : w["name"].toString();
        if (called.isEmpty()) return fail ("Give it a name");
        auto& list = *chains.getArray();
        list.removeIf ([&] (const var& c) { return c["name"].toString() == called; });
        if (fresh) { auto p = pack (*fresh); put (p, "name", called); list.add (p); }
        return done();
    }

    //---------------- channels and outputs
    if (what == "addChannel" || what == "addMix")
    {
        const bool ch = what == "addChannel";
        if (name().isEmpty()) return fail ("Give it a name");
        if (ch ? engine.graph().inputs.size() >= maxInputs : engine.graph().mixes.size() >= maxMixes) return fail (ch ? "Sixteen is the most" : "Eight is the most");
        endSoundcheck ("The channels changed");
        auto s = std::make_shared<Strip> (ch ? Strip::input : Strip::mix, newId (ch ? "ch" : "mix"), name());
        if (! ch || host) s->fader.start (0);
        if (ch && ! host && (bool) w["pc"]) { s->in = pcIn; s->stereo = true; }
        if (host) { s->part = 'v'; s->ceiling.start (-1); }      // silent until it's given somewhere to go back to
        if (! ch) { const juce::ScopedLock l (lock); for (auto* n : const_cast<Graph&> (engine.graph()).all()) n->strip->send[engine.graph().mixes.size()].set (offDb); }
        change ({}, [&] (Graph& g) { (ch ? g.inputs : g.mixes).push_back ({ s, {} }); });
        done();
        return obj ({ { "ok", true }, { "id", s->id } });
    }
    if (what == "edit")
    {
        auto s = strip (id);
        if (s == nullptr) return fail ("That's gone");
        if (host && (w.hasProperty ("out") || w.hasProperty ("stereo")))        // two on one channel would add up, and neither could be mixed
            if (const auto who = sharesOut (*s, (int) w.getProperty ("out", s->out.load()), (bool) w.getProperty ("stereo", s->stereo.load())); who.isNotEmpty()) return fail (who + " already goes back on that channel. Pick another");
        const bool pc = ! host && s->kind == Strip::input && (int) w["in"] >= pcIn;      // always both sides
        const juce::ScopedLock l (lock);
        if (w.hasProperty ("name")) { if (name().isEmpty()) return fail ("Give it a name"); s->name = name(); }
        if (w.hasProperty ("part") && s->kind == Strip::input) s->part = juce::String ("vgbdo").containsChar (w["part"].toString()[0]) ? (char) w["part"].toString()[0] : 'o';
        if (w.hasProperty ("in") && s->kind == Strip::input) { change ({ id }, [&] (Graph&) { s->in = pc ? pcIn : juce::jlimit (-1, 63, (int) w["in"]); }); }
        if (w.hasProperty ("out") && (host ? s->kind == Strip::input : s->kind == Strip::mix || s->kind == Strip::main)) { change ({ id }, [&] (Graph&) { s->out = juce::jlimit (-1, 63, (int) w["out"]); }); }
        if (const bool two = pc || s->fromPc() || (bool) w["stereo"]; (pc || w.hasProperty ("stereo")) && s->kind == Strip::input && two != s->stereo.load())
        {
            auto chain = const_cast<Graph&> (engine.graph()).find (id)->chain;
            s->duck.set (0, 0.01f);
            if (engine.isRunning()) { juce::Thread::sleep (12); engine.waitForAudio(); }
            for (auto& p : chain) p->hold = true;
            engine.waitForAudio();
            s->stereo = two;
            for (auto& p : chain) { if (p->working()) { p->inst->releaseResources(); fit (*p, *s); p->prepare (engine.rate(), engine.block()); } p->hold = false; }
            engine.waitForAudio();
            s->duck.set (1, 0.02f);
        }
        return done();
    }
    if (what == "remove")
    {
        auto s = strip (id);
        if (s == nullptr || s->kind == Strip::fx || s->kind == Strip::main) return fail ("That one stays");
        endSoundcheck ("The channels changed");
        const bool isMix = s->kind == Strip::mix;
        Node node; int place = -1;
        { auto& list = isMix ? engine.graph().mixes : engine.graph().inputs; for (size_t i = 0; i < list.size(); ++i) if (list[i].strip == s) { node = list[i]; place = (int) i; } }
        if (place < 0) return fail ("That's gone");
        for (auto& p : node.chain) closeWindow (p->id);
        std::vector<std::pair<StripPtr, float>> sent;    // what everything sent to that mix
        if (isMix) for (auto* n : const_cast<Graph&> (engine.graph()).all()) sent.push_back ({ n->strip, n->strip->send[place].get() });
        s->duck.set (0, 0.01f);
        change ({ id }, [&] (Graph& g)
        {
            std::erase_if (g.inputs, [&] (auto& n) { return n.strip == s; });
            std::erase_if (g.mixes, [&] (auto& n) { return n.strip == s; });
            if (isMix) for (auto* n : g.all()) for (int i = place; i < maxMixes; ++i) n->strip->send[i].set (i + 1 < maxMixes ? n->strip->send[i + 1].get() : offDb, 0.001f);
        });
        // Only that one goes back, where it was: whatever has been added or moved since stays.
        addUndo ("removing " + s->name, [this, node, place, isMix, sent]
        {
            if (isMix ? engine.graph().mixes.size() >= maxMixes : engine.graph().inputs.size() >= maxInputs)
            {
                const juce::ScopedLock l (lock);
                note = "Couldn't put " + node.strip->name + " back: there's no room for another.";
                ++rev;
                return;
            }
            for (auto& p : node.chain) p->prepare (engine.rate(), engine.block());
            change ({}, [&] (Graph& g)
            {
                auto& list = isMix ? g.mixes : g.inputs;
                const int at = juce::jmin (place, (int) list.size());
                if (isMix)
                {
                    for (auto* n : g.all()) { auto& sd = n->strip->send; for (int i = maxMixes - 1; i > at; --i) sd[i].set (sd[i - 1].get(), 0.001f); sd[at].set (offDb, 0.001f); }
                    for (auto& [st, v] : sent) st->send[at].set (v, 0.001f);
                }
                list.insert (list.begin() + at, node);
            });
        });
        return done();
    }
    if (what == "move")
    {
        change ({}, [&] (Graph& g) { auto& v = g.inputs; for (size_t i = 0; i < v.size(); ++i) if (v[i].strip->id == id) { const auto to = (int) i + ((int) w["by"] < 0 ? -1 : 1); if (to >= 0 && to < (int) v.size()) std::swap (v[i], v[(size_t) to]); return; } });
        return done();
    }
    if (what == "copyMix")
    {
        int from = -1, to = -1;
        auto& m = engine.graph().mixes;
        for (int i = 0; i < (int) m.size(); ++i) { if (m[(size_t) i].strip->id == id) from = i; if (m[(size_t) i].strip->id == w["to"].toString()) to = i; }
        if (from < 0 || to < 0 || from == to) return fail ("Pick another mix");
        Array<var> list;
        for (auto* n : const_cast<Graph&> (engine.graph()).all())
            if (n->strip->kind == Strip::input || n->strip->kind == Strip::fx) list.add (obj ({ { "at", n->strip->id + "/send/" + String (to) }, { "to", n->strip->send[from].get() } }));
        const auto e = set (list);
        return e.isEmpty() ? done() : fail (e);
    }
    if (what == "soloOut") { engine.soloOut = juce::jlimit (-1, 62, (int) w["out"]); return done(); }

    //---------------- scenes
    if (what == "saveScene")
    {
        const juce::ScopedLock l (lock);
        const auto now = juce::Time::getCurrentTime().formatted ("%d/%m/%Y");
        if (auto* s = scene (id)) { put (*s, "values", capture()); put (*s, "when", now); put (*s, "targets", targets.clone()); put (*s, "learned", learned); sceneNow = id; return done(); }
        if (name().isEmpty()) return fail ("Give it a name");
        auto ticks = obj ({});
        for (auto* n : const_cast<Graph&> (engine.graph()).all())
            if (n->strip->kind != Strip::mix) { const bool m = n->strip->kind == Strip::main; put (ticks, n->strip->id, obj ({ { "fader", ! m }, { "mute", ! m }, { "pan", ! m }, { "plugins", host && ! m }, { "monitors", false } })); }
        const auto fresh = newId ("s");
        scenes.getArray()->add (obj ({ { "id", fresh }, { "name", name() }, { "when", now }, { "glide", 4.0 }, { "ticks", ticks }, { "values", capture() }, { "targets", targets.clone() }, { "learned", learned } }));
        sceneNow = fresh;
        done();
        return obj ({ { "ok", true }, { "id", fresh } });
    }
    if (what == "editScene" || what == "deleteScene" || what == "previewScene" || what == "goScene")
    {
        const juce::ScopedLock l (lock);
        auto* s = scene (id);
        if (s == nullptr) return fail ("That scene's gone");
        if (what == "previewScene") return obj ({ { "ok", true }, { "moves", sceneMoves (*s, false) } });
        if (what == "goScene") { endSoundcheck ("The scene changed"); const auto m = sceneMoves (*s, true); if ((*s)["targets"].isObject()) { targets = (*s)["targets"].clone(); learned = tidyLearned ((*s)["learned"]); } sceneNow = id; done(); return obj ({ { "ok", true }, { "moves", m } }); }
        if (what == "deleteScene")
        {
            const auto was = scenes.clone();
            scenes.getArray()->removeIf ([&] (const var& x) { return x["id"].toString() == id; });
            if (sceneNow == id) sceneNow = {};
            addUndo ("deleting a scene", [this, was] { scenes = was; });
            return done();
        }
        if (w.hasProperty ("name")) { if (name().isEmpty()) return fail ("Give it a name"); put (*s, "name", name()); }
        if (w.hasProperty ("glide")) put (*s, "glide", juce::jlimit (0.1, 10.0, (double) w["glide"]));
        if (auto* t = w["ticks"].getArray())
            for (auto& x : *t)
            {
                const juce::Identifier st (x["strip"].toString());
                if (! std::any_of (std::begin (cols), std::end (cols), [&] (auto* c) { return x["col"].toString() == c; })) return fail ("No such column");
                auto row = (*s)["ticks"][st];
                if (! row.isObject()) { row = obj ({}); put ((*s)["ticks"], st, row); }
                put (row, x["col"].toString(), (bool) x["on"]);
            }
        return done();
    }

    //---------------- sound card
    if (what == "startUp")
    {
        if (pretend) return fail ("The pretend mixer doesn't start with Windows");
        if (! startup::set ((bool) w["on"])) return fail ("Windows wouldn't change that");
        ++rev;
        return good();
    }
    if (what == "card")
    {
        if (tape.recording()) return fail ("Stop recording first");
        endSoundcheck ("The sound card changed");
        engine.sound.set (0, 0.05f);
        juce::Thread::sleep (engine.isRunning() ? 60 : 0);
        looks = 0;
        cardRan = false;                                 // done by hand, so nothing needs saying when it opens
        auto want = cardWant.isObject() ? cardWant.clone() : obj ({});
        for (auto* k : { "type", "name", "rate", "buffer" }) if (w.hasProperty (k)) put (want, k, w[k]);
        const auto e = openCard (want);
        done();
        return e.isEmpty() ? good() : fail (e);
    }
    if (what == "panel") { if (auto* d = card->getCurrentAudioDevice()) if (d->hasControlPanel()) { d->showControlPanel(); lookAtCard(); return good(); } return fail ("This one has no settings window"); }
    if (what == "tone") { if (! engine.isRunning()) return fail ("The sound card isn't running"); engine.tone = juce::jlimit (0, 63, (int) w["out"]); return good(); }
    if (what == "tap")
    {
        const double now = juce::Time::getMillisecondCounterHiRes();
        if (! taps.empty() && now - taps.back() > 2000) taps.clear();
        taps.push_back (now);
        if (taps.size() > 8) taps.erase (taps.begin());
        if (taps.size() > 1) engine.bpm = juce::jlimit (40.0, 240.0, 60000.0 * (double) (taps.size() - 1) / (taps.back() - taps.front()));
        return done();
    }
    if (what == "clearLate") { engine.clearHealth(); ++rev; return good(); }
    return fail ("Don't know how to: " + what);
}
