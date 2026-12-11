#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include <atomic>
#include <vector>
#include "Registry.h"

// Spatial effects that feed the Room through the shared bus, like Chorochronos Source, but as many
// moving voices instead of one point:
//   Scatter - granular delay / reverb: grains of the input are emitted as particles flying outward
//             from a point ("radioactive")
//   Ring    - the sound on a ring of decorrelated voices around the audience; the radius takes it
//             from a point at the centre out to the periphery
class EmitterProcessor : public juce::AudioProcessor, private juce::Timer
{
public:
    enum class Kind { scatter, ring };
    static constexpr int kMaxVoices = 32;

    explicit EmitterProcessor (Kind);
    ~EmitterProcessor() override;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout&) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const juce::String getName() const override { return kind == Kind::scatter ? "Chorochronos Scatter" : "Chorochronos Ring"; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return kind == Kind::scatter ? 8.0 : 0.1; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}
    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;
    void updateTrackProperties (const TrackProperties&) override;

    Kind getKind() const { return kind; }
    int voiceCount() const { return nVoices.load(); }
    int voiceSlot (int v) const { return voiceSlots[v].load(); }
    void tickForTesting() { timerCallback(); }

    juce::AudioProcessorValueTreeState apvts;

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createParams (Kind);
    void timerCallback() override;
    void syncVoices();
    float p (const char* id) const { return apvts.getRawParameterValue (id)->load(); }

    void renderScatter (const float* in, int n);
    void renderRing (const float* in, int n);
    void writeVoice (int v, const float* data, int n, float x, float y, float z, float spread);

    const Kind kind;
    std::atomic<int> voiceSlots[kMaxVoices];
    std::atomic<int> nVoices { 0 };
    juce::String trackName;
    uint32_t trackColour = 0;
    bool hasTrackColour = false;

    double fs = 48000;
    int maxBlock = 512;
    std::vector<float> mono, vbuf, fbSum;
    juce::Random rng;

    // Scatter: input history + one grain per voice
    std::vector<float> hist;
    int64_t histW = 0;
    double grainsDue = 0;
    struct Grain
    {
        bool on = false;
        double read = 0;          // position in 'hist' (samples, absolute)
        double rate = 1;
        int len = 0, age = 0;
        float amp = 0;
        float dx = 0, dy = 0, dz = 0, r0 = 0;   // flight direction and start radius
        float born = 0;                          // seconds since its sound left the origin (the echo delay)
    };
    Grain grains[kMaxVoices];

    // Ring: per-voice decorrelation (delay + two allpasses) and the spin phase
    std::vector<float> ringHist;
    int64_t ringW = 0;
    struct Deco { float delay = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0, x1 = 0, x2 = 0; };
    Deco deco[kMaxVoices];
    double spinPhase = 0;
    float lastDiffuse = -1;
};
