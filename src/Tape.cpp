#include "Tape.h"
using juce::File; using juce::String; using juce::var;

static constexpr juce::int64 gb = 1024 * 1024 * 1024;

Tape::Tape (const File& f) : folder (f) { disk.startThread(); }
Tape::~Tape() { stopRecording(); stopPlaying(); disk.stopThread (4000); }

String Tape::keepIn (const File& f)
{
    if (isRecording) return "Stop recording first";
    if (isPlaying) return "Stop playing first";
    if (f == folder) return {};
    if (! f.isDirectory() && f.createDirectory().failed()) return "Couldn't make that folder";
    const auto test = f.getNonexistentChildFile ("studio-mix-test", ".tmp");
    if (! test.replaceWithText ("x")) return "That folder can't be written to";
    test.deleteFile();
    const juce::ScopedLock m (meta);
    folder = f;
    list = var();
    return {};
}

String Tape::record (const String& name, const std::vector<Track>& tracks, bool mainToo, double r)
{
    if (isRecording) return "Already recording";
    if (isPlaying) return "Stop playing first";
    if (tracks.empty() && ! mainToo) return "Nothing to record. No channel has an input";
    if (! folder.isDirectory() && folder.createDirectory().failed()) return "The folder for recordings isn't there: " + folder.getFullPathName() + ". Plug its drive in, or pick another";
    if (folder.getBytesFreeOnVolume() < 2 * gb) return "Not enough room on the disk";
    const auto when = juce::Time::getCurrentTime();
    const auto dir = folder.getNonexistentChildFile (when.formatted ("%Y-%m-%d %H.%M"), "", false);
    if (dir.createDirectory().failed()) return "Couldn't make a folder for it";

    juce::WavAudioFormat wav;
    std::vector<Writer> fresh;
    juce::Array<var> files;
    auto open = [&] (const Track& t, bool main)
    {
        const auto file = dir.getChildFile (String (files.size() + 1).paddedLeft ('0', 2) + " " + File::createLegalFileName (t.name) + ".wav");
        std::unique_ptr<juce::OutputStream> s = file.createOutputStream();
        if (s == nullptr) return false;
        auto w = wav.createWriterFor (s, juce::AudioFormatWriterOptions().withSampleRate (r).withNumChannels (t.stereo ? 2 : 1).withBitsPerSample (24));
        if (w == nullptr) return false;
        auto tw = std::make_unique<juce::AudioFormatWriter::ThreadedWriter> (w.release(), disk, (int) r * 4);
        tw->setFlushInterval ((int) r * 5);              // so a power cut only loses the last few seconds
        fresh.push_back ({ std::move (tw), t.first, t.stereo, main });
        auto* o = new juce::DynamicObject();
        o->setProperty ("file", file.getFileName()); o->setProperty ("id", t.id); o->setProperty ("name", t.name); o->setProperty ("in", t.first); o->setProperty ("stereo", t.stereo); o->setProperty ("mix", main);
        files.add (var (o));
        return true;
    };
    bool ok = true;
    for (auto& t : tracks) ok = ok && open (t, false);
    if (mainToo) ok = ok && open ({ "main", "MAIN MIX", 0, true }, true);
    if (! ok) { fresh.clear(); dir.deleteRecursively(); return "Couldn't make the files"; }

    auto* o = new juce::DynamicObject();
    o->setProperty ("name", name.isEmpty() ? when.formatted ("%d/%m/%Y %H:%M") : name); o->setProperty ("when", when.formatted ("%d/%m/%Y %H:%M"));
    o->setProperty ("rate", r); o->setProperty ("tracks", files);
    info = var (o);
    now = dir; rate = r; done = 0; lost = 0; problem = {};
    dir.getChildFile ("take.json").replaceWithText (juce::JSON::toString (info));
    { const juce::SpinLock::ScopedLockType l (lock); writers = std::move (fresh); }
    isRecording = true;
    const juce::ScopedLock m (meta);
    list = var();
    return {};
}

void Tape::stopRecording()
{
    if (! isRecording.exchange (false)) return;
    std::vector<Writer> old;
    { const juce::SpinLock::ScopedLockType l (lock); std::swap (old, writers); }
    old.clear();                                         // writes what's left and closes the files
    info.getDynamicObject()->setProperty ("secs", (double) done / rate);
    info.getDynamicObject()->setProperty ("lost", lost.load());
    now.getChildFile ("take.json").replaceWithText (juce::JSON::toString (info));
    const juce::ScopedLock m (meta);
    list = var();
}

String Tape::play (const String& take, const std::map<String, int>& patch, double r, int block)
{
    if (isRecording) return "Stop recording first";
    stopPlaying();
    if (take.isEmpty() || take.containsAnyOf ("/\\") || take.contains ("..")) return "That recording's gone";
    const auto dir = folder.getChildFile (take);
    const var t = juce::JSON::parse (dir.getChildFile ("take.json"));
    auto* tracks = t["tracks"].getArray();
    if (tracks == nullptr) return "That recording's gone";
    if (std::abs ((double) t["rate"] - r) > 1) return "It was recorded at " + String ((double) t["rate"] / 1000) + " kHz. Set the sound card to that first";
    juce::WavAudioFormat wav;
    std::vector<Reader> fresh;
    juce::int64 longest = 0;
    const bool onlyMain = std::all_of (tracks->begin(), tracks->end(), [] (auto& f) { return (bool) f["mix"]; });
    if (onlyMain) return "That one is only the main output, so it can't be played through the mixer. Show the files, and play it from there";
    for (auto& f : *tracks)
    {
        if (f["mix"]) continue;
        const auto p = patch.find (f["id"].toString());   // to wherever that channel listens now
        const int first = p != patch.end() ? p->second : (int) f["in"];
        auto file = dir.getChildFile (f["file"].toString());
        if (first < 0 || first > 62 || ! file.isAChildOf (dir)) continue;
        std::unique_ptr<juce::AudioFormatReader> s (wav.createReaderFor (file.createInputStream().release(), true));
        if (s == nullptr) continue;
        longest = juce::jmax (longest, s->lengthInSamples);
        const int ch = (int) s->numChannels;
        fresh.push_back ({ std::make_unique<juce::BufferingAudioReader> (s.release(), disk, (int) r * 4), first, juce::jmin (2, ch) });
    }
    if (fresh.empty() || longest == 0) return "There's nothing in it";
    rate = r; size = juce::jmax (block, 16); length = longest; at = 0; problem = {};
    played.assign (64, std::vector<float> ((size_t) size, 0.0f));
    ptrs.clear();
    for (auto& v : played) ptrs.push_back (v.data());
    juce::AudioBuffer<float> first (2, size);
    for (auto& f : fresh) { f.file->setReadTimeout (1000); f.file->read (&first, 0, size, 0, true, true); f.file->setReadTimeout (0); }   // have the start ready
    { const juce::SpinLock::ScopedLockType l (lock); readers = std::move (fresh); }
    { const juce::ScopedLock m (meta); playingId = take; }
    isPlaying = true;
    return {};
}

void Tape::stopPlaying()
{
    if (! isPlaying.exchange (false)) return;
    std::vector<Reader> old;
    { const juce::SpinLock::ScopedLockType l (lock); std::swap (old, readers); }
    const juce::ScopedLock m (meta);
    playingId = {};
}

void Tape::seek (double secs) { if (isPlaying) at = juce::jlimit ((juce::int64) 0, length, (juce::int64) (secs * rate)); }

String Tape::remove (const String& take)
{
    if (take.isEmpty() || take.containsAnyOf ("/\\") || take.contains ("..")) return "That recording's gone";
    const auto dir = folder.getChildFile (take);
    if (! dir.getChildFile ("take.json").existsAsFile()) return "That recording's gone";
    if ((isRecording && dir == now) || (isPlaying && take == playingId)) return "Stop it first";
    const juce::ScopedLock m (meta);
    list = var();
    return dir.moveToTrash() ? String() : "Couldn't move it to the recycle bin";
}

void Tape::check()
{
    if (isPlaying && at >= length) stopPlaying();
    if (isRecording && ! now.isDirectory()) { stopRecording(); problem = "The drive for recordings has gone, so recording stopped."; return; }
    if (isRecording && folder.getBytesFreeOnVolume() < gb) { stopRecording(); problem = "The disk is nearly full, so recording stopped. What you have is saved."; }
}

const float* const* Tape::before (const float* const* in, int& numIn, int n)
{
    if (! isPlaying || n > size) return in;
    const juce::SpinLock::ScopedTryLockType l (lock);
    for (auto& v : played) std::fill (v.begin(), v.end(), 0.0f);
    if (l.isLocked())
    {
        const auto from = at.load();
        for (auto& r : readers)
        {
            float* d[2] { played[(size_t) r.first].data(), played[(size_t) r.first + 1].data() };
            juce::AudioBuffer<float> b (d, r.chans, n);
            if (from < length) r.file->read (&b, 0, n, from, true, true);
        }
        auto want = from;
        at.compare_exchange_strong (want, juce::jmin (length, from + n));       // unless someone has moved it
    }
    numIn = (int) ptrs.size();
    return ptrs.data();
}

void Tape::after (const float* const* in, int numIn, const float* const* main, int n)
{
    if (! isRecording) return;
    const juce::SpinLock::ScopedTryLockType l (lock);
    if (! l.isLocked()) { ++lost; return; }
    for (auto& w : writers)
    {
        const auto* from = w.main ? main : in;
        const int count = w.main ? (main != nullptr ? 2 : 0) : numIn, last = w.first + (w.stereo ? 1 : 0);
        if (last >= count || from[w.first] == nullptr || from[last] == nullptr) continue;
        const float* d[2] { from[w.first], from[last] };
        if (! w.file->write (d, n)) ++lost;
    }
    done += n;
}

var Tape::toVar()
{
    const juce::ScopedLock m (meta);
    if (list.isArray() && seen == folder.isDirectory()) return list.clone();
    seen = folder.isDirectory();
    juce::Array<var> a;
    auto dirs = folder.findChildFiles (File::findDirectories, false);
    dirs.sort();
    for (int i = dirs.size(); --i >= 0;)
    {
        const var t = juce::JSON::parse (dirs[i].getChildFile ("take.json"));
        if (! t.isObject()) continue;
        auto* o = new juce::DynamicObject();
        juce::int64 bytes = 0;
        for (auto& f : dirs[i].findChildFiles (File::findFiles, false, "*.wav")) bytes += f.getSize();
        double secs = t["secs"];
        if (t["secs"].isVoid()) if (auto* tr = t["tracks"].getArray(); tr && ! tr->isEmpty()) secs = (double) dirs[i].getChildFile ((*tr)[0]["file"].toString()).getSize() / ((double) t["rate"] * ((*tr)[0]["stereo"] ? 6 : 3));   // it was cut short
        o->setProperty ("id", dirs[i].getFileName()); o->setProperty ("name", t["name"]); o->setProperty ("when", t["when"]); o->setProperty ("secs", secs); o->setProperty ("mb", (double) (bytes / 1000000)); o->setProperty ("lost", t["lost"]);
        if (auto* tr = t["tracks"].getArray()) o->setProperty ("onlyMain", std::all_of (tr->begin(), tr->end(), [] (auto& x) { return (bool) x["mix"]; }));
        a.add (var (o));
    }
    list = a;
    return list.clone();
}

var Tape::progress()
{
    const juce::ScopedLock m (meta);
    auto* o = new juce::DynamicObject();
    o->setProperty ("recording", isRecording.load()); o->setProperty ("playing", isPlaying ? playingId : String());
    o->setProperty ("at", isRecording ? (double) done / rate : (double) at / rate); o->setProperty ("length", (double) length / rate); o->setProperty ("lost", lost.load());
    return var (o);
}
