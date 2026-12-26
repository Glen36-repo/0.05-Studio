# WaveShell holds every Waves plugin, and lists them in a different order once it's told which program it's in.
# JUCE before 9.0.2 found a plugin's place in the list first and told it second, so it opened the wrong entry.
# This is JUCE's own fix (commit 3fa28d0) put into 8.0.10. Take it out once JUCE is 9.0.2 or later.
# Run from JUCE's folder. Doing it twice is harmless.
set(F modules/juce_audio_processors/format_types/juce_VST3PluginFormat.cpp)
file(READ ${F} T)
string(REPLACE "\r" "" T "${T}")
if(T MATCHES "FUnknown& hostContext")
  return()
endif()
macro(swap FROM TO)
  string(FIND "${T}" "${FROM}" AT)
  if(AT EQUAL -1)
    message(FATAL_ERROR "JUCE has changed, so the Waves fix doesn't fit: ${FROM}")
  endif()
  string(REPLACE "${FROM}" "${TO}" T "${T}")
endmacro()
swap("static VST3ModuleHandle create (const File& pluginFile, const PluginDescription& desc)"
     "static VST3ModuleHandle create (const File& pluginFile, const PluginDescription& desc, FUnknown& hostContext)")
swap("        const auto numClasses = factory->countClasses();
        result.classIndex ="
     "        if (VSTComSmartPtr<IPluginFactory3> pf3; pf3.loadFrom (factory.get()))
            pf3->setHostContext (&hostContext);

        const auto numClasses = factory->countClasses();
        result.classIndex =")
swap("explicit VST3ComponentHolder (const VST3ModuleHandle& m)
        : module (m)
    {
        host = addVSTComSmartPtrOwner (new VST3HostContext());
    }"
     "VST3ComponentHolder (const VST3ModuleHandle& m, VSTComSmartPtr<VST3HostContext> h)
        : module (m), host (h)
    {
    }")
swap("    const auto module = VST3ModuleHandle::create (file, description);"
     "    const auto host = addVSTComSmartPtrOwner (new VST3HostContext());
    const auto module = VST3ModuleHandle::create (file, description, *host->getFUnknown());")
swap("std::make_unique<VST3ComponentHolder> (module)" "std::make_unique<VST3ComponentHolder> (module, host)")
file(WRITE ${F} "${T}")
