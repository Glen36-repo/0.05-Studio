#include "Trial.h"
#include "Mixer.h"
#if JUCE_WINDOWS
 #include <windows.h>
#endif
using juce::File; using juce::String;

namespace trial
{
static const char* const fine = "fine";

// Straight out, without letting the plugin tidy up: Waves 9.92 crashes there, and that isn't what's being tried.
static void end()
{
   #if JUCE_WINDOWS
    TerminateProcess (GetCurrentProcess(), 0);
   #else
    juce::Process::terminate();
   #endif
}

// Windows lets a program have 10,000 graphics objects. Past that nothing can draw, and plugins crash.
static bool greedy()
{
   #if JUCE_WINDOWS
    return GetGuiResources (GetCurrentProcess(), GR_GDIOBJECTS) > 2500 || GetGuiResources (GetCurrentProcess(), GR_USEROBJECTS) > 2500;
   #else
    return false;
   #endif
}

String run (const juce::PluginDescription& d, double rate, int block, const File& folder, const std::function<bool()>& stop)
{
    const auto in = File::createTempFile (".xml"), out = File::createTempFile (".txt");
    {
        auto xml = d.createXml();
        xml->setAttribute ("tryRate", rate); xml->setAttribute ("tryBlock", block);
        xml->writeTo (in);
    }
    juce::ChildProcess child;
    String why, code;
    const juce::StringArray cmd { File::getSpecialLocation (File::currentExecutableFile).getFullPathName(), "--try-one", in.getFullPathName(), "--out", out.getFullPathName() };
    const bool began = child.start (cmd, 0);              // if it can't even start, that says nothing about the plugin
    const auto start = juce::Time::getMillisecondCounter();
    bool late = false;
    if (began)
    {
        juce::uint32 good = 0;
        while (child.isRunning())
        {
            const auto now = juce::Time::getMillisecondCounter();
            if (stop()) { child.kill(); in.deleteFile(); out.deleteFile(); return "Closing"; }
            if (good == 0 && out.loadFileAsString() == fine) good = now;
            late = now - start > 90000;
            if (late || (good != 0 && now - good > 2000)) { child.kill(); break; }      // some plugins never let their program end
            juce::Thread::sleep (30);
        }
        const auto got = out.loadFileAsString();
        if (got == fine) late = false;
        else if (got.startsWith ("no: ")) why = d.name + " didn't open: " + got.substring (4);
        else if (late) why = d.name + " took too long to open, so it wasn't added. Check it isn't waiting for a licence.";
        else
        {
            code = "0x" + String::toHexString ((int) child.getExitCode()).toUpperCase();
            why = d.name + " crashed in a test " + (got.isEmpty() ? String ("before it opened") : got) + " (" + code + "), so it wasn't added. The mix is fine.";
        }
    }
    folder.getChildFile ("plugin-tries.txt").appendText (juce::Time::getCurrentTime().formatted ("%d/%m/%Y %H:%M:%S  ") + d.name + "  |  " + d.fileOrIdentifier + "  |  "
        + (! began ? String ("couldn't start the test") : why.isEmpty() ? String (fine) : why) + "  |  " + String ((juce::Time::getMillisecondCounter() - start) / 1000.0, 1) + " s\n");
    in.deleteFile(); out.deleteFile();
    return why;
}

void child (const File& in, const File& out)
{
    juce::PluginDescription d;
    auto xml = juce::parseXML (in);
    if (xml == nullptr || ! d.loadFromXml (*xml)) { out.replaceWithText ("no: couldn't read what to try"); end(); return; }
    const double rate = xml->getDoubleAttribute ("tryRate", 48000);
    const int block = xml->getIntAttribute ("tryBlock", 128);

    static juce::AudioPluginFormatManager formats;
    static Engine engine;
    static Slot slot;
    formats.addDefaultFormats();
    engine.prepare (rate, block);
    String error;
    out.replaceWithText ("while opening");
    auto inst = formats.createPluginInstance (d, rate, block, error);
    if (inst == nullptr) { out.replaceWithText ("no: " + (error.isEmpty() ? String ("it gave no reason") : error)); end(); return; }
    slot.desc = d;
    slot.take (std::move (inst));
    slot.inst->setPlayHead (engine.playHead());
    juce::MidiBuffer midi;
    for (const auto kind : { Strip::input, Strip::main })       // on a mono channel, then on a stereo one
    {
        const Strip strip (kind, "try", "try");
        out.replaceWithText ("while being set up");
        slot.inst->releaseResources();
        Mixer::fit (slot, strip);
        slot.prepare (rate, block);
        out.replaceWithText ("while playing");
        for (int i = 0; i < 20; ++i) { slot.work.clear(); midi.clear(); slot.inst->processBlock (slot.work, midi); }
    }
    out.replaceWithText ("while reading its settings");
    juce::MemoryBlock m;
    slot.inst->getStateInformation (m);
    out.replaceWithText ("just after opening");
    juce::Timer::callAfterDelay (400, [out] { out.replaceWithText (greedy() ? "no: it uses up too much of what Windows needs to draw windows" : fine); end(); });     // time for anything it left for later
}
}
