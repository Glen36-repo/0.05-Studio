#include "Reduction.h"
#include <pluginterfaces/vst/ivsteditcontroller.h>
using namespace Steinberg;

// From PreSonus's ipslgainreduction.h, which is in the public domain. Not in the nameless namespace below: nothing in this file
// is one of these, so the compiler would work out that there can't be any, and calling it would end the program.
struct IGainReductionInfo : FUnknown { virtual double PLUGIN_API getGainReductionValueInDb() = 0; };

namespace
{
const TUID gainReductionId = INLINE_UID (0x8e3c292c, 0x95924f9d, 0xb2590b1e, 0x100e4198);
const TUID unknownId = INLINE_UID (0x00000000, 0x00000000, 0xC0000000, 0x00000046);

struct Finder : juce::ExtensionsVisitor
{
    void visitVST3Client (const VST3Client& c) override { controller = static_cast<Vst::IEditController*> (c.getControllerPtr()); }
    Vst::IEditController* controller = nullptr;
};
}

Reduction::Reduction (juce::AudioPluginInstance& p)
{
    // Only the controller is asked, which is where this belongs. Asking the main part of Waves 9.92 things starts it again.
    Finder f;
    p.getExtensions (f);
    if (f.controller == nullptr) return;
    void *got = nullptr, *self = nullptr;
    if (f.controller->queryInterface (gainReductionId, &got) == kResultOk && got != nullptr)
    {
        if (f.controller->queryInterface (unknownId, &self) == kResultOk && self != nullptr) static_cast<FUnknown*> (self)->release();
        if (got != self && got != f.controller) info = got;      // some plugins say yes to anything and hand back themselves
        else static_cast<FUnknown*> (got)->release();
    }
}

Reduction::~Reduction() { if (info != nullptr) static_cast<FUnknown*> (info)->release(); }

float Reduction::read() const
{
    const double db = info != nullptr ? static_cast<IGainReductionInfo*> (info)->getGainReductionValueInDb() : 0;
    return std::isfinite (db) && db > -100 ? (float) juce::jmin (0.0, db) : 0.0f;       // Waves C4 says -144 when it has nothing to say
}
