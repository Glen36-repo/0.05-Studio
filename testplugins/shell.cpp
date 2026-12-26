// A pretend WaveShell: one file that holds other plugins (Test Kit and Test Stereo, from the files beside it).
// Like Waves 9.92, a plugin's main part answers for its MIDI controls with the wrong thing, so asking starts it again. Here
// that's a crash. Like the newer ones, its list changes order once it's told which program it's in. "Shell Bad" opens for the scan,
// then takes down whatever program opens it after that.
#include <pluginterfaces/base/ipluginbase.h>
#include <pluginterfaces/base/funknownimpl.h>
#include <pluginterfaces/vst/ivstcomponent.h>
#include <pluginterfaces/vst/ivsteditcontroller.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>
#if _WIN32
 #include <windows.h>
 #define SHOW extern "C" __declspec (dllexport)
#else
 #include <dlfcn.h>
 #define SHOW extern "C" __attribute__ ((visibility ("default")))
#endif
using namespace Steinberg;
namespace Steinberg::Vst { DEF_CLASS_IID (IComponent) DEF_CLASS_IID (IMidiMapping) }
namespace fs = std::filesystem;

static IPluginFactory* open (const char* name)
{
#if _WIN32
    HMODULE me = nullptr;
    GetModuleHandleExW (GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCWSTR) &open, &me);
    wchar_t at[2048]; GetModuleFileNameW (me, at, 2048);
    const fs::path plugins = fs::path (at).parent_path().parent_path().parent_path().parent_path();
    auto lib = LoadLibraryW ((plugins / (std::string (name) + ".vst3") / "Contents" / "x86_64-win" / (std::string (name) + ".vst3")).c_str());
    if (lib == nullptr) return nullptr;
    if (auto f = (bool (*)()) GetProcAddress (lib, "InitDll")) f();
    auto get = (GetFactoryProc) GetProcAddress (lib, "GetPluginFactory");
#else
    Dl_info me; dladdr ((void*) &open, &me);
    const fs::path here = fs::path (me.dli_fname).parent_path();
    auto lib = dlopen ((here.parent_path().parent_path().parent_path() / (std::string (name) + ".vst3") / "Contents" / here.filename() / (std::string (name) + ".so")).c_str(), RTLD_LAZY | RTLD_LOCAL);
    if (lib == nullptr) return nullptr;
    if (auto f = (bool (*) (void*)) dlsym (lib, "ModuleEntry")) f (lib);
    auto get = (GetFactoryProc) dlsym (lib, "GetPluginFactory");
#endif
    return get != nullptr ? get() : nullptr;
}

static void crash() { volatile int* nowhere = nullptr; *nowhere = 1; }

struct Main : Vst::IComponent
{
    explicit Main (Vst::IComponent* i) : in (i) {}
    Vst::IComponent* in;
    bool started = false;
    tresult PLUGIN_API queryInterface (const TUID iid, void** out) override
    {
        const bool midi = FUnknownPrivate::iidEqual (iid, Vst::IMidiMapping::iid);
        if (! midi && ! FUnknownPrivate::iidEqual (iid, FUnknown::iid) && ! FUnknownPrivate::iidEqual (iid, IPluginBase::iid) && ! FUnknownPrivate::iidEqual (iid, Vst::IComponent::iid)) return in->queryInterface (iid, out);
        addRef(); *out = static_cast<IPluginBase*> (this);
        return kResultOk;
    }
    uint32 PLUGIN_API addRef() override { return in->addRef(); }
    uint32 PLUGIN_API release() override { const auto n = in->release(); if (n == 0) delete this; return n; }
    tresult PLUGIN_API initialize (FUnknown* c) override { if (started) crash(); started = true; return in->initialize (c); }
    tresult PLUGIN_API terminate() override { started = false; return in->terminate(); }
    tresult PLUGIN_API getControllerClassId (TUID c) override { return in->getControllerClassId (c); }
    tresult PLUGIN_API setIoMode (Vst::IoMode m) override { return in->setIoMode (m); }
    int32 PLUGIN_API getBusCount (Vst::MediaType t, Vst::BusDirection d) override { return in->getBusCount (t, d); }
    tresult PLUGIN_API getBusInfo (Vst::MediaType t, Vst::BusDirection d, int32 i, Vst::BusInfo& b) override { return in->getBusInfo (t, d, i, b); }
    tresult PLUGIN_API getRoutingInfo (Vst::RoutingInfo& a, Vst::RoutingInfo& b) override { return in->getRoutingInfo (a, b); }
    tresult PLUGIN_API activateBus (Vst::MediaType t, Vst::BusDirection d, int32 i, TBool s) override { return in->activateBus (t, d, i, s); }
    tresult PLUGIN_API setActive (TBool s) override { return in->setActive (s); }
    tresult PLUGIN_API setState (IBStream* s) override { return in->setState (s); }
    tresult PLUGIN_API getState (IBStream* s) override { return in->getState (s); }
};

struct Shell : IPluginFactory3
{
    struct One { IPluginFactory* from; PClassInfo info; bool bad; };
    std::vector<One> sounds, controls, list;
    bool told = false;

    Shell()
    {
        for (auto* name : { "Test Kit", "Test Stereo" })
            if (auto* f = open (name))
                for (int32 i = 0; i < f->countClasses(); ++i)
                {
                    One o { f, {}, false };
                    f->getClassInfo (i, &o.info);
                    const bool sound = std::strcmp (o.info.category, "Audio Module Class") == 0;
                    if (! sound && std::strcmp (o.info.category, "Component Controller Class") != 0) continue;
                    std::snprintf (o.info.name, sizeof (o.info.name), "Shell %s", name + 5);
                    (sound ? sounds : controls).push_back (o);
                }
        if (! sounds.empty())
        {
            One o = sounds[0];
            o.bad = true; o.info.cid[15] ^= 0x55;
            std::snprintf (o.info.name, sizeof (o.info.name), "Shell Bad");
            sounds.push_back (o);
        }
        list = sounds;
    }
    int32 PLUGIN_API countClasses() override { return (int32) list.size(); }
    tresult PLUGIN_API getClassInfo (int32 i, PClassInfo* p) override { if (i < 0 || i >= countClasses()) return kInvalidArgument; *p = list[(size_t) i].info; return kResultOk; }
    tresult PLUGIN_API getClassInfo2 (int32 i, PClassInfo2* p) override
    {
        if (i < 0 || i >= countClasses()) return kInvalidArgument;
        auto& a = list[(size_t) i].info;
        *p = PClassInfo2 (a.cid, a.cardinality, a.category, a.name, 0, "Fx", "Zero Five Test", "1", "VST 3.7");
        return kResultOk;
    }
    tresult PLUGIN_API getClassInfoUnicode (int32 i, PClassInfoW* p) override { PClassInfo2 a; if (getClassInfo2 (i, &a) != kResultOk) return kInvalidArgument; p->fromAscii (a); return kResultOk; }
    tresult PLUGIN_API getFactoryInfo (PFactoryInfo* p) override { *p = PFactoryInfo ("Zero Five Test", "", "", 0); return kResultOk; }
    tresult PLUGIN_API setHostContext (FUnknown*) override
    {
        if (told) return kResultOk;
        told = true;
        list = controls;                                  // the new ones go in front, so every place in the list moves
        list.insert (list.end(), sounds.begin(), sounds.end());
        return kResultOk;
    }
    tresult PLUGIN_API createInstance (FIDString cid, FIDString iid, void** out) override
    {
        *out = nullptr;
        for (auto& o : list)
            if (std::memcmp (cid, o.info.cid, sizeof (TUID)) == 0)
            {
                if (o.bad && told) crash();
                const auto r = o.from->createInstance (o.bad ? sounds[0].info.cid : o.info.cid, iid, out);
                if (r == kResultOk && FUnknownPrivate::iidEqual (iid, Vst::IComponent::iid)) *out = new Main ((Vst::IComponent*) *out);
                return r;
            }
        return kNoInterface;
    }
    tresult PLUGIN_API queryInterface (const TUID iid, void** out) override
    {
        for (auto* mine : { &FUnknown::iid, &IPluginFactory::iid, &IPluginFactory2::iid, &IPluginFactory3::iid })
            if (FUnknownPrivate::iidEqual (iid, *mine)) { *out = static_cast<IPluginFactory3*> (this); return kResultOk; }
        *out = nullptr;
        return kNoInterface;
    }
    uint32 PLUGIN_API addRef() override { return 2; }     // lives as long as the program
    uint32 PLUGIN_API release() override { return 1; }
};

SHOW IPluginFactory* PLUGIN_API GetPluginFactory() { static auto* s = new Shell(); return s; }
#if _WIN32
SHOW bool InitDll() { return true; }
SHOW bool ExitDll() { return true; }
#else
SHOW bool ModuleEntry (void*) { return true; }
SHOW bool ModuleExit() { return true; }
#endif
