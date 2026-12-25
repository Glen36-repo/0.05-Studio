#include "Plugins.h"
using juce::File; using juce::String; using juce::var;

Plugins::Plugins (const File& folder) : Thread ("plugin scan"), store (folder.getChildFile ("plugins.xml"))
{
    formats.addDefaultFormats();
    if (auto xml = juce::parseXML (store))
        for (auto* f : xml->getChildIterator())
        {
            auto e = std::make_shared<Found>();
            e->when = f->getStringAttribute ("when").getLargeIntValue();
            e->ok = f->getBoolAttribute ("ok");
            e->why = f->getStringAttribute ("why");
            for (auto* d : f->getChildIterator())
            {
                auto desc = std::make_unique<juce::PluginDescription>();
                if (desc->loadFromXml (*d)) e->list.add (desc.release());
            }
            files[f->getStringAttribute ("path")] = e;
        }
}

Plugins::~Plugins() { stopThread (8000); }

void Plugins::save() const
{
    juce::XmlElement xml ("plugins");
    for (auto& [path, f] : files)
    {
        auto* e = xml.createNewChildElement ("file");
        e->setAttribute ("path", path); e->setAttribute ("when", String (f->when)); e->setAttribute ("ok", f->ok); e->setAttribute ("why", f->why);
        for (auto* d : f->list) e->addChildElement (d->createXml().release());
    }
    xml.writeTo (store);
}

void Plugins::scan (bool again) { if (isThreadRunning()) return; all = again; startThread(); }

static juce::int64 stamp (const File& f)
{
    if (! f.isDirectory()) return f.getLastModificationTime().toMilliseconds();
    juce::int64 t = f.getLastModificationTime().toMilliseconds();
    for (auto& i : juce::RangedDirectoryIterator (f, true, "*", File::findFiles)) t = juce::jmax (t, i.getModificationTime().toMilliseconds());
    return t;
}

void Plugins::run()
{
    juce::VST3PluginFormat vst3;
    auto path = vst3.getDefaultLocationsToSearch();
    for (auto& f : extraFolders) path.add (File (f));
    path.removeRedundantPaths();
    const auto found = vst3.searchPathsForPlugins (path, true, false);
    { const juce::ScopedLock l (lock); done = 0; total = found.size(); std::erase_if (files, [&] (auto& f) { return ! found.contains (f.first); }); }

    for (auto& file : found)
    {
        if (threadShouldExit()) break;
        { const juce::ScopedLock l (lock); now = File (file).getFileNameWithoutExtension(); }
        if (onChange) onChange();
        const auto when = stamp (File (file));
        bool skip;
        { const juce::ScopedLock l (lock); auto it = files.find (file); skip = ! all && it != files.end() && it->second->when == when; }
        if (! skip)
        {
            auto e = std::make_shared<Found>();
            e->when = when;
            const auto out = File::createTempFile (".xml");
            juce::ChildProcess child;
            const juce::StringArray cmd { File::getSpecialLocation (File::currentExecutableFile).getFullPathName(), "--scan-one", file, "--out", out.getFullPathName() };
            if (! child.start (cmd, 0)) e->why = "Couldn't start the check";
            else
            {
                // A Waves shell holds every Waves plugin and opens them one by one, so it gets a long time.
                const auto give = juce::Time::getMillisecondCounter() + (file.containsIgnoreCase ("WaveShell") ? 20u : 3u) * 60000u;
                while (child.isRunning() && ! threadShouldExit() && juce::Time::getMillisecondCounter() < give) wait (50);
                if (child.isRunning()) { child.kill(); e->why = "Took too long to open"; }
                if (threadShouldExit()) { out.deleteFile(); break; }
                if (auto xml = juce::parseXML (out))
                {
                    for (auto* d : xml->getChildIterator())
                    {
                        auto desc = std::make_unique<juce::PluginDescription>();
                        if (desc->loadFromXml (*d) && ! desc->isInstrument) e->list.add (desc.release());
                    }
                    e->ok = xml->getNumChildElements() > 0;
                    if (! e->ok) e->why = "Didn't open. Check its licence, or that it's 64-bit";
                }
                else if (e->why.isEmpty()) e->why = "Crashed while opening";
            }
            out.deleteFile();
            const juce::ScopedLock l (lock);
            files[file] = e;
            save();
        }
        { const juce::ScopedLock l (lock); ++done; }
    }
    { const juce::ScopedLock l (lock); now = {}; save(); }
    if (onChange) juce::MessageManager::callAsync ([f = onChange] { f(); });
}

int Plugins::scanOne (const String& file, const File& out)
{
    juce::VST3PluginFormat vst3;
    juce::OwnedArray<juce::PluginDescription> found;
    vst3.findAllTypesForFile (found, file);
    juce::XmlElement xml ("found");
    for (auto* d : found) xml.addChildElement (d->createXml().release());
    return xml.writeTo (out) ? 0 : 1;
}

std::unique_ptr<juce::PluginDescription> Plugins::find (const String& id) const
{
    const juce::ScopedLock l (lock);
    for (auto& [path, f] : files) for (auto* d : f->list) if (d->createIdentifierString() == id) return std::make_unique<juce::PluginDescription> (*d);
    return nullptr;
}

var Plugins::toVar() const
{
    const juce::ScopedLock l (lock);
    juce::Array<var> list, bad;
    for (auto& [path, f] : files)
    {
        for (auto* d : f->list)
        {
            auto* o = new juce::DynamicObject();
            o->setProperty ("id", d->createIdentifierString()); o->setProperty ("name", d->name);
            o->setProperty ("maker", d->manufacturerName); o->setProperty ("kind", d->category);
            o->setProperty ("ins", d->numInputChannels); o->setProperty ("outs", d->numOutputChannels);
            list.add (var (o));
        }
        if (! f->ok)
        {
            auto* o = new juce::DynamicObject();
            o->setProperty ("name", File (path).getFileNameWithoutExtension()); o->setProperty ("path", path); o->setProperty ("why", f->why);
            bad.add (var (o));
        }
    }
    auto* o = new juce::DynamicObject();
    o->setProperty ("list", list); o->setProperty ("bad", bad);
    return var (o);
}

var Plugins::progress() const
{
    const juce::ScopedLock l (lock);
    int n = 0, bad = 0;
    for (auto& [path, f] : files) { n += f->list.size(); bad += f->ok ? 0 : 1; }
    auto* o = new juce::DynamicObject();
    o->setProperty ("on", isThreadRunning()); o->setProperty ("now", now); o->setProperty ("done", done); o->setProperty ("total", total);
    o->setProperty ("found", n); o->setProperty ("bad", bad);
    return var (o);
}
