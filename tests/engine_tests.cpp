// The sums, checked without a sound card, files or a screen.
#include "../src/Engine.h"
#include "../src/PcFeed.h"
#include <iostream>
#include <thread>

static int bad = 0, ran = 0;
#define CHECK(x) do { ++ran; if (! (x)) { ++bad; std::cout << "FAILED line " << __LINE__ << ": " #x "\n"; } } while (0)
static bool close (float a, float b, float by = 0.002f) { return std::abs (a - b) < by; }

struct Fake : juce::AudioPluginInstance
{
    std::function<float (float)> f;
    explicit Fake (std::function<float (float)> g, bool stereo = true) : AudioPluginInstance (BusesProperties().withInput ("i", stereo ? juce::AudioChannelSet::stereo() : juce::AudioChannelSet::mono()).withOutput ("o", stereo ? juce::AudioChannelSet::stereo() : juce::AudioChannelSet::mono())), f (std::move (g)) {}
    void processBlock (juce::AudioBuffer<float>& b, juce::MidiBuffer&) override { for (int c = 0; c < b.getNumChannels(); ++c) for (int i = 0; i < b.getNumSamples(); ++i) b.setSample (c, i, f (b.getSample (c, i))); }
    const juce::String getName() const override { return "Fake"; }
    void prepareToPlay (double, int) override {}
    void releaseResources() override {}
    double getTailLengthSeconds() const override { return 0; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    juce::AudioProcessorEditor* createEditor() override { return nullptr; }
    bool hasEditor() const override { return false; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}
    void getStateInformation (juce::MemoryBlock&) override {}
    void setStateInformation (const void*, int) override {}
    void fillInPluginDescription (juce::PluginDescription&) const override {}
};

struct Rig
{
    Engine e;
    std::shared_ptr<Strip> ch = std::make_shared<Strip> (Strip::input, "ch1", "VOX"), wide = std::make_shared<Strip> (Strip::input, "ch2", "DRUMS"),
                           fx = std::make_shared<Strip> (Strip::fx, "fx1", "REVERB"), mix = std::make_shared<Strip> (Strip::mix, "mix1", "STEW"), main = std::make_shared<Strip> (Strip::main, "main", "MAIN");
    juce::AudioBuffer<float> in { 8, 4096 }, out { 8, 4096 };
    double phase = 0;
    float level = 0.1f;
    Rig()
    {
        ch->in = 0; ch->part = 'v'; wide->in = 1; wide->stereo = true; wide->part = 'd'; fx->part = 'f';
        main->out = 0; mix->out = 2; main->ceiling.start (-1); mix->ceiling.start (-1); main->fader.start (0); mix->fader.start (0);
        use ({});
        e.prepare (48000, 128);
        e.sound.start (1);
    }
    void use (std::vector<std::shared_ptr<Slot>> chain, std::vector<std::shared_ptr<Slot>> fxChain = {})
    {
        Graph g;
        g.inputs = { { ch, std::move (chain) }, { wide, {} } }; g.fx = { { fx, std::move (fxChain) } }; g.mixes = { { mix, {} } }; g.main = { main, {} };
        e.setGraph (std::move (g));
    }
    std::shared_ptr<Slot> slot (std::function<float (float)> f, bool stereo = true) { auto s = std::make_shared<Slot>(); s->take (std::make_unique<Fake> (std::move (f), stereo)); s->prepare (48000, 128); return s; }
    // plays a 1 kHz tone into input 1 for so many blocks, and returns the peak on an output in the last one
    void play (int blocks, int n = 128)
    {
        for (int b = 0; b < blocks; ++b)
        {
            in.clear();
            for (int i = 0; i < n; ++i) { in.setSample (0, i, level * (float) std::sin (phase)); phase += juce::MathConstants<double>::twoPi * 1000 / 48000; }
            e.process (in.getArrayOfReadPointers(), 8, out.getArrayOfWritePointers(), 8, n);
            last = n;
            for (int c = 0; c < 8; ++c) for (int i = 0; i < n; ++i) { const float v = out.getSample (c, i); if (! std::isfinite (v)) finite = false; if (c == 0) { step = juce::jmax (step, std::abs (v - prev)); prev = v; } }
        }
    }
    float peak (int c) const { return out.getMagnitude (c, 0, last); }
    int last = 0; bool finite = true; float step = 0, prev = 0;
};

int main()
{
    juce::ScopedJuceInitialiser_GUI gui;
    const float root = std::sqrt (0.5f);
    { Rig r; r.play (200); CHECK (r.peak (0) == 0); CHECK (r.peak (2) == 0); }                                   // everything starts down
    { Rig r; r.ch->fader.set (0); r.play (200); CHECK (close (r.peak (0), 0.1f * root)); CHECK (close (r.peak (1), 0.1f * root)); CHECK (r.peak (2) == 0);
      r.ch->pan.set (-1); r.play (200); CHECK (close (r.peak (0), 0.1f)); CHECK (r.peak (1) < 1e-6f);             // hard left is full level
      r.ch->mute.set (1); r.play (200); CHECK (r.peak (0) < 1e-6f); }
    { Rig r; r.ch->send[0].set (0); r.play (200); CHECK (close (r.peak (2), 0.1f)); CHECK (r.peak (0) == 0);      // a monitor doesn't need the PA fader
      r.ch->mute.set (1); r.play (200); CHECK (r.peak (2) < 1e-6f); }
    { Rig r; r.ch->fader.set (0); r.ch->pan.set (-1); r.ch->send[0].set (0); r.play (200); r.e.sound.set (0, 0.05f); r.play (100); CHECK (r.peak (0) == 0); CHECK (r.peak (2) == 0); }
    { Rig r; r.level = 1; r.ch->trim.set (20); r.ch->fader.set (10); r.ch->send[0].set (10); r.main->ceiling.set (-6); r.mix->ceiling.set (-12);  // far too loud, held at the limit
      r.play (400); CHECK (r.peak (0) <= dbGain (-6) + 1e-4f); CHECK (r.peak (2) <= dbGain (-12) + 1e-4f); CHECK (r.peak (0) > 0.4f); CHECK (r.main->limiting < 0.5f); }
    { Rig r; r.ch->fader.set (0); r.ch->pan.set (-1); r.play (200); r.step = 0; const float tone = 0.1f * 0.1309f;          // no clicks: no step bigger than the tone's own
      r.ch->fader.set (-100); r.play (60); CHECK (r.step < tone * 1.1f); CHECK (r.peak (0) == 0); r.step = 0; r.ch->fader.set (0); r.play (60); CHECK (r.step < tone * 1.1f); }
    { Rig r; r.ch->fader.set (0); r.ch->pan.set (-1); r.e.group[0].set (-6.0206f); r.play (200); CHECK (close (r.peak (0), 0.05f)); }
    { Rig r; r.ch->fader.set (0, 4); r.play (750); const float half = r.peak (0); CHECK (half > 0 && half < 0.05f); r.play (800); CHECK (close (r.peak (0), 0.1f * root)); }    // a 4 s glide takes 4 s

    { Rig r; r.level = 1; r.ch->trim.set (20); r.ch->solo.set (1); r.e.soloOut = 4; r.main->ceiling.set (-6); r.play (400);                        // solo has Main's limit
      CHECK (r.peak (4) <= dbGain (-6) + 1e-4f); CHECK (r.peak (4) > 0.4f); CHECK (r.peak (0) == 0); }
    { Rig r; r.ch->pan.set (-1); r.ch->fader.set (0); r.ch->fader.set (0, 4); r.play (750); CHECK (r.peak (0) < 0.01f);                                 // the same place with a longer glide slows it
      r.play (800); CHECK (close (r.peak (0), 0.1f)); r.ch->fader.set (0); r.play (10); CHECK (close (r.peak (0), 0.1f)); }
    { Rig r; r.ch->pan.set (-1); r.ch->fader.set (0, 4, -40); r.play (750); CHECK (r.peak (0) > 0.007f && r.peak (0) < 0.014f); r.play (800); CHECK (close (r.peak (0), 0.1f)); }   // a fade-in that starts where it can be heard

    // plugins
    { Rig r; auto s = r.slot ([] (float x) { return x * 2; }); r.use ({ s }); r.ch->fader.set (0); r.ch->pan.set (-1); r.play (200); CHECK (close (r.peak (0), 0.2f));
      r.step = 0; s->on.set (0); r.play (200); CHECK (close (r.peak (0), 0.1f)); CHECK (r.step < 0.2f * 0.14f); s->on.set (1); r.ch->dry.set (1); r.play (200); CHECK (close (r.peak (0), 0.1f)); }
    { Rig r; auto s = r.slot ([] (float x) { return x * 2; }, false); r.use ({ s }); r.ch->fader.set (0); r.ch->pan.set (-1); r.play (200); CHECK (close (r.peak (0), 0.2f)); }
    struct Naughty { std::function<float (float)> f; int fault; };
    for (auto& n : { Naughty { [] (float) { return std::numeric_limits<float>::quiet_NaN(); }, Slot::badSound }, Naughty { [] (float) { return std::numeric_limits<float>::infinity(); }, Slot::badSound },
                     Naughty { [] (float) { return 50.0f; }, Slot::tooLoud }, Naughty { [] (float) -> float { throw 1; }, Slot::crashed } })
    {
        Rig r; bool go = false;
        auto s = r.slot ([&] (float x) { return go ? n.f (x) : x; });
        r.use ({ s, r.slot ([] (float x) { return x; }) }); r.ch->fader.set (0); r.ch->pan.set (-1); r.play (200); r.step = 0;
        go = true; r.play (200);
        CHECK (s->fault == n.fault); CHECK (s->changed); CHECK (r.finite); CHECK (close (r.peak (0), 0.1f)); CHECK (r.step < 0.1f * 0.14f);     // the singer doesn't drop out
    }
    { Rig r; r.ch->fader.set (0); r.ch->pan.set (-1); r.ch->fxSend[0].set (0); r.fx->fader.set (0); r.play (200); CHECK (close (r.peak (0), 0.1f));     // no plugin, no return
      r.use ({}, { r.slot ([] (float x) { return x * 0.5f; }) }); r.play (200); CHECK (close (r.peak (0), 0.15f)); }

    // splits
    auto lane = [] (std::shared_ptr<Slot> s, int l) { s->lane = l; return s; };
    auto split = [] (Rig& r, std::vector<std::shared_ptr<Slot>> chain, bool freq) { Graph g = r.e.graph(); g.inputs[0].chain = std::move (chain); g.inputs[0].split = { true, freq }; r.e.setGraph (std::move (g)); };
    { Rig r; r.ch->fader.set (0); r.ch->pan.set (-1); split (r, {}, false); r.play (200); CHECK (close (r.peak (0), 0.1f));                              // nothing in it: nothing changes
      auto a = lane (r.slot ([] (float x) { return x * 0.5f; }), 1), b = lane (r.slot ([] (float x) { return x * 2; }), 2);
      split (r, { a, b }, false); r.play (200); CHECK (close (r.peak (0), 0.25f)); r.ch->lane[1].set (-100); r.play (200); CHECK (close (r.peak (0), 0.05f));
      r.ch->lane[1].set (0); b->fault = Slot::crashed; r.play (200); CHECK (close (r.peak (0), 0.05f)); a->on.set (0); r.play (200); CHECK (close (r.peak (0), 0.1f));   // a side that dies goes quiet, both dead is the plain sound
      a->on.set (1); r.ch->dry.set (1); r.play (200); CHECK (close (r.peak (0), 0.1f)); }
    { Rig r; r.ch->fader.set (0); r.ch->pan.set (-1); split (r, {}, true); r.play (400); CHECK (close (r.peak (0), 0.1f, 0.001f)); r.ch->hz.set (1000); r.play (400); CHECK (close (r.peak (0), 0.1f, 0.001f));     // split by frequency adds back up flat
      split (r, { lane (r.slot ([] (float) { return 0.0f; }), 1) }, true); r.ch->hz.set (4000); r.play (400); CHECK (r.peak (0) < 0.01f); r.ch->hz.set (200); r.play (400); CHECK (close (r.peak (0), 0.1f, 0.005f)); }
    { Rig r; r.ch->fader.set (0); r.ch->pan.set (-1); auto line = std::make_shared<std::vector<float>> (); auto at = std::make_shared<size_t> (0); line->assign (24, 0.0f);      // half a cycle late: without lining up it would cancel
      auto s = lane (r.slot ([=] (float x) { std::swap (x, (*line)[*at]); *at = (*at + 1) % 24; return x; }, false), 2); s->latency = 24;
      split (r, { s }, false); r.play (200); CHECK (close (r.peak (0), 0.2f)); CHECK (chainDelay (r.e.graph().inputs[0]) == 24); }

    // the Plugin Host: each input through its plugins and straight back out, and nothing mixed
    { Rig r; r.e.racks = true; r.ch->out = 5; r.wide->out = 6; r.ch->ceiling.start (-1); r.ch->fader.set (0); r.ch->send[0].set (0); r.ch->solo.set (1); r.e.soloOut = 3; r.play (200);
      CHECK (close (r.peak (5), 0.1f)); for (int c : { 0, 1, 2, 3, 4, 6, 7 }) CHECK (r.peak (c) == 0);          // unity, on its own channel only
      auto s = r.slot ([] (float x) { return x * 2; }, false); r.use ({ s }); r.play (200); CHECK (close (r.peak (5), 0.2f));
      s->fault = Slot::crashed; r.play (200); CHECK (close (r.peak (5), 0.1f));                                  // a dead plugin leaves the dry vocal
      s->fault = Slot::fine; r.ch->dry.set (1); r.play (200); CHECK (close (r.peak (5), 0.1f));
      r.ch->mute.set (1); r.play (200); CHECK (r.peak (5) == 0); r.ch->mute.set (0); r.e.sound.set (0, 0.05f); r.play (200); CHECK (r.peak (5) == 0);
      r.e.sound.set (1); r.level = 1; r.ch->trim.set (20); r.play (400); CHECK (r.peak (5) <= dbGain (-1) + 1e-4f); CHECK (r.peak (5) > 0.8f);
      r.ch->out = -1; r.play (50); for (int c = 0; c < 8; ++c) CHECK (r.peak (c) == 0); r.ch->out = 99; r.play (50); CHECK (r.finite); }

    // levels for the soundcheck
    { Rig r; r.play (400); LevelFrame f; int count = 0; double secs = 0; while (r.e.nextFrame (f)) { ++count; secs += f.secs; } CHECK (count > 15 && count < 25); CHECK (std::abs (secs - 400 * 128 / 48000.0) < 0.06);
      CHECK (f.count == 2 && f.num[0] == r.ch->num); CHECK (close (f.db[0], -23.01f, 0.1f)); CHECK (close (f.peak[0], -20, 0.1f)); }

    // a bad input, odd block sizes, missing outputs
    { Rig r; r.ch->fader.set (0); r.play (50); for (int c = 0; c < 8; ++c) for (int i = 0; i < 128; ++i) r.in.setSample (c, i, std::numeric_limits<float>::quiet_NaN());
      r.e.process (r.in.getArrayOfReadPointers(), 8, r.out.getArrayOfWritePointers(), 8, 128); CHECK (std::isfinite (r.peak (0))); r.play (200); CHECK (r.finite); CHECK (close (r.peak (0), 0.1f * root)); }
    { Rig r; r.ch->fader.set (0); r.play (200); for (int n : { 1, 7, 128, 129, 1000, 4096, 64 }) r.play (3, n); r.play (50); CHECK (r.finite); CHECK (close (r.peak (0), 0.1f * root)); }
    // the PC's own sound: both sides reach Main, nothing measures it, and with none there it's silent
    { Rig r; r.wide->in = pcIn; r.wide->fader.set (0); std::vector<float> l (128, 0.2f), rt (128, 0.1f); const float* pc[2] { l.data(), rt.data() };
      auto go = [&] (const float* const* from) { for (int b = 0; b < 60; ++b) r.e.process (r.in.getArrayOfReadPointers(), 8, r.out.getArrayOfWritePointers(), 8, 128, from); };
      r.in.clear(); go (pc); CHECK (close (r.out.getSample (0, 100), 0.2f)); CHECK (close (r.out.getSample (1, 100), 0.1f)); CHECK (close (r.e.pcPeak, 0.2f));
      LevelFrame f; int seen = 0; while (r.e.nextFrame (f)) { ++seen; CHECK (f.count == 1 && f.num[0] == r.ch->num); } CHECK (seen > 0);
      go (nullptr); CHECK (r.out.getMagnitude (0, 128) == 0); }
    // from Windows' clock to the card's: a clean tone at each pair of rates, with clocks that drift, then a gap, then back
    for (auto [from, to] : { std::pair { 44100.0, 48000.0 }, { 48000.0, 48000.0 }, { 96000.0, 44100.0 }, { 48000.0, 96000.0 } })
        for (double drift : { 0.0, 3e-4, -3e-4 })
        {
            PcFeed p (from, to);
            const double w = juce::MathConstants<double>::twoPi * 1000 / from;
            juce::int64 in = 0; double due = 0; float l[128], rt[128], last = 0, jump = 0; double most = 0, power = 0; int zeros = 0, n = 0;
            auto run = [&] (double secs, bool playing)
            {
                jump = 0; most = power = 0; zeros = n = 0;
                for (int b = 0; b < secs * to / 128; ++b)
                {
                    due += 128 / to * from * (1 + drift);
                    const int packet = (int) (from / 100);
                    while (due >= packet) { due -= packet; std::vector<float> x ((size_t) packet * 2); for (int i = 0; i < packet; ++i) { x[(size_t) i * 2] = 0.5f * (float) std::sin (w * (double) in++); x[(size_t) i * 2 + 1] = 0.25f; } if (playing) p.push (x.data(), x.data() + 1, 2, packet); }
                    p.pull (l, rt, 128);
                    for (int i = 0; i < 128; ++i) { jump = juce::jmax (jump, std::abs (l[i] - last)); last = l[i]; most = juce::jmax (most, (double) std::abs (l[i])); power += l[i] * l[i]; zeros += juce::exactlyEqual (rt[i], 0.0f); ++n; }
                }
            };
            const float step = (float) (0.5 * juce::MathConstants<double>::twoPi * 1000 / to) * 1.05f;
            run (1, true); run (60, true);
            CHECK (zeros == 0); CHECK (jump < step); CHECK (close ((float) std::sqrt (2 * power / n), 0.5f, 0.005f)); CHECK (most < 0.505); CHECK (close (rt[64], 0.25f, 0.001f));
            CHECK (p.secsInHand() > 0.06 && p.secsInHand() < 0.14);
            run (1, false); CHECK (l[0] == 0 && rt[127] == 0); CHECK (jump < step + 0.01f);
            run (0.5, true); CHECK (jump < step + 0.01f); CHECK (std::abs (rt[64]) > 0.2f);
        }
    // too many samples for the card's rate are cut off, not folded back down
    { PcFeed p (96000, 44100); std::vector<float> x (960); juce::int64 at = 0; float l[128], rt[128]; double due = 0; float most = 0;
      for (int b = 0; b < 1000; ++b) { for (due += 128 / 44100.0 * 96000; due >= 960; due -= 960) { for (auto& v : x) v = 0.5f * (float) std::sin (juce::MathConstants<double>::twoPi * 30000 / 96000 * (double) at++); p.push (x.data(), x.data(), 1, 960); } p.pull (l, rt, 128); if (b > 200) for (float v : l) most = juce::jmax (most, std::abs (v)); }
      CHECK (most < 0.003f); }
    { Rig r; r.ch->fader.set (0); r.main->out = 7; r.mix->out = 30; r.ch->in = 40; r.play (50); CHECK (r.finite); CHECK (r.peak (7) == 0); }

    // a speaker's EQ: exactly what the sums say, on that speaker only, not in the recording, and no click when it changes
    { Rig r; r.ch->fader.set (0); r.ch->pan.set (-1); r.ch->send[0].set (0); r.play (200); r.step = 0;
      const auto give = [&] (bool on, std::vector<tune::Band> b) { auto t = std::make_shared<Tuning>(); t->on = on; t->bands[0] = std::move (b); Graph g = r.e.graph(); g.main.tuning = t; r.e.setGraph (std::move (g)); };
      give (true, { { 1000, -6.0206f, 2 } }); r.play (200); CHECK (close (r.peak (0), 0.05f)); CHECK (close (r.peak (2), 0.1f)); CHECK (r.step < 0.1f * 0.14f);
      float copy = 0; for (int i = 0; i < 128; ++i) copy = juce::jmax (copy, std::abs (r.e.mainMix (128)[0][i])); CHECK (close (copy, 0.1f));
      give (true, { { 1000, -6.0206f, 2, false } }); r.play (200); CHECK (close (r.peak (0), 0.1f)); give (false, { { 1000, -9, 2 } }); r.play (200); CHECK (close (r.peak (0), 0.1f)); CHECK (r.step < 0.1f * 0.14f);
      give (true, { { 1000, 6, 1 } }); r.level = 1; r.ch->trim.set (20); r.play (400); CHECK (r.peak (0) <= dbGain (-1) + 1e-4f); CHECK (r.finite); }   // a lift still stops at the limit

    // the test sound for tuning: one output, every sample kept, and gone at once when the sound comes on or it's stopped
    { Rig r; r.ch->send[0].set (0); r.ch->fader.set (0); r.e.sound.start (0); Probe p; p.play.assign (1000, 0.05f); p.out = 2; p.in = { 0, 30 }; p.heard.assign (2, std::vector<float> (1000, 9.0f)); r.play (3); r.e.probe = &p;
      r.play (3); CHECK (close (r.peak (2), 0.05f)); CHECK (r.peak (0) == 0 && r.peak (3) == 0); r.play (10); CHECK (p.done && ! p.cut); CHECK (r.peak (2) == 0);
      float most = 0; for (float v : p.heard[0]) most = juce::jmax (most, v); CHECK (close (most, 0.1f)); CHECK (p.heard[1][500] == 0); r.e.probe = nullptr; }
    { Rig r; r.e.sound.start (0); Probe p; p.play.assign (96000, 0.05f); p.out = 2; r.e.probe = &p; r.play (3); CHECK (! p.done); r.e.sound.set (1, 1); r.play (6); CHECK (p.done && p.cut); CHECK (r.peak (2) == 0); r.e.probe = nullptr; }
    { Rig r; r.e.sound.start (0); Probe p; p.play.assign (96000, 0.05f); p.out = 2; r.e.probe = &p; r.play (3); p.stop = true; r.play (6); CHECK (p.done && p.cut); CHECK (r.peak (2) == 0); r.e.probe = nullptr; }

    // the tone for finding speakers
    { Rig r; r.e.sound.start (0); r.e.tone = 3; r.play (200); CHECK (close (r.peak (3), 0.03f)); CHECK (r.peak (0) == 0); r.e.tone = -2; r.play (2); CHECK (r.peak (3) == 0); r.e.tone = 3; r.play (800); CHECK (r.peak (3) == 0); }

    // changing the chain while it's playing, from another thread
    { Rig r; r.ch->fader.set (0); std::atomic<bool> stop { false }; std::thread t ([&] { while (! stop) r.play (1); });
      for (int i = 0; i < 300; ++i) { r.use (i % 2 ? std::vector<std::shared_ptr<Slot>> { r.slot ([] (float x) { return x; }) } : std::vector<std::shared_ptr<Slot>>()); r.e.waitForAudio(); r.e.tidy(); }
      stop = true; t.join(); CHECK (r.finite); }

    // one slow block doesn't make the load jump, but it's remembered for a while
    { Rig r; r.e.prepare (48000, 64); for (int i = 0; i < 7500; ++i) r.e.timed (0.3f, 64); CHECK (std::abs (r.e.load - 0.3f) < 0.01f); CHECK (std::abs (r.e.worst - 0.3f) < 0.001f);
      r.e.timed (1.2f, 64); CHECK (r.e.load < 0.31f); CHECK (r.e.worst > 1.1f); CHECK (r.e.late == 1);
      for (int i = 0; i < 3000; ++i) r.e.timed (0.3f, 64); CHECK (r.e.worst > 1.1f);
      for (int i = 0; i < 8000; ++i) r.e.timed (0.3f, 64); CHECK (r.e.worst < 0.31f); }

    // the slowest block stays until it's cleared
    { Rig r; r.e.prepare (48000, 64); r.e.timed (1.2f, 64); for (int i = 0; i < 20000; ++i) r.e.timed (0.3f, 64); CHECK (r.e.peak > 1.1f); r.e.lostIn = 2; r.e.lostOut = 3; r.e.clearHealth(); CHECK (r.e.peak == 0 && r.e.late == 0 && r.e.lostIn == 0 && r.e.lostOut == 0); }

    // sound lost at the card, told from blocks that are only late
    for (int size : { 16, 64, 256, 512 })
    {
        const double secs = size / 48000.0, quarter = secs / 4;
        struct Card { BlockClock c; juce::Random rnd { 7 }; double at = 100, late = 0, jitter, took, drift = 0; int in = 0, out = 0;
                      void run (double forSecs, double s) { for (int i = 0; i < forSecs / s; ++i) { at += s * (1 + drift); const double came = at + late + rnd.nextDouble() * jitter; const auto l = c.block (came, came + took, s); in += l.in; out += l.out; } } };
        auto card = [&] { Card k; k.jitter = k.took = quarter; k.run (5, secs); return k; };
        { auto k = card(); k.drift = 1e-4; k.run (30, secs); k.drift = -1e-4; k.run (30, secs); CHECK (k.in == 0 && k.out == 0); }      // the card's clock and the PC's never quite agree
        { auto k = card(); k.at += secs * (size < 64 ? 3 : 1); k.run (5, secs); CHECK (k.in == 1); CHECK (k.out == 1); k.at += 0.05; k.run (5, secs); CHECK (k.in == 2 && k.out == 2); }     // blocks that never came
        { auto k = card(); k.late = secs * 1.5; k.run (secs * 1.5, secs); k.late = 0; k.run (5, secs); CHECK (k.in == 0 && k.out == 1); }  // held up, then caught up: nothing lost coming in
        { auto k = card(); k.took = secs * 1.6; k.run (secs * 1.5, secs); k.took = quarter; k.run (5, secs); CHECK (k.in == 0 && k.out == 1); }  // one slow block
        { auto k = card(); k.at += 3; k.c.restart(); k.run (5, secs); CHECK (k.in == 0 && k.out == 0); }
    }

    std::cout << ran - bad << " of " << ran << " checks passed\n";
    return bad ? 1 : 0;
}
