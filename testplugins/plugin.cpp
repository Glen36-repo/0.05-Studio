// Plugins for testing the mixer. "Test Kit" can behave badly on purpose: its first setting picks how.
#include <juce_audio_processors/juce_audio_processors.h>
#include <pluginterfaces/base/funknown.h>

// PreSonus's way for a compressor to say how far it's turning down. Written out again here, so the mixer's copy is checked against it.
struct GainInfo : Steinberg::FUnknown { virtual double PLUGIN_API getGainReductionValueInDb() = 0; };
static const Steinberg::TUID gainInfoId = INLINE_UID (0x8e3c292c, 0x95924f9d, 0xb2590b1e, 0x100e4198);

class TestPlugin : public juce::AudioProcessor, private juce::Timer, private juce::VST3ClientExtensions, private GainInfo
{
public:
    enum Mode { gain, late, lateButQuietAboutIt, notNumbers, crash, blast };
    TestPlugin() : AudioProcessor (BusesProperties().withInput ("In", juce::AudioChannelSet::stereo()).withOutput ("Out", juce::AudioChannelSet::stereo()).withInput ("Side", juce::AudioChannelSet::stereo(), false))
    {
        addParameter (mode = new juce::AudioParameterChoice ({ "mode", 1 }, "Mode", { "Gain", "Late", "Late, says nothing", "Not numbers", "Crash", "Blast" }, 0));
        addParameter (level = new juce::AudioParameterFloat ({ "level", 1 }, "Level", 0.0f, 2.0f, 1.0f));
        startTimer (30);
    }
    const juce::String getName() const override { return JucePlugin_Name; }
    bool isBusesLayoutSupported (const BusesLayout& l) const override
    {
        const auto in = l.getMainInputChannelSet(), out = l.getMainOutputChannelSet();
       #if TEST_Stereo
        return in == juce::AudioChannelSet::stereo() && out == in;
       #else
        return in == out && (in == juce::AudioChannelSet::mono() || in == juce::AudioChannelSet::stereo());
       #endif
    }
    void prepareToPlay (double, int) override { for (auto& d : line) d.assign (4096, 0.0f); at = 0; tell(); }
    void releaseResources() override {}
    void processBlock (juce::AudioBuffer<float>& b, juce::MidiBuffer&) override
    {
        const int m = mode->getIndex();
        if (m == crash)
        {
           #if JUCE_WINDOWS
            volatile int* nowhere = nullptr; *nowhere = 1;
           #else
            throw 1;
           #endif
        }
        const int wait = m == late ? 480 : m == lateButQuietAboutIt ? 192 : 0, chans = juce::jmin (2, getMainBusNumOutputChannels());
        for (int i = 0; i < b.getNumSamples(); ++i, at = (at + 1) % 4096)
            for (int c = 0; c < chans; ++c)
            {
                line[c][(size_t) at] = b.getSample (c, i);
                float v = line[c][(size_t) ((at + 4096 - wait) % 4096)] * *level;
                if (m == notNumbers) v = std::numeric_limits<float>::quiet_NaN();
                if (m == blast) v = 40.0f;
                b.setSample (c, i, v);
            }
    }
    // Test Kit's level under 1 counts as turning down. Test Stereo doesn't say.
    juce::VST3ClientExtensions* getVST3ClientExtensions() override { return this; }
    int32_t queryIEditController (const Steinberg::TUID id, void** out) override
    {
       #if ! TEST_Stereo
        if (std::memcmp (id, gainInfoId, sizeof (Steinberg::TUID)) == 0) { *out = static_cast<GainInfo*> (this); return Steinberg::kResultOk; }
       #endif
        *out = nullptr;
        return Steinberg::kNoInterface;
    }
    Steinberg::tresult PLUGIN_API queryInterface (const Steinberg::TUID, void** out) override { *out = nullptr; return Steinberg::kNoInterface; }
    Steinberg::uint32 PLUGIN_API addRef() override { return 1; }
    Steinberg::uint32 PLUGIN_API release() override { return 1; }
    double PLUGIN_API getGainReductionValueInDb() override { return juce::jmin (0.0, (double) juce::Decibels::gainToDecibels (level->get())); }

    void tell() { setLatencySamples (mode->getIndex() == late ? 480 : 0); }
    juce::AudioProcessorEditor* createEditor() override { return new juce::GenericAudioProcessorEditor (*this); }
    bool hasEditor() const override { return true; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 0; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}
    void getStateInformation (juce::MemoryBlock& m) override { juce::MemoryOutputStream o (m, false); o.writeInt (mode->getIndex()); o.writeFloat (*level); }
    void setStateInformation (const void* d, int n) override
    {
        if (n < 8) return;
        juce::MemoryInputStream i (d, (size_t) n, false);
        *mode = i.readInt(); *level = i.readFloat();
        tell();
    }
private:
    void timerCallback() override { tell(); }
    juce::AudioParameterChoice* mode;
    juce::AudioParameterFloat* level;
    std::vector<float> line[2];
    int at = 0;
};
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new TestPlugin(); }
