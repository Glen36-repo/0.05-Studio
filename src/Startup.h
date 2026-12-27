// Opening the mixer when this person signs in to Windows. Windows keeps the list; its own Startup apps page can switch one off as well.
#pragma once
#include <juce_core/juce_core.h>

namespace startup
{
inline juce::String called (bool host) { return host ? "0.05 Plugin Host" : "0.05 Studio Mix Live"; }
inline juce::String nameOf (bool host) { return "HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Run\\" + called (host); }
inline juce::String switchedOffOf (bool host) { return "HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\Run\\" + called (host); }

inline bool isOn (bool host)
{
   #if JUCE_WINDOWS
    const auto name = nameOf (host), switchedOff = switchedOffOf (host);
    if (! juce::WindowsRegistry::valueExists (name)) return false;
    juce::MemoryBlock b;
    return juce::WindowsRegistry::getBinaryValue (switchedOff, b) == 0 || b.isEmpty() || (b[0] & 1) == 0;       // an odd first byte is off
   #else
    juce::ignoreUnused (host);
    return false;
   #endif
}

inline bool set (bool on, bool host)
{
   #if JUCE_WINDOWS
    const auto name = nameOf (host), switchedOff = switchedOffOf (host);
    if (juce::WindowsRegistry::valueExists (switchedOff)) juce::WindowsRegistry::deleteValue (switchedOff);
    if (on) juce::WindowsRegistry::setValue (name, juce::File::getSpecialLocation (juce::File::currentExecutableFile).getFullPathName().quoted() + (host ? " --host" : ""));
    else if (juce::WindowsRegistry::valueExists (name)) juce::WindowsRegistry::deleteValue (name);
   #endif
    return isOn (host) == on;
}
}
