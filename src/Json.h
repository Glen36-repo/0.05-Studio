// Small helpers for the JSON the screen and the saved files use.
#pragma once
#include <juce_core/juce_core.h>

namespace json
{
using Pairs = std::initializer_list<std::pair<const char*, juce::var>>;
inline juce::var obj (Pairs p) { auto* o = new juce::DynamicObject(); for (auto& [k, v] : p) o->setProperty (k, v); return juce::var (o); }
inline void put (const juce::var& o, const juce::Identifier& k, const juce::var& v) { if (auto* d = o.getDynamicObject()) d->setProperty (k, v); }
inline juce::var emptyList() { return juce::var (juce::Array<juce::var>()); }
// the nth thing in a list, or nothing if it isn't a list or isn't that long. JUCE's own [] crashes there
inline juce::var nth (const juce::var& v, int i) { auto* a = v.getArray(); return a != nullptr && i >= 0 && i < a->size() ? a->getReference (i) : juce::var(); }
inline double tidyDb (float v) { return std::round (v * 100.0) / 100.0; }
inline juce::var good() { return obj ({ { "ok", true } }); }
}
