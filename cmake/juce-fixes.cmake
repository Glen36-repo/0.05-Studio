# Two fixes to JUCE for Waves plugins, and one way in, put in as it's downloaded. Run from JUCE's folder. Doing it twice is harmless.
#
# 1. WaveShell holds every Waves plugin, and newer ones list them in a different order once told which program they're in.
#    JUCE before 9.0.2 found a plugin's place in the list first and told it second, so it opened the wrong entry.
#    This is JUCE's own fix (commit 3fa28d0) put into 8.0.10. Take it out once JUCE is 9.0.2 or later.
# 2. Waves 9.92's main part says it can say which MIDI controls it uses, but hands back the wrong thing: each question starts
#    the plugin again and leaks 14 of the 10,000 graphics objects Windows allows a program. JUCE asks 2,080 times. After that
#    nothing can draw, and the next plugin's window can take the program down (Glen's studio PC, 26/12/2026). The plugin's
#    controller, which is where the VST3 rules put this, answers properly. Keep this one when JUCE is updated.
# 3. A way to reach a plugin's controller, to ask how far it's turning the sound down (src/Reduction.cpp). Keep this one too.
set(F modules/juce_audio_processors/format_types/juce_VST3PluginFormat.cpp)
file(READ ${F} T)
string(REPLACE "\r" "" T "${T}")
macro(swap FROM TO)
  string(FIND "${T}" "${TO}" DONE)
  if(DONE EQUAL -1)
    string(FIND "${T}" "${FROM}" AT)
    if(AT EQUAL -1)
      message(FATAL_ERROR "JUCE has changed, so this fix doesn't fit: ${FROM}")
    endif()
    string(REPLACE "${FROM}" "${TO}" T "${T}")
  endif()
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
swap("        editController2.loadFrom (holder->component.get());
        midiMapping.loadFrom (holder->component.get());
"
     "        editController2.loadFrom (holder->component.get());
        midiMapping.loadFrom (editController.get());
")
swap("        if (midiMapping == nullptr)         midiMapping.loadFrom (editController.get());
"
     "        if (midiMapping == nullptr)         midiMapping.loadFrom (holder->component.get());
        if (VSTComSmartPtr<FUnknown> self; self.loadFrom (holder->component.get()) && (void*) midiMapping.get() == (void*) self.get())
            midiMapping = nullptr;
")
swap("            Vst::IComponent* getIComponentPtr() const noexcept override   { return instance->holder->component.get(); }
"
     "            Vst::IComponent* getIComponentPtr() const noexcept override   { return instance->holder->component.get(); }
            void* getControllerPtr() const noexcept override              { return instance->editController.get(); }
")
file(WRITE ${F} "${T}")
set(F modules/juce_audio_processors/utilities/juce_ExtensionsVisitor.h)
file(READ ${F} T)
string(REPLACE "\r" "" T "${T}")
swap("        virtual Steinberg::Vst::IComponent* getIComponentPtr() const noexcept = 0;
"
     "        virtual Steinberg::Vst::IComponent* getIComponentPtr() const noexcept = 0;
        virtual void* getControllerPtr() const noexcept { return nullptr; }     // a Steinberg::Vst::IEditController*
")
file(WRITE ${F} "${T}")
