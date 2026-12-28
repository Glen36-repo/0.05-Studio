#include "Engine.h"
#if JUCE_WINDOWS
 #include <windows.h>
#endif
using juce::AudioBuffer;

namespace
{
constexpr float runaway = 10.0f;    // +20 dBFS out of a plugin is a fault, not music

// A crash inside a plugin comes back here as false, so only that plugin goes off.
#if JUCE_WINDOWS
bool guarded (void (*f) (void*), void* p) noexcept
{
    __try { f (p); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
#else
bool guarded (void (*f) (void*), void* p) noexcept
{
    try { f (p); return true; } catch (...) { return false; }
}
#endif

float peakOf (const float* d, int n)
{
    float p = 0;
    for (int i = 0; i < n; ++i) { const float a = std::abs (d[i]); if (! (a <= p)) p = a; }   // keeps a NaN if there is one
    return p;
}

void addRamp (float* to, const float* from, int n, float g0, float g1)
{
    if (g0 <= 0 && g1 <= 0) return;
    const float d = (g1 - g0) / (float) n;
    for (int i = 0; i < n; ++i) to[i] += from[i] * (g0 + d * (float) (i + 1));
}

void ramp (float* d, int n, float g0, float g1)
{
    if (juce::exactlyEqual (g0, 1.0f) && juce::exactlyEqual (g1, 1.0f)) return;
    const float s = (g1 - g0) / (float) n;
    for (int i = 0; i < n; ++i) d[i] *= g0 + s * (float) (i + 1);
}

// Mono: same loudness wherever it sits, full level hard left or right. Stereo: turns the far side down.
void panGains (float p, bool stereo, float& l, float& r)
{
    p = juce::jlimit (-1.0f, 1.0f, p);
    if (stereo) { l = juce::jmin (1.0f, 1 - p); r = juce::jmin (1.0f, 1 + p); return; }
    const float a = (p + 1) * juce::MathConstants<float>::pi / 4;
    l = std::cos (a); r = std::sin (a);
}
}

Slot::~Slot()
{
    if (inst == nullptr) return;
    inst->removeListener (this);
    if (fault == crashed && reduction) reduction->forget();
    reduction = nullptr;
    if (fault == crashed) inst.release();    // closing a plugin that has crashed can take the program with it
}

void Slot::take (std::unique_ptr<juce::AudioPluginInstance> i) 
{
    reduction = nullptr;
    inst = std::move (i);
    inst->addListener (this);
    if (auto r = std::make_unique<Reduction> (*inst); r->known()) reduction = std::move (r);
}

void Slot::lookAtReduction (bool quiet)
{
    if (reduction == nullptr) return;
    if (! active() || quiet) { less = 0; return; }       // CLA-76 stays where it was when the sound stops
    struct Look { Reduction* r; float db; } look { reduction.get(), 0 };
    if (guarded ([] (void* p) { auto& l = *(Look*) p; l.db = l.r->read(); }, &look)) less = look.db;
    else { fault = crashed; changed = true; }
}

void Slot::audioProcessorParameterChanged (juce::AudioProcessor*, int which, float) { stale = true; moved = which; }

void Crossover::set (float hz, double rate)
{
    if (juce::exactlyEqual (hz, at) && juce::exactlyEqual (rate, was)) return;
    at = hz; was = rate;
    const double w = juce::MathConstants<double>::twoPi * juce::jlimit (20.0, rate * 0.4, (double) hz) / rate, k = std::cos (w), al = std::sin (w) / std::sqrt (2.0), a0 = 1 + al;
    for (int h = 0; h < 2; ++h)
    {
        const double b1 = h ? -(1 + k) : 1 - k;
        c[h][0] = c[h][2] = std::abs (b1) / 2 / a0; c[h][1] = b1 / a0; c[h][3] = -2 * k / a0; c[h][4] = (1 - al) / a0;
    }
}

void Crossover::run (float* low, float* high, int n, int ch)
{
    for (int half = 0; half < 2; ++half)
        for (int twice = 0; twice < 2; ++twice)
        {
            float* d = half ? high : low;
            auto& q = c[half]; auto& m = z[ch][half * 2 + twice];
            for (int i = 0; i < n; ++i) { const double x = d[i], y = q[0] * x + m[0]; m[0] = q[1] * x - q[3] * y + m[1]; m[1] = q[2] * x - q[4] * y; d[i] = (float) y; }
        }
}

void TuneEq::run (const Tuning* t, juce::AudioBuffer<float>& buf, int chans, int n, double rate)
{
    const int want = t != nullptr && t->on ? t->num : 0;
    if (left <= 0 && (want != num || (want != 0 && ! juce::exactlyEqual (at, rate))))
    {
        was = now; now = {}; num = want; at = rate;
        if (want != 0)
            for (int c = 0; c < 2; ++c)
                for (auto& b : t->bands[c]) if (b.on && now.size[c] < tune::maxBands) now.f[c][now.size[c]++] = tune::Biquad::peak (b, rate);
        left = fade = juce::jmax (1, (int) (0.04 * rate));
    }
    if (left <= 0 && num == 0) return;
    for (int c = 0; c < chans; ++c)
    {
        float* d = buf.getWritePointer (c);
        for (int i = 0; i < n; ++i)
        {
            const float x = d[i], y = one (now, c, x);
            d[i] = left > i ? y + (one (was, c, x) - y) * (float) (left - i) / (float) fade : y;
        }
    }
    left = juce::jmax (0, left - n);
    for (int c = 0; c < chans; ++c) for (auto& z : now.z[c]) if (! std::isfinite (z[0])) z[0] = z[1] = 0;
}

void Strip::prepare (int block)
{
    buf.setSize (2, block); buf.clear();
    for (auto& b : side) { b.setSize (2, block); b.clear(); }
    for (auto& b : late) { b.setSize (2, longest); b.clear(); }
    cross.clear();
}

void Slot::prepare (double rate, int block)
{
    if (! working()) return;
    inst->releaseResources();
    inst->setRateAndBufferSizeDetails (rate, block);
    inst->prepareToPlay (rate, block);
    work.setSize (juce::jmax (2, inst->getTotalNumInputChannels(), inst->getTotalNumOutputChannels()), block);
    midi.ensureSize (256);
    latency = juce::jmax (0, inst->getLatencySamples());
}

Engine::Engine()
{
    for (int i = 0; i < 64; ++i) inputPeaks.push_back (std::make_unique<std::atomic<float>> (0.0f));
    mine = std::make_unique<Graph>();
    mine->main.strip = std::make_shared<Strip> (Strip::main, "main", "MAIN");
    live = mine.get();
    prepare (sampleRate, blockSize);
}

Engine::~Engine() { live = nullptr; }

void Engine::prepare (double rate, int block)
{
    sampleRate = rate; blockSize = juce::jmax (16, block);
    clock.restart();
    fall = (float) std::pow (10.0, -20.0 / 20.0 * blockSize / rate);      // meters drop 20 dB a second
    for (auto& b : fxBus) b.setSize (2, blockSize);
    mixBus.setSize (maxMixes, blockSize);
    soloBus.setSize (2, blockSize);
    mainCopy.setSize (2, juce::jmax (blockSize, 8192));
    for (auto* n : mine->all())
    {
        n->strip->prepare (blockSize);
        for (auto& s : n->chain) s->prepare (rate, blockSize);
    }
    load = worst = 0;
    worstNow = worstBefore = 0; worstFor = 0;
}

void Engine::setGraph (Graph g)
{
    for (auto* n : g.all()) if (n->strip->buf.getNumSamples() != blockSize) n->strip->prepare (blockSize);
    auto next = std::make_unique<Graph> (std::move (g));
    live = next.get();
    old.emplace_back (std::move (mine), blocks.load());
    mine = std::move (next);
    tidy();
}

void Engine::tidy()
{
    const auto now = blocks.load();
    std::erase_if (old, [&] (auto& o) { return ! running || now > o.second + 1; });
}

void Engine::waitForAudio()
{
    const auto was = blocks.load();
    for (int i = 0; i < 200 && running && blocks.load() < was + 2; ++i) juce::Thread::sleep (1);
}

juce::Optional<juce::AudioPlayHead::PositionInfo> Engine::getPosition() const
{
    PositionInfo p;
    p.setBpm (bpm.load());
    p.setTimeSignature (TimeSignature { 4, 4 });
    p.setIsPlaying (true);
    p.setTimeInSamples (samples);
    p.setTimeInSeconds ((double) samples / sampleRate);
    p.setPpqPosition (beat);
    p.setPpqPositionOfLastBarStart (std::floor (beat / 4) * 4);
    return p;
}

void Engine::process (const float* const* in, int numIn, float* const* out, int numOut, int n, const float* const* pc)
{
    const juce::ScopedNoDenormals noDenormals;
    const auto start = juce::Time::getHighResolutionTicks();
    running = true;
    pcNow = pc;
    for (int c = 0; c < numOut; ++c) if (out[c] != nullptr) juce::FloatVectorOperations::clear (out[c], n);
    for (int off = 0; off < n; off += blockSize) chunk (in, numIn, out, numOut, off, juce::jmin (blockSize, n - off));

    const double came = juce::Time::highResolutionTicksToSeconds (start), gave = juce::Time::highResolutionTicksToSeconds (juce::Time::getHighResolutionTicks());
    timed ((float) ((gave - came) * sampleRate / n), n);
    const auto lost = clock.block (came, gave, n / sampleRate);
    if (lost.in) ++lostIn;
    if (lost.out) ++lostOut;
    ++blocks;
}

void Engine::timed (float share, int n)
{
    if (share > 1.0f) ++late;
    if (share > peak) peak = share;
    load = load + (share - load) * juce::jmin (1.0f, (float) (n / (sampleRate * 2)));
    if ((worstFor += n) > sampleRate * 5) { worstFor = 0; worstBefore = worstNow; worstNow = 0; }
    worstNow = juce::jmax (worstNow, share);
    worst = juce::jmax (worstNow, worstBefore);
}

void Engine::runSlot (Slot& s, AudioBuffer<float>& buf, int width, int n, float dry)
{
    auto on = s.on.step (n / sampleRate);
    on.from *= dry; on.to *= dry;
    if (! s.working() || s.hold || (on.from <= 0 && on.to <= 0)) return;

    auto& plug = *s.inst;
    const int ins = plug.getMainBusNumInputChannels(), outs = plug.getMainBusNumOutputChannels(), chans = s.work.getNumChannels();
    for (int c = 0; c < chans; ++c)
        if (c == 0 && ins == 1 && width == 2)      // a mono plugin on a stereo strip hears both sides
        {
            s.work.copyFrom (0, 0, buf.getReadPointer (0), n, 0.5f);
            s.work.addFrom (0, 0, buf, 1, 0, n, 0.5f);
        }
        else if (c < ins) s.work.copyFrom (c, 0, buf, juce::jmin (c, width - 1), 0, n);
        else s.work.clear (c, 0, n);

    struct Call { Slot* s; int n; } call { &s, n };
    s.midi.clear();
    const bool ok = guarded ([] (void* p)
    {
        auto& c = *(Call*) p;
        AudioBuffer<float> view (c.s->work.getArrayOfWritePointers(), c.s->work.getNumChannels(), c.n);
        c.s->inst->processBlock (view, c.s->midi);
    }, &call);

    if (! ok) { s.fault = Slot::crashed; s.changed = true; return; }     // the strip carries on with what went in
    for (int c = 0; c < outs; ++c)
    {
        const float p = peakOf (s.work.getReadPointer (c), n);
        if (! std::isfinite (p)) { s.fault = Slot::badSound; s.changed = true; return; }
        if (p > runaway) { s.fault = Slot::tooLoud; s.changed = true; return; }
    }

    if (width == 1 && outs > 1) { s.work.addFrom (0, 0, s.work, 1, 0, n); s.work.applyGain (0, 0, n, 0.5f); }
    for (int c = 0; c < width; ++c)
    {
        const float* wet = s.work.getReadPointer (juce::jmin (c, outs - 1));
        float* d = buf.getWritePointer (c);
        const float step = (on.to - on.from) / (float) n;
        for (int i = 0; i < n; ++i) { const float w = on.from + step * (float) (i + 1); d[i] += (wet[i] - d[i]) * w; }
    }
}

void Engine::runChain (Node& node, int n)
{
    auto& s = *node.strip;
    const auto dry = s.dry.step (n / sampleRate);
    const int width = s.stereo ? 2 : 1;
    for (auto& slot : node.chain) if (! node.split.on || slot->lane == 0) runSlot (*slot, s.buf, width, n, 1.0f - dry.to);
    if (! node.split.on) return;
    runSplit (node, n, dry.to);
    for (auto& slot : node.chain) if (slot->lane == 3) runSlot (*slot, s.buf, width, n, 1.0f - dry.to);
}

void Engine::runSplit (Node& node, int n, float dry)
{
    auto& s = *node.strip;
    const int width = s.stereo ? 2 : 1;
    const auto hz = s.hz.step (n / sampleRate);
    int delay[2] {}; bool any[2] {}, working[2] {};
    for (auto& slot : node.chain)
        if (const int l = slot->lane - 1; l == 0 || l == 1) { any[l] = true; if (slot->active()) { working[l] = true; delay[l] += slot->delay(); } }

    s.cross.set (hz.to, sampleRate);
    for (int c = 0; c < width; ++c)
    {
        for (auto& b : s.side) b.copyFrom (c, 0, s.buf, c, 0, n);
        if (node.split.byFrequency) s.cross.run (s.side[0].getWritePointer (c), s.side[1].getWritePointer (c), n, c);
    }
    for (auto& slot : node.chain) if (const int l = slot->lane - 1; l == 0 || l == 1) runSlot (*slot, s.side[l], width, n, 1.0f - dry);

    // Side by side, an empty side is the plain sound on purpose, but one whose plugins are all off would only double it.
    const float ease = 1.0f - std::exp (-(float) n / (0.01f * (float) sampleRate)), pass0 = s.pass;
    const bool through = ! node.split.byFrequency && ! working[0] && ! working[1];
    s.pass += ((through ? 1.0f : dry) - s.pass) * ease;
    if (std::abs (s.pass - (through ? 1.0f : dry)) < 0.001f) s.pass = through ? 1.0f : dry;
    float g0[2], g1[2];
    for (int l = 0; l < 2; ++l)
    {
        const float want = node.split.byFrequency || ! any[l] || working[l] ? 1.0f : 0.0f, was = s.gate[l];
        s.gate[l] = std::abs (want - was) < 0.001f ? want : was + (want - was) * ease;
        const auto lev = s.lane[l].step (n / sampleRate);
        g0[l] = was * dbGain (lev.from); g1[l] = s.gate[l] * dbGain (lev.to);

        // hold the quicker side back, so the two line up
        const int hold = juce::jlimit (0, Strip::longest - n - 1, juce::jmax (delay[0], delay[1]) - delay[l]);
        for (int c = 0; c < width; ++c)
        {
            float *d = s.side[l].getWritePointer (c), *line = s.late[l].getWritePointer (c);
            for (int i = 0; i < n; ++i) { const int at = (s.lateAt + i) & (Strip::longest - 1); line[at] = d[i]; d[i] = line[(at - hold) & (Strip::longest - 1)]; }
        }
    }
    s.lateAt = (s.lateAt + n) & (Strip::longest - 1);
    for (int c = 0; c < width; ++c)
    {
        float* d = s.buf.getWritePointer (c);
        ramp (d, n, pass0, s.pass);
        for (int l = 0; l < 2; ++l) addRamp (d, s.side[l].getReadPointer (c), n, g0[l] * (1 - pass0), g1[l] * (1 - s.pass));
    }
}

bool Engine::nextFrame (LevelFrame& f)
{
    const auto r = fifo.read (1);
    if (r.blockSize1 == 0) return false;
    f = frames[r.startIndex1];
    return true;
}

// Holds a buffer under a ceiling: down at once, back up over about 0.15 s. Returns the most it turned down.
static float holdUnder (AudioBuffer<float>& buf, int chans, int n, float ceil, double rate, float& g)
{
    const float back = 1.0f - std::exp (-1.0f / (0.15f * (float) rate));
    float least = 1.0f;
    for (int i = 0; i < n; ++i)
    {
        float p = 0;
        for (int c = 0; c < chans; ++c) p = juce::jmax (p, std::abs (buf.getSample (c, i)));
        const float want = p > ceil ? ceil / p : 1.0f;
        g = want < g ? want : juce::jmin (want, g + (1.0f - g) * back);
        least = juce::jmin (least, g);
        for (int c = 0; c < chans; ++c) buf.getWritePointer (c)[i] *= g;
    }
    return least;
}

void Engine::runProbe (const float* const* in, int numIn, float* const* out, int numOut, int off, int n)
{
    Probe* p = probe;
    if (p == nullptr || p->done) return;
    if (sound.get() > 0) p->stop = true;                 // the mics are coming on: get out of the way
    else if (soundRamp.from > 0) return;                 // still fading out
    const float down = 1.0f / (float) (0.01 * sampleRate);
    int at = p->at;
    const int size = (int) p->play.size();
    for (int i = off; i < off + n && at < size; ++i, ++at)
    {
        if (p->stop && (p->fade -= down) <= 0) { p->cut = true; at = size; break; }
        if (p->out >= 0 && p->out < numOut && out[p->out] != nullptr) out[p->out][i] += p->play[(size_t) at] * p->fade;
        for (size_t k = 0; k < p->in.size(); ++k)
        {
            const int c = p->in[k];
            const float x = c >= 0 && c < numIn && in[c] != nullptr ? in[c][i] : 0.0f;
            p->heard[k][(size_t) at] = std::isfinite (x) ? x : 0.0f;
        }
    }
    p->at = at;
    if (at >= size) p->done = true;
}

void Engine::toOutput (Strip& s, float* const* out, int numOut, int off, int n, bool mono)
{
    const auto lim = s.ceiling.step (n / sampleRate);
    const int chans = mono ? 1 : 2, first = s.out;
    const float least = holdUnder (s.buf, chans, n, dbGain (lim.to), sampleRate, s.limit);
    s.limiting = juce::jmin (least, s.limiting + (1.0f - s.limiting) * 0.1f);
    for (int c = 0; c < chans; ++c)
    {
        s.outMeter.feed (c, peakOf (s.buf.getReadPointer (c), n), fall);
        if (first >= 0 && first + c < numOut && out[first + c] != nullptr)
            juce::FloatVectorOperations::add (out[first + c] + off, s.buf.getReadPointer (c), n);
    }
}

void Engine::chunk (const float* const* in, int numIn, float* const* out, int numOut, int off, int n)
{
    Graph& g = *live.load();
    const double secs = n / sampleRate;
    for (auto& b : fxBus) b.clear();
    mixBus.clear(); soloBus.clear();
    auto& mainBuf = g.main.strip->buf;
    mainBuf.clear();
    for (int i = 0; i < numGroups; ++i) { auto r = group[i].step (secs); groupRamp[i] = { dbGain (r.from), dbGain (r.to) }; }
    soundRamp = sound.step (secs);
    for (int c = 0; c < juce::jmin (numIn, (int) inputPeaks.size()); ++c)
        if (in[c] != nullptr) { auto& p = *inputPeaks[(size_t) c]; p = juce::jmax (peakOf (in[c] + off, n), p.load() * fall); }
    pcPeak = juce::jmax (pcNow != nullptr ? juce::jmax (peakOf (pcNow[0] + off, n), peakOf (pcNow[1] + off, n)) : 0.0f, pcPeak.load() * fall);

    // One channel or FX return, out of its chain and into everything that hears it.
    auto feed = [&] (Strip& s)
    {
        const bool wide = s.stereo;
        const auto mute = s.mute.step (secs), duck = s.duck.step (secs), fader = s.fader.step (secs), pan = s.pan.step (secs), solo = s.solo.step (secs);
        for (int c = 0; c < (wide ? 2 : 1); ++c)
        {
            ramp (s.buf.getWritePointer (c), n, duck.from, duck.to);
            s.outMeter.feed (c, peakOf (s.buf.getReadPointer (c), n), fall);
            ramp (s.buf.getWritePointer (c), n, 1 - mute.from, 1 - mute.to);
        }
        const float *l = s.buf.getReadPointer (0), *r = s.buf.getReadPointer (wide ? 1 : 0);
        const int gr = groupOf (s.part);
        const Param::Ramp vol { dbGain (fader.from) * (gr < 0 ? 1 : groupRamp[gr].from), dbGain (fader.to) * (gr < 0 ? 1 : groupRamp[gr].to) };
        float l0, r0, l1, r1;
        panGains (pan.from, wide, l0, r0); panGains (pan.to, wide, l1, r1);
        addRamp (mainBuf.getWritePointer (0), l, n, l0 * vol.from, l1 * vol.to);
        addRamp (mainBuf.getWritePointer (1), r, n, r0 * vol.from, r1 * vol.to);
        addRamp (soloBus.getWritePointer (0), l, n, solo.from, solo.to);
        addRamp (soloBus.getWritePointer (1), r, n, solo.from, solo.to);
        for (int m = 0; m < maxMixes; ++m)
        {
            const auto snd = s.send[m].step (secs);
            const float half = wide ? 0.5f : 1.0f;
            addRamp (mixBus.getWritePointer (m), l, n, half * dbGain (snd.from), half * dbGain (snd.to));
            if (wide) addRamp (mixBus.getWritePointer (m), r, n, half * dbGain (snd.from), half * dbGain (snd.to));
        }
        if (s.kind == Strip::input)
            for (int f = 0; f < numFx; ++f)
            {
                const auto snd = s.fxSend[f].step (secs);
                addRamp (fxBus[f].getWritePointer (0), l, n, dbGain (snd.from) * vol.from, dbGain (snd.to) * vol.to);
                addRamp (fxBus[f].getWritePointer (1), r, n, dbGain (snd.from) * vol.from, dbGain (snd.to) * vol.to);
            }
    };

    for (auto& node : g.inputs)
    {
        auto& s = *node.strip;
        const auto trim = s.trim.step (secs);
        const int first = s.in;
        for (int c = 0; c < 2; ++c)
        {
            const int from = first < 0 ? -1 : first + (s.stereo ? c : 0);
            float* d = s.buf.getWritePointer (c);
            if (from >= 0 && from < numIn && in[from] != nullptr) juce::FloatVectorOperations::copy (d, in[from] + off, n);
            else if (from >= pcIn && from < pcIn + 2 && pcNow != nullptr) juce::FloatVectorOperations::copy (d, pcNow[from - pcIn] + off, n);
            else juce::FloatVectorOperations::clear (d, n);
            if (! std::isfinite (peakOf (d, n))) juce::FloatVectorOperations::clear (d, n);
            if (c == 0 || s.stereo) s.rawPeak = juce::jmax (s.rawPeak, peakOf (d, n));
            ramp (d, n, dbGain (trim.from), dbGain (trim.to));
            s.inMeter.feed (c, peakOf (d, n), fall);
        }
        runChain (node, n);
        for (int c = 0; c < (s.stereo ? 2 : 1); ++c) { const float* d = s.buf.getReadPointer (c); for (int i = 0; i < n; ++i) s.energy += (double) d[i] * d[i]; }
        if (! racks) { feed (s); continue; }
        const auto mute = s.mute.step (secs), duck = s.duck.step (secs), fader = s.fader.step (secs);
        for (int c = 0; c < (s.stereo ? 2 : 1); ++c)
            ramp (s.buf.getWritePointer (c), n, dbGain (fader.from) * (1 - mute.from) * duck.from * soundRamp.from, dbGain (fader.to) * (1 - mute.to) * duck.to * soundRamp.to);
        toOutput (s, out, numOut, off, n, ! s.stereo);
    }
    if (frameSamples += n; frameSamples >= (int) (sampleRate / 20))
    {
        const auto w = fifo.write (1);
        auto* fr = w.blockSize1 > 0 ? &frames[w.startIndex1] : nullptr;
        if (fr) { fr->secs = frameSamples / sampleRate; fr->count = 0; }
        for (auto& node : g.inputs)
        {
            auto& s = *node.strip;
            if (fr && fr->count < maxInputs && ! s.fromPc())
            {
                fr->num[fr->count] = s.num;
                fr->db[fr->count] = (float) (10 * std::log10 (s.energy / frameSamples + 1e-12));
                fr->peak[fr->count++] = juce::Decibels::gainToDecibels (s.rawPeak, -120.0f);
            }
            s.energy = 0; s.rawPeak = 0;
        }
        frameSamples = 0;
    }

    for (size_t f = 0; f < g.fx.size(); ++f)
    {
        auto& node = g.fx[f];
        auto& s = *node.strip;
        for (int c = 0; c < 2; ++c) { s.buf.copyFrom (c, 0, fxBus[f], c, 0, n); s.inMeter.feed (c, peakOf (s.buf.getReadPointer (c), n), fall); }
        // with no plugin working, an FX return would only be the dry sound again, louder
        const bool any = s.dry.get() < 0.5f && std::any_of (node.chain.begin(), node.chain.end(), [] (auto& x) { return x->active(); });
        runChain (node, n);
        if (! any) s.buf.clear();
        feed (s);
    }

    for (size_t m = 0; ! racks && m <= g.mixes.size(); ++m)
    {
        const bool isMain = m == g.mixes.size();
        auto& node = isMain ? g.main : g.mixes[m];
        auto& s = *node.strip;
        if (! isMain) s.buf.copyFrom (0, 0, mixBus, (int) m, 0, n);
        for (int c = 0; c < (isMain ? 2 : 1); ++c) s.inMeter.feed (c, peakOf (s.buf.getReadPointer (c), n), fall);
        runChain (node, n);
        const auto fader = s.fader.step (secs), mute = s.mute.step (secs), duck = s.duck.step (secs);
        if (isMain && off + n <= mainCopy.getNumSamples())
        {
            for (int c = 0; c < 2; ++c)
            {
                mainCopy.copyFrom (c, off, s.buf, c, 0, n);
                ramp (mainCopy.getWritePointer (c, off), n, dbGain (fader.from) * (1 - mute.from) * duck.from, dbGain (fader.to) * (1 - mute.to) * duck.to);
            }
            float* at[2] { mainCopy.getWritePointer (0, off), mainCopy.getWritePointer (1, off) };
            AudioBuffer<float> part (at, 2, n);
            holdUnder (part, 2, n, dbGain (s.ceiling.get()), sampleRate, copyLimit);
        }
        s.eq.run (node.tuning.get(), s.buf, isMain ? 2 : 1, n, sampleRate);     // after the copy for recording: the speakers need it, a recording doesn't
        for (int c = 0; c < (isMain ? 2 : 1); ++c)
            ramp (s.buf.getWritePointer (c), n, dbGain (fader.from) * (1 - mute.from) * duck.from * soundRamp.from,
                                                dbGain (fader.to) * (1 - mute.to) * duck.to * soundRamp.to);
        toOutput (s, out, numOut, off, n, ! isMain);
    }

    // Solo is heard before the faders, so it gets Main's limit too.
    if (const int o = soloOut; o >= 0 && ! racks)
    {
        holdUnder (soloBus, 2, n, dbGain (g.main.strip->ceiling.get()), sampleRate, soloLimit);
        for (int c = 0; c < 2; ++c)
            if (o + c < numOut && out[o + c] != nullptr) addRamp (out[o + c] + off, soloBus.getReadPointer (c), n, soundRamp.from, soundRamp.to);
    }

    // A quiet tone to find which speaker is on which output. Plays for 2 s, fading in and out.
    if (const int t = tone.exchange (-1); t != -1) { toneOut = t; toneLeft = t >= 0 ? (int) (2 * sampleRate) : 0; }
    if (toneLeft > 0)
    {
        const double inc = juce::MathConstants<double>::twoPi * 440.0 / sampleRate;
        const int whole = (int) (2 * sampleRate), edge = (int) (0.05 * sampleRate);
        for (int i = 0; i < n && toneLeft > 0; ++i, --toneLeft)
        {
            const float fade = juce::jmin (1.0f, (float) toneLeft / (float) edge, (float) (whole - toneLeft) / (float) edge);
            if (toneOut < numOut && out[toneOut] != nullptr) out[toneOut][off + i] += 0.03f * fade * (float) std::sin (toneAt);
            toneAt = std::fmod (toneAt + inc, juce::MathConstants<double>::twoPi);
        }
    }

    runProbe (in, numIn, out, numOut, off, n);

    // Last thing before the speakers.
    for (int c = 0; c < numOut; ++c)
        if (out[c] != nullptr)
            for (int i = off; i < off + n; ++i) { const float x = out[c][i]; out[c][i] = std::isfinite (x) ? juce::jlimit (-1.0f, 1.0f, x) : 0.0f; }

    samples += n;
    beat += secs * bpm / 60.0;
}
