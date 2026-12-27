// Opening the mixer when this person signs in to Windows. Windows keeps the list; its own Startup apps page can switch one off as well.
#pragma once
#include <juce_core/juce_core.h>

namespace startup
{
inline const juce::String name = "HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Run\\0.05 Studio Mix Live",
                          switchedOff = "HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\Run\\0.05 Studio Mix Live";

inline bool isOn()
{
   #if JUCE_WINDOWS
    if (! juce::WindowsRegistry::valueExists (name)) return false;
    juce::MemoryBlock b;
    return juce::WindowsRegistry::getBinaryValue (switchedOff, b) == 0 || b.isEmpty() || (b[0] & 1) == 0;       // an odd first byte is off
   #else
    return false;
   #endif
}

inline bool set (bool on)
{
   #if JUCE_WINDOWS
    if (juce::WindowsRegistry::valueExists (switchedOff)) juce::WindowsRegistry::deleteValue (switchedOff);
    if (on) juce::WindowsRegistry::setValue (name, juce::File::getSpecialLocation (juce::File::currentExecutableFile).getFullPathName().quoted());
    else if (juce::WindowsRegistry::valueExists (name)) juce::WindowsRegistry::deleteValue (name);
   #endif
    return isOn() == on;
}
}
