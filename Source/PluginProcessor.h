#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_osc/juce_osc.h>
#include "EditorServer.h"
#include "HeadphoneEq.h"
#include "MotionScript.h"
#include "PhoneServer.h"
#include "Hrtf.h"
#include "Layout.h"
#include "Registry.h"
#include "RoomEngine.h"

class ARSProcessor : public juce::AudioProcessor,
                     private juce::Timer,
                     private juce::OSCReceiver::Listener<juce::OSCReceiver::MessageLoopCallback>
{
public:
    enum Role { roleSource = 0, roleRoom = 1 };

    ARSProcessor();
    ~ARSProcessor() override;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout&) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const juce::String getName() const override { return JucePlugin_Name; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 2.0; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}
    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;
    void updateTrackProperties (const TrackProperties&) override;

   #ifndef CHORO_ROLE
    #define CHORO_ROLE -1
   #endif
    static constexpr bool roleIsFixed() { return CHORO_ROLE >= 0; }   // Chorochronos Source / Room; -1 = legacy ARS Spatial
    static inline bool presentAsFixedRole = false;                       // tests: draw like Source / Room (README screenshots)
    static bool roleMenuHidden() { return roleIsFixed() || presentAsFixedRole; }
    Role role() const { return CHORO_ROLE >= 0 ? (Role) CHORO_ROLE : (Role) (int) apvts.getRawParameterValue ("role")->load(); }
    int slotIndex() const { return slot.load(); }
    void syncRole();   // (un)register as Source or Room; also run by a timer
    bool isActiveRoom() const { return Registry::get().isRoom (const_cast<ARSProcessor*> (this)); }

    // room-only (message thread)
    bool loadLayoutFile (const juce::File&, juce::String& err);
    bool loadHrtfFile (const juce::File&, juce::String& err);       // .sofa or .arshrtf
    bool loadHeadphoneEqFile (const juce::File&, juce::String& err); // AutoEQ ParametricEQ.txt
    void clearHeadphoneEq();
    juce::String openLayoutEditor();           // starts the local editor server; returns its URL ("" on failure)
    juce::String applyLayoutJson (const juce::String& json);   // any thread: validate, save, load; "" or an error
    int layoutVersion() const { return layoutVer.load(); }
    juce::File layoutsDir() const;
    void recentreTracker();
    void walk (float fwd, float right, float dt);   // message thread
    void tickForTesting() { timerCallback(); }
    void oscForTesting (const juce::OSCMessage& m) { oscMessageReceived (m); }
    void takeOverRoom();
    juce::String phoneUrl() const
    {
        if (auto* fake = std::getenv ("CHORO_SCREENSHOT_URL")) return fake;   // README screenshots: don't publish a real address
        return phone.isRunning() ? phone.url() : juce::String();
    }
    juce::String phoneError() const { return phoneErr; }
    bool trackerReceiving() const { return juce::Time::getMillisecondCounterHiRes() - trkLast.load() < 2000.0; }

    // drawn path (Source role): points with normalised time 0..1, looped over 'pathlen' beats
    struct PathPt { float t, x, y; };
    using Path = std::vector<PathPt>;
    void setPath (Path pts);   // message thread
    std::shared_ptr<const Path> getPath() const { return std::atomic_load (&path); }
    double songBeat() const { return lastBeat.load(); }

    // live-coded motion (Source role)
    juce::Result setScript (const juce::String& code);   // compiles, stores, enables
    juce::String getScript() const { return scriptCode; }
    juce::String scriptError() const { return motion.lastError(); }
    bool scriptRunning() const { return motion.isReady() && apvts.getRawParameterValue ("script")->load() > 0.5f; }
    juce::String statusText() const;
    std::shared_ptr<const Layout> getLayout() const { return layout; }
    Recorder recorder, ambiRecorder;   // speaker feeds; AmbiX bus (when Ambisonics is on)
    bool startRecording();
    void stopRecording();
    juce::File renderDir() const;
    bool waitForModel (int ms);   // for offline tests

    juce::AudioProcessorValueTreeState apvts;

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createParams();
    void timerCallback() override;
    void oscMessageReceived (const juce::OSCMessage&) override;
    void requestModel();
    void reprepare();

    std::atomic<int> slot { -1 };
    juce::String trackName;
    uint32_t trackColour = 0xffff7a5a;
    bool hasTrackColour = false;

    std::shared_ptr<const Layout> layout;
    juce::String layoutJsonText;               // guarded by layoutTextLock
    juce::SpinLock layoutTextLock;
    std::atomic<int> layoutVer { 0 };
    EditorServer editorServer;
    std::shared_ptr<const HrirRaw> hrir;
    juce::String layoutPath, hrtfPath, hpEqPath, hpEqName;
    RoomEngine engine;
    double sr = 48000;
    int blockSize = 512;
    bool prepared = false;
    std::vector<float> mono;
    juce::AudioBuffer<float> dryBuf;

    // HRTF model building (background)
    juce::ThreadPool pool { juce::ThreadPoolOptions{}.withNumberOfThreads (1) };
    std::atomic<int> building { 0 };
    juce::String builtKey, modelName;
    std::atomic<bool> modelReady { false };

    // head tracker (OSC)
    juce::OSCReceiver osc;
    int oscPort = -1;
    std::atomic<float> trkYaw { 0 }, trkPitch { 0 }, trkRoll { 0 };
    float trkYawOffset = 0, trkPitchOffset = 0, trkRollOffset = 0;
    std::atomic<double> trkLast { 0 };
    int diagTick = 0;

    MotionScript motion;

    // phone head tracker (HTTPS page served by the Room)
    juce::String phoneStateJson();
    struct Guard { std::mutex m; ARSProcessor* p = nullptr; };
    std::shared_ptr<Guard> guard = std::make_shared<Guard>();
    PhoneServer phone;
    juce::String phoneErr;
    double phoneRetryAt = 0;
    juce::String scriptCode;
    double freeTime = 0, lastEvalTime = -1;
    MotionScript::Out lastMotion;
    std::shared_ptr<const Path> path = std::make_shared<const Path>();
    std::atomic<double> lastBeat { 0 };
    juce::String pathDecl() const;
    static bool pathAt (const Path&, double u, float& x, float& y);
    void handleSourceOsc (const juce::String& id, const juce::String& what, const juce::OSCMessage&);
    bool haveMotion = false;
};
