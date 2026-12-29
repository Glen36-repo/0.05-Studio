// A pretend Studio 192, or a StudioLive 24R for the Plugin Host, with a made-up band playing into it, for trying things without the real one.
#pragma once
#include "Tune.h"
#include <juce_audio_devices/juce_audio_devices.h>

class PretendCard : public juce::AudioIODevice, private juce::Thread
{
public:
    PretendCard (const juce::String& name, const juce::File& f) : AudioIODevice (name, "Pretend"), Thread ("pretend card"), off (f), room (f.getSiblingFile ("room-on")), loop (f.getSiblingFile ("loop-on")) {}
    ~PretendCard() override { close(); }
    static constexpr int ins = 26, outs = 32;
    juce::StringArray names (const char* what, int n) const { juce::StringArray a; for (int i = 1; i <= n; ++i) a.add (juce::String (what) + " " + juce::String (i)); return a; }
    juce::StringArray getOutputChannelNames() override { return names ("Line Out", outs); }
    juce::StringArray getInputChannelNames() override { return names ("Mic/Line", ins); }
    juce::Array<double> getAvailableSampleRates() override { return { 44100.0, 48000.0, 96000.0 }; }
    juce::Array<int> getAvailableBufferSizes() override { return { 16, 32, 64, 128, 256, 512 }; }
    int getDefaultBufferSize() override { return 128; }
    juce::String open (const juce::BigInteger&, const juce::BigInteger&, double r, int b) override { if (off.exists()) return getName() + " is switched off"; rate = r > 0 ? r : 48000; size = b > 0 ? b : 128; opened = true; return {}; }
    void close() override { stop(); opened = false; }
    bool isOpen() override { return opened; }
    void start (juce::AudioIODeviceCallback* c) override { if (c == nullptr) return; stop(); cb = c; cb->audioDeviceAboutToStart (this); startThread (Priority::highest); }
    void stop() override { stopThread (2000); if (auto* c = std::exchange (cb, nullptr)) c->audioDeviceStopped(); }
    bool isPlaying() override { return isThreadRunning(); }
    juce::String getLastError() override { return {}; }
    int getCurrentBufferSizeSamples() override { return size; }
    double getCurrentSampleRate() override { return rate; }
    int getCurrentBitDepth() override { return 24; }
    juce::BigInteger getActiveOutputChannels() const override { juce::BigInteger b; b.setRange (0, outs, true); return b; }
    juce::BigInteger getActiveInputChannels() const override { juce::BigInteger b; b.setRange (0, ins, true); return b; }
    int getOutputLatencyInSamples() override { return size + 96; }
    int getInputLatencyInSamples() override { return size + 96; }

private:
    void run() override
    {
        juce::AudioBuffer<float> in (ins, size), out (outs, size);
        juce::Random rnd (5);
        // With a file called room-on there, the band is quiet and the mics hear the speakers: a tuning mic on input 9 with a boomy
        // 125 Hz, and each singer's mic its own monitor (outputs 3 to 5), keenest at 2500 Hz.
        bool inRoom = false, looped = false;
        // With a file called loop-on there, outputs 9 and up come back in on the same number, as a desk channel on USB with its
        // Digital Send on Pre does: loopLate samples late, on top of the block the card itself takes.
        std::vector<std::vector<float>> ring ((size_t) juce::jmin (ins, outs), std::vector<float> ((size_t) loopLate, 0.0f));
        int ringAt = 0;
        std::vector<std::vector<float>> late (4, std::vector<float> (400, 0.0f));
        const auto boom = tune::Biquad::peak ({ 125, 9, 3 }, rate), keen = tune::Biquad::peak ({ 2500, 14, 8 }, rate);
        double mem[4][2] {};
        double t = 0, next = juce::Time::getMillisecondCounterHiRes();
        for (int n = 0; ! threadShouldExit(); ++n)
        {
            if (n % 50 == 0) { inRoom = room.exists(); looped = loop.exists(); }
            if (n % 50 == 0) while (off.exists() && ! threadShouldExit()) sleep (50);       // goes quiet and says nothing, as real ones can
            for (int i = 0; i < size; ++i, t += 1 / rate)
            {
                const double tau = juce::MathConstants<double>::twoPi, beat = std::fmod (t, 0.5), bar = std::fmod (t, 8.0);
                auto tone = [&] (double hz, double level) { return level * (std::sin (tau * hz * t) + 0.4 * std::sin (tau * hz * 2 * t) + 0.2 * std::sin (tau * hz * 3 * t)); };
                const double sing = 0.6 + 0.4 * std::sin (tau * 0.4 * t), pluck = std::exp (-beat * 3), kick = std::exp (-std::fmod (t, 1.0) * 14), snare = std::exp (-std::fmod (t + 0.5, 1.0) * 20);
                const double hiss = rnd.nextDouble() * 2 - 1;
                const double s[8] = { tone (220 + 3 * std::sin (tau * 5 * t), bar < 6 ? 0.10 * sing : 0.0005), tone (262, bar > 2 ? 0.07 * sing : 0.0005), tone (330, bar > 3 ? 0.06 * sing : 0.0005),
                                      tone (196, 0.12 * pluck), tone (147, 0.10 * pluck), tone (55, 0.16 * pluck),
                                      std::sin (tau * 60 * t) * 0.4 * kick + hiss * 0.15 * snare, std::sin (tau * 60 * t) * 0.4 * kick + hiss * 0.12 * snare };
                for (int c = 0; c < ins; ++c) in.setSample (c, i, c < 8 ? (float) (s[c] + hiss * 0.0003) : 0.0f);
            }
            if (inRoom)
                for (int i = 0; i < size; ++i)
                {
                    float heard[4] {};
                    for (int c = 0; c < 8; ++c) heard[3] += out.getSample (c, i) * 0.3f;
                    for (int c = 0; c < 3; ++c) heard[c] = out.getSample (c + 2, i) * 0.2f;
                    for (int c = 0; c < 4; ++c)
                    {
                        const auto& f = c == 3 ? boom : keen;
                        const double y = f.b0 * heard[c] + mem[c][0];
                        mem[c][0] = f.b1 * heard[c] - f.a1 * y + mem[c][1]; mem[c][1] = f.b2 * heard[c] - f.a2 * y;
                        float& spot = late[(size_t) c][(size_t) roomAt];
                        in.setSample (c == 3 ? 8 : c, i, spot + (float) (rnd.nextDouble() - 0.5) * 0.0003f);
                        spot = (float) y;
                    }
                    for (int c = 3; c < 8; ++c) in.setSample (c, i, 0);
                    roomAt = (roomAt + 1) % 400;
                }
            if (looped)
                for (int i = 0; i < size; ++i, ringAt = (ringAt + 1) % loopLate)
                    for (size_t c = 8; c < ring.size(); ++c)
                    {
                        float& spot = ring[c][(size_t) ringAt];
                        in.setSample ((int) c, i, spot);
                        spot = out.getSample ((int) c, i);
                    }
            cb->audioDeviceIOCallbackWithContext (in.getArrayOfReadPointers(), ins, out.getArrayOfWritePointers(), outs, size, {});
            next += 1000.0 * size / rate;
            const double left = next - juce::Time::getMillisecondCounterHiRes();
            if (left > 1) sleep ((int) left);
            else if (left < -200) next = juce::Time::getMillisecondCounterHiRes();
        }
    }
    const juce::File off, room, loop;                    // off: there while the card is switched off
    static constexpr int loopLate = 172;
    int roomAt = 0;
    double rate = 48000;
    int size = 128;
    bool opened = false;
    juce::AudioIODeviceCallback* cb = nullptr;
};

class PretendType : public juce::AudioIODeviceType
{
public:
    PretendType (const juce::String& n, const juce::File& f) : AudioIODeviceType ("Pretend"), name (n), off (f) {}
    void scanForDevices() override {}
    juce::StringArray getDeviceNames (bool) const override { return { name }; }
    int getDefaultDeviceIndex (bool) const override { return 0; }
    int getIndexOfDevice (juce::AudioIODevice* d, bool) const override { return d != nullptr ? 0 : -1; }
    bool hasSeparateInputsAndOutputs() const override { return false; }
    juce::AudioIODevice* createDevice (const juce::String& o, const juce::String& i) override { return o.isEmpty() && i.isEmpty() ? nullptr : new PretendCard (name, off); }
    const juce::String name;
    const juce::File off;
};
