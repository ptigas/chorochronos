#include "Emitter.h"
#include "RoomEngine.h"
#include "Theme.h"
#include <cmath>
#include <map>

using APVTS = juce::AudioProcessorValueTreeState;
using namespace theme;

namespace
{
float levelNorm (float lin) { return juce::jlimit (0.0f, 1.0f, (juce::Decibels::gainToDecibels (lin, -60.0f) + 60.0f) / 60.0f); }

void emitterSetParam (void* owner, const char* id, float v)   // OSC / Room -> this effect (message thread)
{
    auto* e = static_cast<EmitterProcessor*> (owner);
    if (auto* r = dynamic_cast<juce::RangedAudioParameter*> (e->apvts.getParameter (id)))
        r->setValueNotifyingHost (r->convertTo0to1 (r->getNormalisableRange().snapToLegalValue (v)));
}
void emitterGesture (void* owner, const char* id, bool begin)
{
    auto* e = static_cast<EmitterProcessor*> (owner);
    if (auto* prm = e->apvts.getParameter (id)) begin ? prm->beginChangeGesture() : prm->endChangeGesture();
}
int pow2AtLeast (int v) { int n = 1; while (n < v) n <<= 1; return n; }
} // namespace

APVTS::ParameterLayout EmitterProcessor::createParams (Kind k)
{
    using namespace juce;
    APVTS::ParameterLayout l;
    auto metres = AudioParameterFloatAttributes{}.withLabel ("m");
    auto dB = AudioParameterFloatAttributes{}.withLabel ("dB");
    const bool sc = k == Kind::scatter;
    l.add (std::make_unique<AudioParameterFloat> (ParameterID { "x", 1 }, sc ? "Origin X" : "Centre X", NormalisableRange<float> (-12.f, 12.f, 0.01f), 0.f, metres));
    const bool centred = k == Kind::ring || k == Kind::spectral || k == Kind::swarm;
    l.add (std::make_unique<AudioParameterFloat> (ParameterID { "y", 1 }, sc ? "Origin Y" : "Centre Y", NormalisableRange<float> (-12.f, 12.f, 0.01f), centred ? 0.f : 3.f, metres));
    l.add (std::make_unique<AudioParameterFloat> (ParameterID { "z", 1 }, "Height", NormalisableRange<float> (0.f, 8.f, 0.01f), k == Kind::ring || k == Kind::spectral ? 1.8f : 1.5f, metres));
    if (sc)
    {
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "density", 1 }, "Density", NormalisableRange<float> (0.5f, 150.f, 0.1f, 0.4f), 20.f,
                                                      AudioParameterFloatAttributes{}.withLabel ("/s")));
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "size", 1 }, "Grain Size", NormalisableRange<float> (8.f, 800.f, 1.f, 0.45f), 140.f,
                                                      AudioParameterFloatAttributes{}.withLabel ("ms")));
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "time", 1 }, "Scatter Time", NormalisableRange<float> (0.f, 6.f, 0.01f, 0.6f), 1.2f,
                                                      AudioParameterFloatAttributes{}.withLabel ("s")));
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "feedback", 1 }, "Feedback", NormalisableRange<float> (0.f, 0.92f, 0.01f), 0.3f));
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "radius", 1 }, "Start Radius", NormalisableRange<float> (0.f, 10.f, 0.01f, 0.6f), 1.0f, metres));
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "speed", 1 }, "Flight Speed", NormalisableRange<float> (0.f, 30.f, 0.01f, 0.5f), 4.f,
                                                      AudioParameterFloatAttributes{}.withLabel ("m/s")));
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "height", 1 }, "Vertical Scatter", NormalisableRange<float> (0.f, 1.f, 0.01f), 0.3f));
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "pitch", 1 }, "Pitch Jitter", NormalisableRange<float> (0.f, 12.f, 0.01f, 0.5f), 0.f,
                                                      AudioParameterFloatAttributes{}.withLabel ("st")));
        l.add (std::make_unique<AudioParameterInt> (ParameterID { "voices", 1 }, "Voices", 4, kMaxVoices, 16));
    }
    else if (k == Kind::drift)
    {
        auto pct = AudioParameterFloatAttributes{};
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "time", 1 }, "Time", NormalisableRange<float> (0.02f, 3.f, 0.001f, 0.5f), 0.4f,
                                                      AudioParameterFloatAttributes{}.withLabel ("s")));
        l.add (std::make_unique<AudioParameterChoice> (ParameterID { "sync", 1 }, "Sync", StringArray { "Off", "1/16", "1/8", "1/8 dotted", "1/4", "1/4 dotted", "1/2", "1 bar" }, 0));
        l.add (std::make_unique<AudioParameterInt> (ParameterID { "voices", 1 }, "Repeats", 1, 16, 8));
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "decay", 1 }, "Decay", NormalisableRange<float> (-24.f, 0.f, 0.1f), -2.5f,
                                                      AudioParameterFloatAttributes{}.withLabel ("dB/rep")));
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "speed", 1 }, "Outward Speed", NormalisableRange<float> (0.f, 20.f, 0.01f, 0.5f), 3.f,
                                                      AudioParameterFloatAttributes{}.withLabel ("m/s")));
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "direction", 1 }, "Direction", NormalisableRange<float> (-180.f, 180.f, 0.1f), 0.f,
                                                      AudioParameterFloatAttributes{}.withLabel (juce::String::fromUTF8 ("\xc2\xb0"))));
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "spiral", 1 }, "Spiral", NormalisableRange<float> (-180.f, 180.f, 0.1f), 30.f,
                                                      AudioParameterFloatAttributes{}.withLabel (juce::String::fromUTF8 ("\xc2\xb0/rep"))));
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "stretch", 1 }, "Stretch", NormalisableRange<float> (1.f, 2.f, 0.01f), 1.25f,
                                                      AudioParameterFloatAttributes{}.withLabel ("x/rep")));
        l.add (std::make_unique<AudioParameterBool> (ParameterID { "tape", 1 }, "Tape (pitch falls)", false));
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "darken", 1 }, "Darken", NormalisableRange<float> (0.f, 1.f, 0.01f), 0.4f, pct));
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "widen", 1 }, "Widen", NormalisableRange<float> (0.f, 1.f, 0.01f), 0.3f, pct));
    }
    else if (k == Kind::ricochet)
    {
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "sens", 1 }, "Sensitivity", NormalisableRange<float> (0.f, 1.f, 0.01f), 0.5f));
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "speed", 1 }, "Ball Speed", NormalisableRange<float> (0.f, 25.f, 0.01f, 0.5f), 6.f,
                                                      AudioParameterFloatAttributes{}.withLabel ("m/s")));
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "direction", 1 }, "Direction", NormalisableRange<float> (-180.f, 180.f, 0.1f), 0.f,
                                                      AudioParameterFloatAttributes{}.withLabel (juce::String::fromUTF8 ("\xc2\xb0"))));
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "jitter", 1 }, "Angle Jitter", NormalisableRange<float> (0.f, 180.f, 0.1f), 70.f,
                                                      AudioParameterFloatAttributes{}.withLabel (juce::String::fromUTF8 ("\xc2\xb0"))));
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "bounce", 1 }, "First Bounce", NormalisableRange<float> (0.05f, 2.f, 0.001f, 0.5f), 0.45f,
                                                      AudioParameterFloatAttributes{}.withLabel ("s")));
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "restitution", 1 }, "Restitution", NormalisableRange<float> (0.3f, 0.95f, 0.01f), 0.75f));
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "hitlen", 1 }, "Hit Length", NormalisableRange<float> (15.f, 600.f, 1.f, 0.5f), 120.f,
                                                      AudioParameterFloatAttributes{}.withLabel ("ms")));
        l.add (std::make_unique<AudioParameterInt> (ParameterID { "voices", 1 }, "Balls", 1, 16, 6));
    }
    else if (k == Kind::swarm)
    {
        l.add (std::make_unique<AudioParameterInt> (ParameterID { "voices", 1 }, "Birds", 4, kMaxVoices, 12));
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "speed", 1 }, "Max Speed", NormalisableRange<float> (0.2f, 15.f, 0.01f, 0.5f), 2.5f,
                                                      AudioParameterFloatAttributes{}.withLabel ("m/s")));
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "cohesion", 1 }, "Cohesion", NormalisableRange<float> (0.f, 1.f, 0.01f), 0.5f));
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "separation", 1 }, "Separation", NormalisableRange<float> (0.f, 1.f, 0.01f), 0.5f));
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "alignment", 1 }, "Alignment", NormalisableRange<float> (0.f, 1.f, 0.01f), 0.5f));
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "wander", 1 }, "Wander", NormalisableRange<float> (0.f, 1.f, 0.01f), 0.4f));
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "leader", 1 }, "Leader Pull", NormalisableRange<float> (0.f, 1.f, 0.01f), 0.4f));
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "delays", 1 }, "Delay Spread", NormalisableRange<float> (0.f, 300.f, 0.1f, 0.5f), 60.f,
                                                      AudioParameterFloatAttributes{}.withLabel ("ms")));
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "height", 1 }, "Vertical", NormalisableRange<float> (0.f, 1.f, 0.01f), 0.2f));
    }
    else if (k == Kind::spectral)
    {
        l.add (std::make_unique<AudioParameterInt> (ParameterID { "voices", 1 }, "Bands", 3, 16, 8));
        l.add (std::make_unique<AudioParameterChoice> (ParameterID { "layout", 1 }, "Layout", StringArray { "Ring", "Line" }, 0));
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "radius", 1 }, "Radius / Length", NormalisableRange<float> (0.f, 16.f, 0.01f, 0.6f), 5.f, metres));
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "rotate", 1 }, "Rotate", NormalisableRange<float> (-360.f, 360.f, 0.1f), 0.f,
                                                      AudioParameterFloatAttributes{}.withLabel (juce::String::fromUTF8 ("\xc2\xb0/s"))));
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "angle", 1 }, "Angle", NormalisableRange<float> (-180.f, 180.f, 0.1f), 0.f,
                                                      AudioParameterFloatAttributes{}.withLabel (juce::String::fromUTF8 ("\xc2\xb0"))));
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "lo", 1 }, "Low Edge", NormalisableRange<float> (20.f, 2000.f, 1.f, 0.4f), 80.f,
                                                      AudioParameterFloatAttributes{}.withLabel ("Hz")));
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "hi", 1 }, "High Edge", NormalisableRange<float> (1000.f, 20000.f, 1.f, 0.4f), 12000.f,
                                                      AudioParameterFloatAttributes{}.withLabel ("Hz")));
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "lift", 1 }, "Lift Highs", NormalisableRange<float> (0.f, 4.f, 0.01f), 0.f, metres));
    }
    else
    {
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "radius", 1 }, "Radius", NormalisableRange<float> (0.f, 16.f, 0.01f, 0.6f), 4.f, metres));
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "spin", 1 }, "Spin", NormalisableRange<float> (-360.f, 360.f, 0.1f), 0.f,
                                                      AudioParameterFloatAttributes{}.withLabel (juce::String::fromUTF8 ("\xc2\xb0/s"))));
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "diffuse", 1 }, "Diffusion", NormalisableRange<float> (0.f, 1.f, 0.01f), 0.7f));
        l.add (std::make_unique<AudioParameterInt> (ParameterID { "voices", 1 }, "Voices", 3, 16, 8));
    }
    l.add (std::make_unique<AudioParameterFloat> (ParameterID { "spread", 1 }, "Voice Spread", NormalisableRange<float> (0.1f, 6.f, 0.01f, 0.5f),
                                                  sc || k == Kind::ricochet ? 0.3f : k == Kind::swarm ? 0.5f : 0.8f, metres));
    l.add (std::make_unique<AudioParameterFloat> (ParameterID { "rolloff", 1 }, "Rolloff", NormalisableRange<float> (1.f, 48.f, 0.1f, 0.6f), 24.f, dB));
    l.add (std::make_unique<AudioParameterFloat> (ParameterID { "gain", 1 }, "Gain", NormalisableRange<float> (-60.f, 12.f, 0.1f), 0.f, dB));
    // 1 = cancel the Room's distance law for these voices (the image moves, the level stays)
    l.add (std::make_unique<AudioParameterFloat> (ParameterID { "keep", 1 }, "Keep Level", NormalisableRange<float> (0.f, 1.f, 0.01f),
                                                  k == Kind::ring || k == Kind::spectral ? 1.f : k == Kind::swarm ? 0.5f : 0.f));
    return l;
}

const char* EmitterProcessor::kindName (Kind k)
{
    switch (k)
    {
        case Kind::scatter:  return "Scatter";
        case Kind::ring:     return "Ring";
        case Kind::drift:    return "Drift";
        case Kind::ricochet: return "Ricochet";
        case Kind::swarm:    return "Swarm";
        case Kind::spectral: return "Spectral";
    }
    return "";
}

EmitterProcessor::EmitterProcessor (Kind k)
    : AudioProcessor (BusesProperties().withInput ("Input", juce::AudioChannelSet::stereo(), true)
                                       .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "CHORO_FX", createParams (k)), kind (k)
{
    for (auto& s : voiceSlots) s.store (-1);
    syncVoices();
    startTimerHz (10);
}

EmitterProcessor::~EmitterProcessor()
{
    stopTimer();
    auto& reg = Registry::get();
    const int n = nVoices.exchange (0);
    for (int v = 0; v < n; ++v) reg.release (voiceSlots[v].exchange (-1));
}

bool EmitterProcessor::isBusesLayoutSupported (const BusesLayout& l) const
{
    return l.getMainOutputChannelSet() == juce::AudioChannelSet::stereo()
        && (l.getMainInputChannelSet() == juce::AudioChannelSet::stereo() || l.getMainInputChannelSet() == juce::AudioChannelSet::mono());
}

void EmitterProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    fs = sampleRate;
    maxBlock = juce::jmax (64, samplesPerBlock);
    mono.assign ((size_t) maxBlock, 0.0f);
    vbuf.assign ((size_t) maxBlock, 0.0f);
    fbSum.assign ((size_t) maxBlock, 0.0f);
    hist.assign ((size_t) pow2AtLeast ((int) (9.0 * fs) + maxBlock), 0.0f);
    histW = 0;
    ringHist.assign ((size_t) pow2AtLeast ((int) (0.05 * fs) + maxBlock), 0.0f);
    ringW = 0;
    for (auto& g : grains) g = {};
    lastDiffuse = -1;
    for (auto& e : echoes) e = {};
    for (auto& b : balls) b = {};
    envFast = envSlow = 0; refractory = 0;
    boidsInit = false;
    if (kind == Kind::spectral)
    {
        fft = std::make_unique<juce::dsp::FFT> (kFftOrder);
        win.resize ((size_t) kFft);
        for (int i = 0; i < kFft; ++i) win[(size_t) i] = std::sqrt (0.5f - 0.5f * std::cos (juce::MathConstants<float>::twoPi * (float) i / (float) kFft));
        inRing.assign ((size_t) kFft, 0.0f);
        frame.assign ((size_t) kFft * 2, 0.0f);
        spec.assign ((size_t) kFft * 2, 0.0f);
        for (auto& b : bandOut) b.assign ((size_t) kFft, 0.0f);
        for (auto& b : bandBlock) b.assign ((size_t) maxBlock, 0.0f);
        inPos = hopCount = outPos = 0;
        setLatencySamples (kFft - 1);   // a frame's first sample comes out kFft - 1 samples after it went in
    }
}

void EmitterProcessor::updateTrackProperties (const TrackProperties& tp)
{
    if (tp.name) trackName = *tp.name;
    if (tp.colourARGB) { trackColour = *tp.colourARGB | 0xff000000u; hasTrackColour = true; }
}

void EmitterProcessor::syncVoices()
{
    // one bus slot per voice; the count follows the Voices parameter (message thread)
    auto& reg = Registry::get();
    const int want = juce::jlimit (1, kMaxVoices, (int) p ("voices"));
    while (nVoices.load() < want)
    {
        const int s = reg.acquire (this, &emitterSetParam, &emitterGesture);
        if (s < 0) break;
        reg.slots[s].kind.store (1);
        reg.slots[s].level.store (0);
        const int v = nVoices.load();
        voiceSlots[v].store (s);
        nVoices.store (v + 1);
    }
    while (nVoices.load() > want)
    {
        const int v = nVoices.load() - 1;
        nVoices.store (v);
        reg.release (voiceSlots[v].exchange (-1));
    }
    // voices carry the track's name, so the Live mixer link (fader / mute / solo) applies to all of them
    const juce::String nm = trackName.isNotEmpty() ? trackName : getName();
    Registry::Lock lk (reg);
    for (int v = 0; v < nVoices.load(); ++v)
        if (const int s = voiceSlots[v].load(); s >= 0)
        {
            if (reg.slots[s].getName() != nm) reg.slots[s].setName (nm);
            if (hasTrackColour) reg.slots[s].colour.store (trackColour);
        }
}

void EmitterProcessor::timerCallback() { syncVoices(); }

void EmitterProcessor::writeVoice (int v, const float* data, int n, float x, float y, float z, float spread)
{
    const int s = voiceSlots[v].load();
    if (s < 0) return;
    auto& S = Registry::get().slots[s];
    S.x.store (x); S.y.store (y); S.z.store (juce::jmax (0.0f, z));
    S.spread.store (spread);
    S.rolloff.store (p ("rolloff"));
    // Keep Level: undo the Room's distance law (published on the bus) for this voice's position
    auto& reg = Registry::get();
    const float ez = z - reg.layout.earZ, dist = std::sqrt (x * x + y * y + ez * ez);
    const float lawDb = reg.dlaw.load() > 0.001f ? RoomEngine::distanceGainDb (dist, reg.dlaw.load(), reg.dref.load(), reg.dcurve.load()) : 0.0f;
    const float compDb = juce::jlimit (-24.0f, 24.0f, -lawDb * p ("keep"));
    S.gain.store (juce::Decibels::decibelsToGain (p ("gain") + compDb, -90.0f));
    const int64_t w = S.writePos.load (std::memory_order_relaxed);
    for (int t = 0; t < n; ++t) S.ring[(w + t) & (SourceSlot::kRing - 1)] = data[t];
    S.writePos.store (w + n, std::memory_order_release);
}

void EmitterProcessor::renderScatter (const float* in, int n)
{
    const int mask = (int) hist.size() - 1;
    const float fb = p ("feedback");
    // history = input + the grains of the last block (feedback makes the cloud regenerate)
    for (int t = 0; t < n; ++t)
    {
        const float v = in[t] + fb * fbSum[(size_t) t];
        hist[(size_t) ((histW + t) & mask)] = std::tanh (v);   // soft limit keeps high feedback bounded
    }
    std::fill (fbSum.begin(), fbSum.begin() + n, 0.0f);

    const float density = p ("density"), sizeMs = p ("size"), timeS = p ("time"), pitch = p ("pitch");
    const float radius = p ("radius"), speed = p ("speed"), height = p ("height"), spread = p ("spread");
    const float ox = p ("x"), oy = p ("y"), oz = p ("z");
    const int nv = nVoices.load();
    // keep the cloud's loudness steady whatever the density / grain size (overlapping grains add in power)
    const float norm = 1.6f / std::sqrt (juce::jmax (1.0f, density * sizeMs * 0.001f));

    grainsDue += density * n / fs;
    while (grainsDue >= 1.0)
    {
        grainsDue -= 1.0;
        int v = 0;
        while (v < nv && grains[v].on) ++v;
        if (v >= nv) continue;   // every voice busy: this grain is dropped
        auto& g = grains[v];
        g.len = juce::jmax (32, (int) (sizeMs * 0.001f * fs * (0.75f + 0.5f * rng.nextFloat())));
        g.rate = std::pow (2.0, pitch * (2.0 * rng.nextDouble() - 1.0) / 12.0);
        const double maxBack = juce::jmin ((double) mask - 2.0 * maxBlock, timeS * fs + g.len * g.rate + n);
        const double back = g.len * g.rate + n + rng.nextDouble() * juce::jmax (0.0, maxBack - g.len * g.rate - n);
        g.read = (double) (histW + n) - back;
        g.born = (float) ((back - g.len * g.rate) / fs);
        g.age = 0;
        g.amp = norm * (0.5f + 0.5f * rng.nextFloat());
        const float az = juce::MathConstants<float>::twoPi * rng.nextFloat();
        const float el = (2.0f * rng.nextFloat() - 1.0f) * height * juce::MathConstants<float>::halfPi;
        g.dx = std::sin (az) * std::cos (el); g.dy = std::cos (az) * std::cos (el); g.dz = std::sin (el);
        g.r0 = radius * std::sqrt (rng.nextFloat());
        g.on = true;
    }

    for (int v = 0; v < nv; ++v)
    {
        auto& g = grains[v];
        float* out = vbuf.data();
        for (int t = 0; t < n; ++t)
        {
            if (! g.on) { out[t] = 0.0f; continue; }
            const float w = 0.5f - 0.5f * std::cos (juce::MathConstants<float>::twoPi * (float) g.age / (float) g.len);
            const double pos = g.read + g.age * g.rate;
            const int64_t i0 = (int64_t) std::floor (pos);
            const float fr = (float) (pos - (double) i0);
            const float a = hist[(size_t) (i0 & mask)], b = hist[(size_t) ((i0 + 1) & mask)];
            out[t] = (a + (b - a) * fr) * w * g.amp;
            fbSum[(size_t) t] += out[t];
            if (++g.age >= g.len) g.on = false;
        }
        // the particle has been flying since its sound left the origin: later echoes come from farther away
        const float d = g.r0 + speed * (g.born + (float) g.age / (float) fs);
        writeVoice (v, out, n, ox + g.dx * d, oy + g.dy * d, oz + g.dz * d, spread);
    }
    histW += n;
}

void EmitterProcessor::renderRing (const float* in, int n)
{
    const int mask = (int) ringHist.size() - 1;
    for (int t = 0; t < n; ++t) ringHist[(size_t) ((ringW + t) & mask)] = in[t];
    const int nv = nVoices.load();
    const float diffuse = p ("diffuse");
    if (std::abs (diffuse - lastDiffuse) > 1e-4f)
    {
        // fixed per-voice decorrelation: a short delay and two allpasses, scaled by Diffusion
        juce::Random r (4242);
        for (int v = 0; v < kMaxVoices; ++v)
        {
            auto& d = deco[v];
            d.delay = v == 0 ? 0.0f : diffuse * r.nextFloat() * 0.025f * (float) fs;
            d.a1 = diffuse * (r.nextFloat() * 1.4f - 0.7f);
            d.a2 = diffuse * (r.nextFloat() * 1.4f - 0.7f);
        }
        lastDiffuse = diffuse;
    }
    const float radius = p ("radius"), cx = p ("x"), cy = p ("y"), z = p ("z"), spread = p ("spread");
    const float g = 1.0f / std::sqrt ((float) juce::jmax (1, nv));   // equal power across the ring
    for (int v = 0; v < nv; ++v)
    {
        auto& d = deco[v];
        const int di = (int) d.delay;
        float* out = vbuf.data();
        for (int t = 0; t < n; ++t)
        {
            const float x = ringHist[(size_t) ((ringW + t - di) & mask)];
            const float y1 = d.a1 * (x - d.z1) + d.x1;   d.x1 = x;  d.z1 = y1;
            const float y2 = d.a2 * (y1 - d.z2) + d.x2;  d.x2 = y1; d.z2 = y2;
            out[t] = y2 * g;
        }
        const double a = juce::MathConstants<double>::twoPi * v / juce::jmax (1, nv) + spinPhase;
        writeVoice (v, out, n, cx + radius * (float) std::sin (a), cy + radius * (float) std::cos (a), z, spread);
    }
    spinPhase = std::fmod (spinPhase + juce::degreesToRadians ((double) p ("spin")) * n / fs, juce::MathConstants<double>::twoPi);
    ringW += n;
}

void EmitterProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals nd;
    if (auto* ph = getPlayHead())
        if (auto pos = ph->getPosition())
            if (auto b = pos->getBpm()) bpm = juce::jlimit (20.0, 400.0, *b);
    const int total = buffer.getNumSamples();
    const int nin = getTotalNumInputChannels();
    for (int off = 0; off < total; off += maxBlock)
    {
        const int n = juce::jmin (maxBlock, total - off);
        const float* L = buffer.getReadPointer (0) + off;
        const float* R = nin > 1 ? buffer.getReadPointer (1) + off : L;
        for (int t = 0; t < n; ++t) mono[(size_t) t] = 0.5f * (L[t] + R[t]);
        switch (kind)
        {
            case Kind::scatter:  renderScatter (mono.data(), n); break;
            case Kind::ring:     renderRing (mono.data(), n); break;
            case Kind::drift:    renderDrift (mono.data(), n); break;
            case Kind::ricochet: renderRicochet (mono.data(), n); break;
            case Kind::swarm:    renderSwarm (mono.data(), n); break;
            case Kind::spectral: renderSpectral (mono.data(), n); break;
        }
    }
    // heard through the Room only (also on a return track, which can't be routed to "Sends Only")
    buffer.clear();
}

void EmitterProcessor::getStateInformation (juce::MemoryBlock& dest)
{
    if (auto xml = apvts.copyState().createXml()) copyXmlToBinary (*xml, dest);
}

void EmitterProcessor::setStateInformation (const void* data, int size)
{
    if (auto xml = getXmlFromBinary (data, size))
        if (auto vt = juce::ValueTree::fromXml (*xml); vt.isValid()) apvts.replaceState (vt);
}

// =================================================================== editor
namespace
{
class EmitterMap : public juce::Component, private juce::Timer
{
public:
    explicit EmitterMap (EmitterProcessor& p) : proc (p) { startTimerHz (30); }

    void paint (juce::Graphics& g) override
    {
        lay = Registry::get().getLayout();
        computeTransform();
        auto& reg = Registry::get();
        g.fillAll (bg);
        const juce::Rectangle<float> room (toScreen (lay->xMin, lay->yMax), toScreen (lay->xMax, lay->yMin));
        g.setColour (faint);
        for (float x = std::ceil (lay->xMin); x <= lay->xMax; x += 1.0f) g.drawVerticalLine ((int) toScreen (x, 0).x, room.getY(), room.getBottom());
        for (float y = std::ceil (lay->yMin); y <= lay->yMax; y += 1.0f) g.drawHorizontalLine ((int) toScreen (0, y).y, room.getX(), room.getRight());
        g.setColour (dim);
        g.drawRect (room, 1.0f);
        g.setFont (font (10.0f, true, 0.6f));
        g.drawText ("STAGE", room.withHeight (22), juce::Justification::centred);
        for (size_t i = 0; i < lay->speakers.size(); ++i)
        {
            const auto& s = lay->speakers[i];
            const auto p = toScreen (s.x, s.y);
            const float lv = i < 64 ? levelNorm (reg.speakerLevel[i].load()) : 0.0f;
            const juce::Rectangle<float> cab (p.x - 7, p.y - 9, 14, 18);
            if (lv > 0.5f) { g.setColour (accent.withAlpha (juce::jmap (lv, 0.5f, 1.0f, 0.3f, 1.0f))); g.fillRect (cab); }
            g.setColour (fg.withAlpha (0.8f));
            g.drawRect (cab, 1.0f);
            g.setFont (font (9.0f, true, 0.05f));
            g.drawText (juce::String (s.ch).paddedLeft ('0', 2), juce::Rectangle<float> (p.x - 14, p.y + 10, 28, 12), juce::Justification::centred);
        }
        // the listener
        const auto lp = toScreen (reg.lx.load(), reg.ly.load());
        g.setColour (accent);
        g.drawEllipse (lp.x - 8, lp.y - 8, 16, 16, 1.4f);
        // other sources (dim) and every voice of every effect; this effect's voices in red
        std::vector<int> mine;
        for (int v = 0; v < proc.voiceCount(); ++v) mine.push_back (proc.voiceSlot (v));
        for (int i = 0; i < Registry::kMaxSources; ++i)
        {
            auto& s = reg.slots[i];
            if (s.active.load() == 0) continue;
            const auto p = toScreen (s.x.load(), s.y.load());
            const float lv = levelNorm (s.level.load());
            const bool isMine = std::find (mine.begin(), mine.end(), i) != mine.end();
            if (s.kind.load() == 1)
            {
                if (lv < 0.05f && ! (isMine && (proc.getKind() == EmitterProcessor::Kind::ring || proc.getKind() == EmitterProcessor::Kind::swarm
                                                 || proc.getKind() == EmitterProcessor::Kind::spectral))) continue;
                const float r = 1.5f + 4.0f * lv;
                g.setColour ((isMine ? accent : dim).withAlpha (isMine ? 0.4f + 0.6f * lv : 0.5f));
                g.fillEllipse (p.x - r, p.y - r, 2 * r, 2 * r);
            }
            else
            {
                g.setColour (dim);
                g.drawEllipse (p.x - 5, p.y - 5, 10, 10, 1.0f);
            }
        }
        // origin / centre and the radius
        const auto o = toScreen (proc.apvts.getRawParameterValue ("x")->load(), proc.apvts.getRawParameterValue ("y")->load());
        auto* radP = proc.apvts.getRawParameterValue ("radius");
        const float rad = radP != nullptr ? radP->load() * sc : 0.0f;
        g.setColour (accent);
        g.drawLine (o.x - 10, o.y, o.x + 10, o.y, 1.2f);
        g.drawLine (o.x, o.y - 10, o.x, o.y + 10, 1.2f);
        g.setColour (accent.withAlpha (0.6f));
        for (int k = 0; k < 96; k += 2)
        {
            const float a0 = juce::MathConstants<float>::twoPi * k / 96.0f, a1 = juce::MathConstants<float>::twoPi * (k + 1) / 96.0f;
            g.drawLine (o.x + rad * std::sin (a0), o.y - rad * std::cos (a0), o.x + rad * std::sin (a1), o.y - rad * std::cos (a1), 1.0f);
        }
        g.setColour (dim);
        g.setFont (font (9.5f, true, 0.12f));
        g.drawText (radP == nullptr ? (proc.getKind() == EmitterProcessor::Kind::swarm ? "DRAG: LEADER" : "DRAG: ORIGIN") : proc.getKind() == EmitterProcessor::Kind::scatter ? "DRAG: ORIGIN  -  SCROLL: START RADIUS" : "DRAG: CENTRE  -  SCROLL: RADIUS",
                    getLocalBounds().removeFromBottom (20), juce::Justification::centred);
        if (! reg.hasRoom())
        {
            g.setColour (accent);
            g.drawText ("NO ROOM YET - ADD CHOROCHRONOS ROOM TO THE MASTER TRACK", getLocalBounds().removeFromTop (20), juce::Justification::centred);
        }
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        for (auto id : { "x", "y" }) if (auto* prm = proc.apvts.getParameter (id)) prm->beginChangeGesture();
        mouseDrag (e);
    }
    void mouseDrag (const juce::MouseEvent& e) override
    {
        const auto w = toWorld (e.position);
        set ("x", w.x); set ("y", w.y);
    }
    void mouseUp (const juce::MouseEvent&) override
    {
        for (auto id : { "x", "y" }) if (auto* prm = proc.apvts.getParameter (id)) prm->endChangeGesture();
    }
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails& d) override
    {
        if (auto* r = proc.apvts.getRawParameterValue ("radius")) set ("radius", r->load() + d.deltaY * 2.0f);
    }

private:
    void timerCallback() override { repaint(); }
    void set (const char* id, float v)
    {
        if (auto* r = dynamic_cast<juce::RangedAudioParameter*> (proc.apvts.getParameter (id)))
            r->setValueNotifyingHost (r->convertTo0to1 (r->getNormalisableRange().snapToLegalValue (v)));
    }
    void computeTransform()
    {
        auto b = getLocalBounds().toFloat().reduced (24, 26);
        const float w = lay->xMax - lay->xMin, h = lay->yMax - lay->yMin;
        sc = juce::jmin (b.getWidth() / w, b.getHeight() / h);
        ox = b.getX() + (b.getWidth() - sc * w) * 0.5f;
        oy = b.getY() + (b.getHeight() - sc * h) * 0.5f;
    }
    juce::Point<float> toScreen (float x, float y) const { return { ox + (x - lay->xMin) * sc, oy + (lay->yMax - y) * sc }; }
    juce::Point<float> toWorld (juce::Point<float> p) const { return { lay->xMin + (p.x - ox) / sc, lay->yMax - (p.y - oy) / sc }; }

    EmitterProcessor& proc;
    std::shared_ptr<const Layout> lay;
    float sc = 1, ox = 0, oy = 0;
};

class EmitterEditor : public juce::AudioProcessorEditor
{
public:
    explicit EmitterEditor (EmitterProcessor& p) : AudioProcessorEditor (p), proc (p), map (p)
    {
        setLookAndFeel (&look);
        addAndMakeVisible (map);
        using K = EmitterProcessor::Kind;
        const auto out4 = std::pair<juce::String, std::vector<std::pair<juce::String, juce::String>>> { "OUTPUT", { { "spread", "SPREAD" }, { "rolloff", "ROLLOFF" }, { "gain", "GAIN" }, { "keep", "KEEP LEVEL" } } };
        if (p.getKind() == K::drift)
            groups = { { "ECHOES", { { "time", "TIME" }, { "sync", "SYNC" }, { "voices", "REPEATS" }, { "decay", "DECAY" } } },
                       { "MOTION", { { "speed", "OUTWARD" }, { "direction", "DIRECTION" }, { "spiral", "SPIRAL" } } },
                       { "STRETCH", { { "stretch", "STRETCH" }, { "tape", "TAPE" }, { "darken", "DARKEN" }, { "widen", "WIDEN" } } },
                       { "ORIGIN", { { "x", "X" }, { "y", "Y" }, { "z", "HEIGHT" } } }, out4 };
        else if (p.getKind() == K::ricochet)
            groups = { { "LAUNCH", { { "sens", "SENSITIVITY" }, { "voices", "BALLS" }, { "speed", "SPEED" }, { "direction", "DIRECTION" }, { "jitter", "JITTER" } } },
                       { "BOUNCE", { { "bounce", "FIRST" }, { "restitution", "RESTITUTION" }, { "hitlen", "HIT LENGTH" } } },
                       { "ORIGIN", { { "x", "X" }, { "y", "Y" }, { "z", "HEIGHT" } } }, out4 };
        else if (p.getKind() == K::swarm)
            groups = { { "FLOCK", { { "voices", "BIRDS" }, { "speed", "SPEED" }, { "cohesion", "COHESION" }, { "separation", "SEPARATION" }, { "alignment", "ALIGNMENT" }, { "wander", "WANDER" } } },
                       { "LEADER", { { "leader", "PULL" }, { "x", "X" }, { "y", "Y" }, { "z", "HEIGHT" }, { "height", "VERTICAL" } } },
                       { "SOUND", { { "delays", "DELAYS" } } }, out4 };
        else if (p.getKind() == K::spectral)
            groups = { { "BANDS", { { "voices", "BANDS" }, { "lo", "LOW EDGE" }, { "hi", "HIGH EDGE" } } },
                       { "PLACEMENT", { { "layout", "LAYOUT" }, { "radius", "RADIUS" }, { "rotate", "ROTATE" }, { "angle", "ANGLE" }, { "lift", "LIFT HIGHS" } } },
                       { "CENTRE", { { "x", "X" }, { "y", "Y" }, { "z", "HEIGHT" } } }, out4 };
        else if (p.getKind() == K::scatter)
            groups = { { "GRAINS", { { "density", "DENSITY" }, { "size", "SIZE" }, { "pitch", "PITCH" }, { "voices", "VOICES" } } },
                       { "TIME", { { "time", "SCATTER" }, { "feedback", "FEEDBACK" } } },
                       { "FLIGHT", { { "radius", "START R" }, { "speed", "SPEED" }, { "height", "VERTICAL" } } },
                       { "ORIGIN", { { "x", "X" }, { "y", "Y" }, { "z", "HEIGHT" } } },
                       { "OUTPUT", { { "spread", "SPREAD" }, { "rolloff", "ROLLOFF" }, { "gain", "GAIN" }, { "keep", "KEEP LEVEL" } } } };
        else
            groups = { { "RING", { { "radius", "RADIUS" }, { "spin", "SPIN" }, { "z", "HEIGHT" }, { "voices", "VOICES" }, { "diffuse", "DIFFUSION" } } },
                       { "CENTRE", { { "x", "X" }, { "y", "Y" } } },
                       { "OUTPUT", { { "spread", "SPREAD" }, { "rolloff", "ROLLOFF" }, { "gain", "GAIN" }, { "keep", "KEEP LEVEL" } } } };
        for (auto& gr : groups)
            for (auto& [id, label] : gr.second)
            {
                Row r;
                r.id = id;
                r.label = std::make_unique<juce::Label> (id, label);
                r.slider = std::make_unique<juce::Slider> (juce::Slider::LinearHorizontal, juce::Slider::TextBoxRight);
                r.slider->setTextBoxStyle (juce::Slider::TextBoxRight, false, 78, 20);
                r.slider->setMouseDragSensitivity (300);
                r.att = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (proc.apvts, id, *r.slider);
                if (auto* prm = dynamic_cast<juce::RangedAudioParameter*> (proc.apvts.getParameter (id)))
                {
                    const auto unit = prm->getLabel();
                    r.slider->textFromValueFunction = [prm, unit] (double v)
                    {
                        auto t = prm->getText (prm->convertTo0to1 ((float) v), 12);
                        if (t.startsWith ("-") && t.substring (1).removeCharacters ("0.").isEmpty()) t = t.substring (1);   // no "-0.00"
                        return unit.isEmpty() ? t : t + " " + unit;
                    };
                    r.slider->updateText();
                }
                addAndMakeVisible (*r.label);
                addAndMakeVisible (*r.slider);
                rows.push_back (std::move (r));
            }
        info.setFont (font (10.0f, true, 0.12f));
        info.setColour (juce::Label::textColourId, dim);
        info.setJustificationType (juce::Justification::topLeft);
        static const std::map<K, const char*> help {
            { K::scatter,  "GRAINS OF THIS TRACK FLY OUT AS PARTICLES INTO THE ROOM. USE IT ON A RETURN TRACK AS A SEND EFFECT, OR ON A TRACK." },
            { K::ring,     "THIS TRACK ON A RING OF VOICES AROUND THE AUDIENCE. RADIUS 0 = ONE POINT; WIDER = TOWARDS THE PERIPHERY." },
            { K::drift,    "EACH REPEAT IS FURTHER OUT. STRETCH > 1 SMEARS EVERY REPEAT MORE; STRETCH 1 = A CLEAN SPATIAL DELAY. TAPE: PITCH FALLS TOO." },
            { K::ricochet, "ATTACKS LAUNCH BALLS THAT BOUNCE OFF THE WALLS. EVERY FLOOR BOUNCE REPLAYS THE ATTACK FROM WHERE THE BALL IS." },
            { K::swarm,    "A FLOCK OF SLIGHTLY DELAYED COPIES FLYING AROUND THE LEADER (DRAG IT ON THE MAP)." },
            { K::spectral, "THE SOUND SPLIT INTO FREQUENCY BANDS, EACH BAND ELSEWHERE: A RING (LOW -> HIGH CLOCKWISE) OR A LINE (LOW -> HIGH)." } };
        info.setText (help.at (p.getKind()), juce::dontSendNotification);
        addAndMakeVisible (info);
        setResizable (true, true);
        // tall enough for every row of this effect plus its help text
        int need = 74 + 60 + 20;
        for (auto& gr : groups) need += 24 + 8 + 26 * (int) gr.second.size();
        setResizeLimits (820, juce::jmax (600, need), 1800, 1400);
        setSize (1000, juce::jmax (720, need));
    }
    ~EmitterEditor() override { setLookAndFeel (nullptr); }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (bg);
        g.setColour (fg);
        g.setFont (font (20.0f, false, 0.32f));
        g.drawText ("CHOROCHRONOS", 24, 12, 300, 30, juce::Justification::centredLeft);
        g.setColour (dim);
        g.setFont (font (11.0f, true, 0.3f));
        g.drawText (juce::String (EmitterProcessor::kindName (proc.getKind())).toUpperCase(), 330, 14, 200, 26, juce::Justification::centredLeft);
        g.drawHorizontalLine (58, 24.0f, (float) getWidth() - 24.0f);
        g.drawVerticalLine (panelX - 16, 70.0f, (float) getHeight() - 20);
        for (auto& s : sections)
        {
            g.setFont (font (10.0f, true, 0.35f));
            const int tw = juce::GlyphArrangement::getStringWidthInt (g.getCurrentFont(), s.first) + 10;
            g.drawText (s.first, s.second.withWidth (tw), juce::Justification::centredLeft);
            g.drawHorizontalLine (s.second.getCentreY(), (float) (s.second.getX() + tw), (float) s.second.getRight());
        }
    }

    void resized() override
    {
        constexpr int panelW = 380, rowH = 26;
        panelX = getWidth() - panelW - 20;
        map.setBounds (0, 60, panelX - 24, getHeight() - 60);
        auto side = juce::Rectangle<int> (panelX, 74, panelW, getHeight() - 90);
        sections.clear();
        for (auto& gr : groups)
        {
            sections.push_back ({ gr.first, side.removeFromTop (22) });
            side.removeFromTop (2);
            for (auto& [id, label] : gr.second)
                for (auto& r : rows)
                    if (r.id == id)
                    {
                        auto row = side.removeFromTop (rowH);
                        r.label->setBounds (row.removeFromLeft (98));
                        r.slider->setBounds (row);
                    }
            side.removeFromTop (8);
        }
        info.setBounds (side.removeFromTop (60));
    }

private:
    struct Row { juce::String id; std::unique_ptr<juce::Label> label; std::unique_ptr<juce::Slider> slider; std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> att; };
    EmitterProcessor& proc;
    theme::Look look;
    EmitterMap map;
    std::vector<std::pair<juce::String, std::vector<std::pair<juce::String, juce::String>>>> groups;
    std::vector<Row> rows;
    std::vector<std::pair<juce::String, juce::Rectangle<int>>> sections;
    juce::Label info;
    int panelX = 600;
};
} // namespace

juce::AudioProcessorEditor* EmitterProcessor::createEditor() { return new EmitterEditor (*this); }

#if defined (CHORO_ROLE) && CHORO_ROLE >= 2
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new EmitterProcessor ((EmitterProcessor::Kind) (CHORO_ROLE - 2));   // 2 Scatter, 3 Ring, 4 Drift, 5 Ricochet, 6 Swarm, 7 Spectral
}
#endif
