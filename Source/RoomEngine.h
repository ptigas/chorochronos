#pragma once
#include <juce_audio_formats/juce_audio_formats.h>
#include <atomic>
#include <memory>
#include <vector>
#include "HeadphoneEq.h"
#include "Hrtf.h"
#include "Layout.h"
#include "Registry.h"

struct RoomParams
{
    float lx = 0, ly = 0;              // listener position (m)
    float yawDeg = 0;                  // 0 = facing front, + = turned left
    float pitchDeg = 0, rollDeg = 0;   // from a head tracker (+ pitch = looking up, + roll = right ear down)
    float focus = 0;                   // 0 = natural hearing .. 1 = narrow "attention" beam
    float reflections = 0.5f;          // first-order wall/floor/ceiling reflections
    float room = 0.15f;                // diffuse late tail
    float levelDb = 0;
    float distLaw = 6.0f;              // dB of attenuation per doubling of distance from the audience centre
    float distRef = 2.0f;              // distance (m) at which a source plays at 0 dB
    float distCurve = 1.0f;            // 1 = power law; > 1 = fall-off accelerates with distance
    float rearShadow = 0.5f;           // extra high-frequency loss for sources behind the head (0..1)
    float air = 0.0f;                  // air absorption: high-frequency loss with distance (0..1)
    float doppler = 0.0f;              // 0 = no propagation delay, 1 = physical (pitch shift when moving)
    float speakerDirectivity = 1.0f;   // speakers radiate forward: off-axis seats hear them duller / quieter (0 = omni)
    bool headphoneEq = true;
    bool direct = false;               // headphones: render sources directly instead of through the speaker array
    int ambiOrder = 0;                 // Ambisonics (AmbiX: ACN / SN3D) bus order, 0 = off
    bool ambiMonitor = false;          // headphones: binaural decode of the Ambisonics bus
    int mode = 0;                      // 0 = headphones (HRTF), k = raw feeds of speaker pair (2k-1, 2k)
};

class Recorder
{
public:
    Recorder() { thread.startThread(); }
    ~Recorder() { stop(); thread.stopThread (2000); }
    // split == false: one N-channel WAV at 'target' (a .wav path)
    // split == true : N mono WAVs (spk01.wav ...) inside the folder 'target'
    bool start (const juce::File& target, double fs, int numChannels, bool split);
    void stop();
    bool isRecording() const { return recording.load(); }
    int channels() const { return numCh.load(); }
    double seconds() const { return fs > 0 ? (double) samples.load() / fs : 0.0; }
    juce::File file() const { return currentFile; }
    void write (const float* const* data, int numSamples);   // audio thread

private:
    juce::TimeSliceThread thread { "Chorochronos recorder" };
    std::vector<std::unique_ptr<juce::AudioFormatWriter::ThreadedWriter>> writers;
    juce::SpinLock lock;
    std::atomic<bool> recording { false };
    std::atomic<int64_t> samples { 0 };
    std::atomic<int> numCh { 0 };
    double fs = 0;
    juce::File currentFile;
};

class RoomEngine
{
public:
    static constexpr int kReflections = 6;

    void prepare (double sampleRate, int maxBlock, std::shared_ptr<const Layout>);
    void setModel (std::shared_ptr<const HrtfModel> m) { std::atomic_store (&pendingModel, std::move (m)); }
    void setHeadphoneEq (std::shared_ptr<HeadphoneEq> e) { std::atomic_store (&pendingEq, std::move (e)); }
    void process (float* outL, float* outR, int n, const RoomParams&, Recorder*, Recorder* ambiRecorder = nullptr);
    static constexpr int kMaxAmbiOrder = 7, kMaxAmbiCh = (kMaxAmbiOrder + 1) * (kMaxAmbiOrder + 1);
    static constexpr int kAmbiMonitorOrder = 5, kAmbiVirtual = 50;
    // real spherical harmonics up to 'order', ACN order, SN3D (AmbiX), no Condon-Shortley phase.
    // azimuth: counter-clockwise from the front, elevation: up (radians)
    static void sphericalHarmonics (int order, float azimuth, float elevation, float* out);
    // the AmbiX bus of the last block (tests)
    const float* ambiChannel (int acn) const { return acn < (int) ambi.size() ? ambi[(size_t) acn].data() : nullptr; }
    bool hasModel() const { return model != nullptr; }
    float cpuLoad() const { return load.load(); }
    // diagnostics (read from the message thread)
    std::atomic<float> statFeedRms { 0 }, statOutRms { 0 };
    std::atomic<int> statSources { 0 }, statResets { 0 };
    std::atomic<int64_t> statBlocks { 0 };
    void resetState();

private:
    struct Biquad
    {
        float b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
        void highpass (double fs, double f);
        inline float tick (float x)
        {
            const float y = b0 * x + z1;
            z1 = b1 * x - a1 * y + z2;
            z2 = b2 * x - a2 * y;
            return y;
        }
    };
    struct Spk
    {
        std::vector<float> dline;
        Biquad hp;
        int silentBlocks = 1 << 20;
    };
    struct VSrc
    {
        int spk = 0, kind = 0;    // kind 0 = direct, 1..6 = reflection
        int taps = HrtfModel::kTaps;
        float prevDL = -1, prevDR = 0, prevG = 0;
        float ir[2][HrtfModel::kTaps] {}, old[2][HrtfModel::kTaps] {};   // time-reversed
        HrtfModel::Tri tri { { -1, -1, -1 }, { 0, 0, 0 } };
        bool fading = false;
        std::vector<float> hist[2];
        float lpz[2] {}, prevDepth = -100.0f;
    };
    struct Src
    {
        uint32_t gen = 0;
        int64_t readPos = 0;
        std::vector<float> prevGain;
        bool fresh = true;
        std::vector<float> dline;   // direct monitoring: the source's own (gain-applied) signal
        int silentBlocks = 1 << 20;
        float prevMix = 1.0f;
        float airZ = 0.0f, prevAirA = -1.0f;   // air absorption one-pole
        std::vector<float> pdl;                 // propagation (Doppler) delay line
        float prevDop = 0.0f;
        float prevSH[64] {};
        bool shFresh = true;
    };

    void pullSource (int slot, float* dst, int n);
    void dbap (const SourceSlot& s, std::vector<float>& g, const RoomParams& p) const;
public:
    static float distanceGainDb (float d, float law, float ref, float curve);
private:
    float sourceGain (const SourceSlot& s, const RoomParams& p) const;
    void renderVSrc (VSrc&, float bx, float by, float bz, const std::vector<float>& dl, float delayOffset, const Speaker* aim,
                     const RoomParams&, int n, float* outL, float* outR, const float rot[9]);
public:
    // off-axis response of a loudspeaker: broadband gain and treble-cut depth for angle cos(theta)
    static void speakerOffAxis (float cosTheta, float amount, float& gain, float& trebleCut);
private:
    float centreDist (const SourceSlot& s) const;

    double fs = 48000;
    int maxBlock = 512;
    std::shared_ptr<const Layout> layout;
    std::shared_ptr<const HrtfModel> model, pendingModel;
    std::shared_ptr<HeadphoneEq> hpEq, pendingEq;
    std::vector<Spk> spk;
    std::vector<VSrc> vsrc;
    std::vector<VSrc> srcV;   // direct mode: (1 + kReflections) per source slot
    bool lastDirect = false;
    Src src[Registry::kMaxSources];
    std::vector<std::vector<float>> feed;
    std::vector<const float*> feedPtrs;
    std::vector<float> tmp, gains, fade, rd[2], vout;
    float shelfA = 0.3f;
    int dMask = 0;
    int64_t widx = 0;
    float limGain = 1.0f;
    std::atomic<float> load { 0 };

    // Ambisonics bus + binaural monitor decode (virtual loudspeakers on a sphere)
    std::vector<std::vector<float>> ambi;
    std::vector<const float*> ambiPtrs;
    int lastEncOrder = -1, decOrder = -1, lastMonitorMode = -1;
    std::vector<VSrc> ambiV;
    std::vector<std::vector<float>> ambiDl;
    std::vector<int> ambiSilent;
    float dec[kAmbiVirtual][(kAmbiMonitorOrder + 1) * (kAmbiMonitorOrder + 1)] {};
    float virtDir[kAmbiVirtual][3] {};   // layout axes: x right, y front, z up
    void buildDecoder (int order);

    std::vector<float> fdn[4];
    int fdnLen[4] {}, fdnPos[4] {};
    float fdnLp[4] {}, fdnFb[4] {};
};
