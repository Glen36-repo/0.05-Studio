#include "PcSound.h"
#if JUCE_WINDOWS
 #include <windows.h>
 #include <objbase.h>
 #include <propidl.h>
 #include <mmreg.h>
 #include <mmdeviceapi.h>
 #include <audioclient.h>
 #include <initguid.h>
 #include <functiondiscoverykeys_devpkey.h>
#endif
using juce::String;

PcSound::PcSound (const juce::File& f) : Thread ("pc sound"), pretend (f) {}
PcSound::~PcSound() { stopThread (4000); }

void PcSound::want (bool on, double r)
{
    rate = r;
    if (on && ! isThreadRunning()) startThread (Priority::high);
    if (! on && isThreadRunning()) stopThread (4000);
}

juce::var PcSound::toVar() const
{
    const juce::ScopedLock l (words);
    auto* o = new juce::DynamicObject();
    o->setProperty ("from", from); o->setProperty ("problem", problem);
    return juce::var (o);
}

void PcSound::say (const String& f, const String& p)
{
    const juce::ScopedLock l (words);
    if (f == from && p == problem) return;
    from = f; problem = p;
    ++count;
}

const float* const* PcSound::block (int n)
{
    const juce::SpinLock::ScopedTryLockType l (lock);
    if (! l.isLocked() || feed == nullptr || n > most) return nullptr;
    feed->pull (out[0].data(), out[1].data(), n);
    return ptrs;
}

void PcSound::open (double r)
{
    auto fresh = r > 0 ? std::make_unique<PcFeed> (r, rate.load()) : nullptr;
    const juce::SpinLock::ScopedLockType l (lock);
    std::swap (feed, fresh);
}                                                        // the old one goes here, after the lock: fresh was made first

void PcSound::run()
{
    if (pretend != juce::File())
    {
        const double r = 44100, hears = rate;
        say ("Pretend speakers", {});
        open (r);
        double next = juce::Time::getMillisecondCounterHiRes(), at = 0;
        float tone[441];
        while (! threadShouldExit() && juce::exactlyEqual (hears, rate.load()))
        {
            for (auto& t : tone) { t = 0.2f * (float) std::sin (at); at = std::fmod (at + juce::MathConstants<double>::twoPi * 440 / r, juce::MathConstants<double>::twoPi); }
            if (pretend.exists()) feed->push (tone, tone, 1, 441);
            next += 10;
            if (const double left = next - juce::Time::getMillisecondCounterHiRes(); left > 1) wait ((int) left);
        }
    }
    else
    {
       #if JUCE_WINDOWS
        const bool com = SUCCEEDED (CoInitializeEx (nullptr, COINIT_MULTITHREADED));
        while (! threadShouldExit()) { listen(); open (0); if (! threadShouldExit()) wait (300); }
        if (com) CoUninitialize();
       #else
        say ({}, "It only works on Windows");
        while (! threadShouldExit()) wait (500);
       #endif
    }
    open (0);
    say ({}, {});
}

#if JUCE_WINDOWS
namespace
{
template <typename T> struct Com
{
    ~Com() { if (p != nullptr) p->Release(); }
    T** operator&() { return &p; }
    T* operator->() const { return p; }
    T* p = nullptr;
};

String idOf (IMMDevice* d)
{
    LPWSTR w = nullptr;
    if (d == nullptr || FAILED (d->GetId (&w)) || w == nullptr) return {};
    const String s (w);
    CoTaskMemFree (w);
    return s;
}

String nameOf (IMMDevice* d)
{
    Com<IPropertyStore> store;
    if (FAILED (d->OpenPropertyStore (STGM_READ, &store))) return "Windows";
    PROPVARIANT v;
    PropVariantInit (&v);
    String s = "Windows";
    if (SUCCEEDED (store->GetValue (PKEY_Device_FriendlyName, &v)) && v.vt == VT_LPWSTR && v.pwszVal != nullptr) s = String (v.pwszVal);
    PropVariantClear (&v);
    return s;
}
}

// Listens to Windows' output until it's told to stop, or that output changes or goes.
void PcSound::listen()
{
    const double hears = rate;
    Com<IMMDeviceEnumerator> all;
    Com<IMMDevice> device;
    if (FAILED (CoCreateInstance (__uuidof (MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof (IMMDeviceEnumerator), (void**) &all))) { say ({}, "Windows won't share its sound"); wait (2000); return; }
    if (FAILED (all->GetDefaultAudioEndpoint (eRender, eConsole, &device))) { say ({}, "Windows has no sound output picked"); wait (2000); return; }
    const auto id = idOf (device.p), name = nameOf (device.p);

    Com<IAudioClient> client;
    Com<IAudioCaptureClient> capture;
    WAVEFORMATEX* f = nullptr;
    auto failed = [&] { if (f != nullptr) CoTaskMemFree (f); say (name, "Windows won't share the sound going to " + name); wait (2000); };
    if (FAILED (device->Activate (__uuidof (IAudioClient), CLSCTX_ALL, nullptr, (void**) &client)) || FAILED (client->GetMixFormat (&f)) || f == nullptr) return failed();
    // Windows mixes in 32 bit floats
    const bool floats = f->wBitsPerSample == 32 && (f->wFormatTag == WAVE_FORMAT_IEEE_FLOAT || (f->wFormatTag == WAVE_FORMAT_EXTENSIBLE && ((WAVEFORMATEXTENSIBLE*) f)->SubFormat.Data1 == WAVE_FORMAT_IEEE_FLOAT));
    const int chans = f->nChannels;
    const double comes = f->nSamplesPerSec;
    if (! floats || chans < 1 || FAILED (client->Initialize (AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_LOOPBACK, 2000000, 0, f, nullptr))
        || FAILED (client->GetService (__uuidof (IAudioCaptureClient), (void**) &capture))) return failed();
    CoTaskMemFree (f);
    f = nullptr;
    open (comes);
    if (FAILED (client->Start())) return failed();
    say (name, {});

    auto looked = juce::Time::getMillisecondCounter();
    while (! threadShouldExit() && juce::exactlyEqual (hears, rate.load()))
    {
        UINT32 waiting = 0;
        HRESULT ok = capture->GetNextPacketSize (&waiting);
        while (SUCCEEDED (ok) && waiting > 0)
        {
            BYTE* data = nullptr; UINT32 n = 0; DWORD flags = 0;
            ok = capture->GetBuffer (&data, &n, &flags, nullptr, nullptr);
            if (FAILED (ok)) break;
            const auto* d = (flags & AUDCLNT_BUFFERFLAGS_SILENT) != 0 ? nullptr : (const float*) data;
            feed->push (d, d != nullptr && chans > 1 ? d + 1 : d, chans, (int) n);
            capture->ReleaseBuffer (n);
            ok = capture->GetNextPacketSize (&waiting);
        }
        if (FAILED (ok)) break;                          // unplugged, or its settings changed: open it again
        if (const auto now = juce::Time::getMillisecondCounter(); now - looked > 1000)
        {
            looked = now;
            Com<IMMDevice> newest;
            if (FAILED (all->GetDefaultAudioEndpoint (eRender, eConsole, &newest)) || idOf (newest.p) != id) break;
        }
        wait (5);
    }
    client->Stop();
}
#endif
