#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "BinaryData.h"
#include "Updater.h"
#include <map>
#include <mutex>

using APVTS = juce::AudioProcessorValueTreeState;

namespace
{
juce::StringArray modeNames()
{
    juce::StringArray m { "Headphones (HRTF)" };
    for (int k = 0; k < 8; ++k) m.add ("Speakers " + juce::String (2 * k + 1) + "-" + juce::String (2 * k + 2));
    return m;
}

// built models are shared between instances (and survive re-prepares)
std::mutex cacheMutex;
std::map<juce::String, std::weak_ptr<const HrtfModel>> modelCache;

std::shared_ptr<const HrirRaw> defaultHrir()
{
    static std::shared_ptr<const HrirRaw> h = []
    {
        auto r = std::make_shared<HrirRaw>();
        juce::String err;
        HrirRaw::fromArsh (BinaryData::sadie2_ku100_48k_arshrtf, (size_t) BinaryData::sadie2_ku100_48k_arshrtfSize, *r, err);
        r->name = "SADIE II KU100 (Neumann dummy head)";
        return std::shared_ptr<const HrirRaw> (r);
    }();
    return h;
}

// called by the Room / OSC (possibly from another Chorochronos binary) through the shared bus
void sourceSetParam (void* owner, const char* id, float v)
{
    auto* p = static_cast<ARSProcessor*> (owner);
    if (auto* r = dynamic_cast<juce::RangedAudioParameter*> (p->apvts.getParameter (id)))
        r->setValueNotifyingHost (r->convertTo0to1 (r->getNormalisableRange().snapToLegalValue (v)));
}

void sourceGestureFn (void* owner, const char* id, bool begin)
{
    auto* p = static_cast<ARSProcessor*> (owner);
    if (auto* prm = p->apvts.getParameter (id)) begin ? prm->beginChangeGesture() : prm->endChangeGesture();
}

float wrap180 (float a)
{
    while (a > 180) a -= 360;
    while (a < -180) a += 360;
    return a;
}
} // namespace

APVTS::ParameterLayout ARSProcessor::createParams()
{
    using namespace juce;
    APVTS::ParameterLayout l;
    l.add (std::make_unique<AudioParameterChoice> (ParameterID { "role", 1 }, "Role", StringArray { "Source", "Room (Master)" }, 0,
                                                   AudioParameterChoiceAttributes{}.withAutomatable (false)));
    auto metres = AudioParameterFloatAttributes{}.withLabel ("m");
    auto dB = AudioParameterFloatAttributes{}.withLabel ("dB");
    l.add (std::make_unique<AudioParameterFloat> (ParameterID { "x", 1 }, "Source X", NormalisableRange<float> (-12.f, 12.f, 0.01f), 0.f, metres));
    l.add (std::make_unique<AudioParameterFloat> (ParameterID { "y", 1 }, "Source Y", NormalisableRange<float> (-12.f, 12.f, 0.01f), 0.f, metres));
    l.add (std::make_unique<AudioParameterFloat> (ParameterID { "z", 1 }, "Source Height", NormalisableRange<float> (0.f, 8.f, 0.01f), 1.2f, metres));
    l.add (std::make_unique<AudioParameterFloat> (ParameterID { "spread", 1 }, "Source Spread", NormalisableRange<float> (0.1f, 10.f, 0.01f, 0.5f), 0.8f, metres));
    l.add (std::make_unique<AudioParameterFloat> (ParameterID { "rolloff", 1 }, "Source Rolloff", NormalisableRange<float> (1.f, 48.f, 0.1f, 0.6f), 24.f, dB));
    l.add (std::make_unique<AudioParameterFloat> (ParameterID { "gain", 1 }, "Source Gain", NormalisableRange<float> (-60.f, 12.f, 0.1f), 0.f, dB));
    l.add (std::make_unique<AudioParameterFloat> (ParameterID { "lx", 1 }, "Listener X", NormalisableRange<float> (-12.f, 12.f, 0.01f), 0.f, metres));
    l.add (std::make_unique<AudioParameterFloat> (ParameterID { "ly", 1 }, "Listener Y", NormalisableRange<float> (-12.f, 12.f, 0.01f), 0.f, metres));
    l.add (std::make_unique<AudioParameterFloat> (ParameterID { "yaw", 1 }, "Head Direction", NormalisableRange<float> (-180.f, 180.f, 0.1f), 0.f,
                                                  AudioParameterFloatAttributes{}.withLabel (juce::String::fromUTF8 ("\xc2\xb0"))));
    l.add (std::make_unique<AudioParameterFloat> (ParameterID { "focus", 1 }, "Focus", NormalisableRange<float> (0.f, 1.f, 0.01f), 0.f));
    l.add (std::make_unique<AudioParameterFloat> (ParameterID { "refl", 1 }, "Reflections", NormalisableRange<float> (0.f, 1.f, 0.01f), 0.5f));
    l.add (std::make_unique<AudioParameterFloat> (ParameterID { "room", 1 }, "Room", NormalisableRange<float> (0.f, 1.f, 0.01f), 0.12f));
    l.add (std::make_unique<AudioParameterFloat> (ParameterID { "rear", 1 }, "Front/Back Contrast", NormalisableRange<float> (0.f, 1.5f, 0.01f), 1.0f));
    l.add (std::make_unique<AudioParameterFloat> (ParameterID { "dlaw", 1 }, "Distance Law", NormalisableRange<float> (0.f, 30.f, 0.1f), 6.f,
                                                  AudioParameterFloatAttributes{}.withLabel ("dB/2x")));
    l.add (std::make_unique<AudioParameterFloat> (ParameterID { "dref", 1 }, "Near Distance", NormalisableRange<float> (0.5f, 10.f, 0.01f, 0.6f), 2.f, metres));
    l.add (std::make_unique<AudioParameterFloat> (ParameterID { "dcurve", 1 }, "Distance Curve", NormalisableRange<float> (1.f, 3.f, 0.01f), 1.f));
    l.add (std::make_unique<AudioParameterFloat> (ParameterID { "air", 1 }, "Air Absorption", NormalisableRange<float> (0.f, 1.f, 0.01f), 0.3f));
    l.add (std::make_unique<AudioParameterFloat> (ParameterID { "doppler", 1 }, "Doppler", NormalisableRange<float> (0.f, 1.f, 0.01f), 0.f));
    l.add (std::make_unique<AudioParameterFloat> (ParameterID { "spkdir", 1 }, "Speaker Directivity", NormalisableRange<float> (0.f, 1.f, 0.01f), 1.f));
    l.add (std::make_unique<AudioParameterFloat> (ParameterID { "level", 1 }, "Wet (spatial) Level", NormalisableRange<float> (-24.f, 12.f, 0.1f), 0.f, dB));
    l.add (std::make_unique<AudioParameterFloat> (ParameterID { "dry", 1 }, "Dry (normal tracks)", NormalisableRange<float> (-60.f, 6.f, 0.1f, 2.0f), 0.f, dB));
    l.add (std::make_unique<AudioParameterChoice> (ParameterID { "mode", 1 }, "Output", modeNames(), 0));
    l.add (std::make_unique<AudioParameterChoice> (ParameterID { "monitor", 1 }, "Monitor", StringArray { "Speakers", "Direct", "Ambisonics" }, 0));
    l.add (std::make_unique<AudioParameterChoice> (ParameterID { "ambiorder", 1 }, "Ambisonics Order",
                                                   StringArray { "Off", "1st (4 ch)", "2nd (9 ch)", "3rd (16 ch)", "4th (25 ch)", "5th (36 ch)", "6th (49 ch)", "7th (64 ch)" }, 0,
                                                   AudioParameterChoiceAttributes{}.withAutomatable (false)));
    l.add (std::make_unique<AudioParameterBool> (ParameterID { "dfe", 1 }, "Diffuse-field EQ", true, AudioParameterBoolAttributes{}.withAutomatable (false)));
    l.add (std::make_unique<AudioParameterBool> (ParameterID { "hpeq", 1 }, "Headphone EQ", true));
    l.add (std::make_unique<AudioParameterBool> (ParameterID { "track", 1 }, "Head Tracking", true, AudioParameterBoolAttributes{}.withAutomatable (false)));
    l.add (std::make_unique<AudioParameterBool> (ParameterID { "script", 1 }, "Script Motion", false));
    l.add (std::make_unique<AudioParameterBool> (ParameterID { "path", 1 }, "Path Motion", false));
    l.add (std::make_unique<AudioParameterFloat> (ParameterID { "pathlen", 1 }, "Path Length", NormalisableRange<float> (1.f, 256.f, 1.f, 0.5f), 16.f,
                                                  AudioParameterFloatAttributes{}.withLabel ("beats")));
    l.add (std::make_unique<AudioParameterBool> (ParameterID { "recsplit", 1 }, "Record Split Files", true, AudioParameterBoolAttributes{}.withAutomatable (false)));
    return l;
}

ARSProcessor::ARSProcessor()
    : AudioProcessor (BusesProperties().withInput ("Input", juce::AudioChannelSet::stereo(), true)
                                       .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "ARS", createParams())
{
    Updater::cleanupPrevious();
    hrir = defaultHrir();
    layout = std::make_shared<const Layout> (Layout::defaultLayout());
    scriptCode = MotionScript::defaultCode();
    osc.addListener (this);
    guard->p = this;
    syncRole();
    startTimerHz (10);
}

ARSProcessor::~ARSProcessor()
{
    stopTimer();
    { std::lock_guard<std::mutex> lk (guard->m); guard->p = nullptr; }
    phone.stop();
    editorServer.stop();
    osc.disconnect();
    pool.removeAllJobs (true, 20000);
    recorder.stop();
    ambiRecorder.stop();
    if (slot.load() >= 0) Registry::get().release (slot.exchange (-1));
    Registry::get().releaseRoom (this);
}

bool ARSProcessor::isBusesLayoutSupported (const BusesLayout& l) const
{
    return l.getMainOutputChannelSet() == juce::AudioChannelSet::stereo()
        && (l.getMainInputChannelSet() == juce::AudioChannelSet::stereo() || l.getMainInputChannelSet() == juce::AudioChannelSet::mono());
}

void ARSProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    sr = sampleRate;
    blockSize = juce::jmax (samplesPerBlock, 64);
    mono.assign ((size_t) blockSize, 0.0f);
    dryBuf.setSize (2, juce::jmax (blockSize, 4096));
    engine.prepare (sr, blockSize, layout);
    prepared = true;
    builtKey.clear();
    if (role() == roleRoom) requestModel();
}

void ARSProcessor::reprepare()
{
    suspendProcessing (true);
    engine.prepare (sr, blockSize, layout);
    suspendProcessing (false);
    builtKey.clear();
    if (role() == roleRoom) requestModel();
}

void ARSProcessor::requestModel()
{
    const bool dfe = apvts.getRawParameterValue ("dfe")->load() > 0.5f;
    const juce::String key = hrir->name + "|" + juce::String (hrir->size()) + "|" + juce::String (sr) + "|" + (dfe ? "dfe" : "raw");
    if (key == builtKey) return;
    builtKey = key;
    modelReady.store (false);
    {
        std::lock_guard<std::mutex> lk (cacheMutex);
        if (auto m = modelCache[key].lock())
        {
            engine.setModel (m);
            modelReady.store (true);
            return;
        }
    }
    auto raw = hrir;
    const double fs = sr;
    building.fetch_add (1);
    pool.addJob ([this, raw, fs, dfe, key]
    {
        auto m = HrtfModel::build (*raw, fs, dfe);
        {
            std::lock_guard<std::mutex> lk (cacheMutex);
            modelCache[key] = m;
        }
        engine.setModel (m);
        modelReady.store (true);
        building.fetch_sub (1);
    });
}

bool ARSProcessor::waitForModel (int ms)
{
    const auto end = juce::Time::getMillisecondCounter() + (juce::uint32) ms;
    while (! modelReady.load() && juce::Time::getMillisecondCounter() < end) juce::Thread::sleep (20);
    return modelReady.load();
}

void ARSProcessor::syncRole()
{
    auto& reg = Registry::get();
    if (role() == roleSource)
    {
        reg.releaseRoom (this);
        if (slot.load() < 0) slot.store (reg.acquire (this, &sourceSetParam, &sourceGestureFn));
    }
    else
    {
        if (slot.load() >= 0) reg.release (slot.exchange (-1));
        if (reg.claimRoom (this)) reg.setLayout (layout);
    }
}

void ARSProcessor::timerCallback()
{
    syncRole();
    const int s = slot.load();
    if (s >= 0)
    {
        auto& reg = Registry::get();
        Registry::Lock lk (reg);
        if (trackName.isNotEmpty() && reg.slots[s].getName() != trackName) reg.slots[s].setName (trackName);
        if (hasTrackColour) reg.slots[s].colour.store (trackColour);
    }
    const bool room = role() == roleRoom;
    if (room && prepared) requestModel();
    if (room && ! isActiveRoom() && (trackName.equalsIgnoreCase ("Main") || trackName.equalsIgnoreCase ("Master")))
        takeOverRoom();   // a Room on the Master always wins over one on a track

    // diagnostics: ~/Library/Logs/Chorochronos.log (every 2 s, Room only)
    if (room && ++diagTick % 20 == 0)
    {
        juce::String line;
        line << juce::Time::getCurrentTime().toString (false, true, true, true)
             << " activeRoom=" << (int) isActiveRoom() << " prepared=" << (int) prepared << " sr=" << sr << " block=" << blockSize
             << " model=" << (int) modelReady.load() << " engineModel=" << (int) engine.hasModel()
             << " sources=" << engine.statSources.load() << " blocks=" << (juce::int64) engine.statBlocks.load()
             << " feedRms=" << juce::String (engine.statFeedRms.load(), 6) << " outRms=" << juce::String (engine.statOutRms.load(), 6)
             << " resets=" << engine.statResets.load() << " mode=" << (int) apvts.getRawParameterValue ("mode")->load()
             << " lx=" << apvts.getRawParameterValue ("lx")->load() << " ly=" << apvts.getRawParameterValue ("ly")->load()
             << " suspended=" << (int) isSuspended() << "\n";
        juce::File::getSpecialLocation (juce::File::userHomeDirectory).getChildFile ("Library/Logs/Chorochronos.log").appendText (line);
    }

    // head tracker: listen on UDP 9000 while this is the Room and tracking is on
    const bool wantOsc = room;   // OSC: head tracking (/ypr), the Live mixer link (/choro/mix), source control (/choro/source/...)
    if (wantOsc && oscPort < 0) oscPort = osc.connect (9000) ? 9000 : 0;
    if (! wantOsc && oscPort >= 0) { osc.disconnect(); oscPort = -1; }

    // phone head tracker server (only on the active Room)
    const bool wantPhone = room && apvts.getRawParameterValue ("track")->load() > 0.5f && isActiveRoom();
    if (wantPhone && ! phone.isRunning() && juce::Time::getMillisecondCounterHiRes() > phoneRetryAt)
    {
        auto g = guard;
        PhoneServer::Callbacks cb;
        cb.onYpr = [g] (float y, float pch, float r)
        {
            std::lock_guard<std::mutex> lk (g->m);
            if (auto* self = g->p)
            {
                self->trkYaw.store (y); self->trkPitch.store (pch); self->trkRoll.store (r);
                self->trkLast.store (juce::Time::getMillisecondCounterHiRes());
            }
        };
        cb.state = [g]
        {
            std::lock_guard<std::mutex> lk (g->m);
            return g->p != nullptr ? g->p->phoneStateJson() : juce::String ("{}");
        };
        cb.page = [] { return juce::String::fromUTF8 (BinaryData::phone_html, BinaryData::phone_htmlSize); };
        cb.onMove = [g] (float fwd, float right, float dt)
        {
            juce::MessageManager::callAsync ([g, fwd, right, dt]
            {
                std::lock_guard<std::mutex> lk (g->m);
                if (auto* self = g->p) self->walk (fwd, right, juce::jlimit (0.0f, 0.2f, dt));
            });
        };
        phoneErr.clear();
        bool ok = false;
        for (int port : { 8443, 8444, 8445, 8446 })
            if ((ok = phone.start (port, cb, phoneErr))) break;
        if (! ok) phoneRetryAt = juce::Time::getMillisecondCounterHiRes() + 5000.0;
    }
    if (! wantPhone && phone.isRunning()) phone.stop();
}

void ARSProcessor::oscMessageReceived (const juce::OSCMessage& m)
{
    auto f = [&] (int i) { return i < m.size() && m[i].isFloat32() ? m[i].getFloat32() : (i < m.size() && m[i].isInt32() ? (float) m[i].getInt32() : 0.0f); };
    const auto a = m.getAddressPattern().toString();
    if (a == "/choro/mix" && m.size() >= 3 && m[0].isString())
    {
        // from the Chorochronos Live control-surface script: track name, fader dB, audible (mute/solo)
        const auto name = m[0].getString();
        const float db = f (1);
        const bool audible = f (2) > 0.5f;
        const float g = audible && db > -69.0f ? juce::Decibels::decibelsToGain (db) : 0.0f;
        auto& reg = Registry::get();
        const double now = juce::Time::getMillisecondCounterHiRes();
        reg.mixLinkTime.store (now);
        Registry::Lock lk (reg);
        for (auto& s : reg.slots)
            if (s.active.load() != 0 && s.getName() == name) { s.mix.store (g); s.mixTime.store (now); }
        return;
    }
    if (a.startsWith ("/choro/source/"))
    {
        const auto rest = a.fromFirstOccurrenceOf ("/choro/source/", false, false);
        handleSourceOsc (rest.upToLastOccurrenceOf ("/", false, false), rest.fromLastOccurrenceOf ("/", false, false), m);
        return;
    }
    if (a.endsWith ("/ypr") && m.size() >= 3) { trkYaw.store (f (0)); trkPitch.store (f (1)); trkRoll.store (f (2)); }
    else if (a.endsWith ("/yaw")) trkYaw.store (f (0));
    else if (a.endsWith ("/pitch")) trkPitch.store (f (0));
    else if (a.endsWith ("/roll")) trkRoll.store (f (0));
    else if ((a.endsWith ("/quaternion") || a.endsWith ("/quat")) && m.size() >= 4)
    {
        const float w = f (0), x = f (1), y = f (2), z = f (3);   // z-up, x-front, y-left convention
        trkYaw.store (juce::radiansToDegrees (std::atan2 (2 * (w * z + x * y), 1 - 2 * (y * y + z * z))));
        trkPitch.store (juce::radiansToDegrees (std::asin (juce::jlimit (-1.0f, 1.0f, 2 * (w * y - z * x)))));
        trkRoll.store (juce::radiansToDegrees (std::atan2 (2 * (w * x + y * z), 1 - 2 * (x * x + y * y))));
    }
    else return;
    trkLast.store (juce::Time::getMillisecondCounterHiRes());
}

bool ARSProcessor::pathAt (const Path& p, double u, float& x, float& y)
{
    if (p.size() < 2) return false;
    if (u <= p.front().t) { x = p.front().x; y = p.front().y; return true; }
    if (u >= p.back().t) { x = p.back().x; y = p.back().y; return true; }
    size_t lo = 0, hi = p.size() - 1;
    while (hi - lo > 1) { const size_t m = (lo + hi) / 2; if (p[m].t <= u) lo = m; else hi = m; }
    const float w = (float) ((u - p[lo].t) / juce::jmax (1e-9, (double) (p[hi].t - p[lo].t)));
    x = p[lo].x + (p[hi].x - p[lo].x) * w;
    y = p[lo].y + (p[hi].y - p[lo].y) * w;
    return true;
}

juce::String ARSProcessor::pathDecl() const
{
    auto p = getPath();
    if (p == nullptr || p->size() < 2) return "var PATH = null;";
    juce::String s;
    s << "var PATH = { beats: " << apvts.getRawParameterValue ("pathlen")->load() << ", p: [";
    for (size_t i = 0; i < p->size(); ++i) s << (i ? "," : "") << "[" << (*p)[i].t << "," << (*p)[i].x << "," << (*p)[i].y << "]";
    s << "] };";
    return s;
}

void ARSProcessor::setPath (Path pts)
{
    // normalise time to 0..1
    if (pts.size() >= 2)
    {
        const float t0 = pts.front().t, span = juce::jmax (1e-6f, pts.back().t - t0);
        for (auto& q : pts) q.t = (q.t - t0) / span;
    }
    std::atomic_store (&path, std::shared_ptr<const Path> (std::make_shared<Path> (std::move (pts))));
    if (motion.isReady()) motion.compile (scriptCode, *Registry::get().getLayout(), pathDecl());   // keep path() in scripts current
}

void ARSProcessor::handleSourceOsc (const juce::String& id, const juce::String& what, const juce::OSCMessage& m)
{
    // /choro/source/<track name or slot number>/<x|y|z|xy|xyz|polar|spread|gain|rolloff|path|script> args...
    auto f = [&] (int i) { return i < m.size() && m[i].isFloat32() ? m[i].getFloat32() : (i < m.size() && m[i].isInt32() ? (float) m[i].getInt32() : 0.0f); };
    auto& reg = Registry::get();
    juce::Array<int> hits;
    {
        Registry::Lock lk (reg);
        const int num = id.containsOnly ("0123456789") ? id.getIntValue() : 0;
        const auto want = id.replaceCharacter ('_', ' ');
        for (int i = 0; i < Registry::kMaxSources; ++i)
        {
            auto& s = reg.slots[i];
            if (s.active.load() == 0 || s.owner == nullptr) continue;
            const auto nm = s.getName();
            if (num > 0 ? i + 1 == num : (nm.equalsIgnoreCase (want) || nm.replaceCharacter ('_', ' ').equalsIgnoreCase (want))) hits.add (i);
        }
    }
    for (int i : hits)
    {
        auto set = [&reg, i] (const char* pid, float v) { reg.setSourceParam (i, pid, v); };
        if (what == "x" && m.size() >= 1) set ("x", f (0));
        else if (what == "y" && m.size() >= 1) set ("y", f (0));
        else if (what == "z" && m.size() >= 1) set ("z", f (0));
        else if (what == "xy" && m.size() >= 2) { set ("x", f (0)); set ("y", f (1)); }
        else if (what == "xyz" && m.size() >= 3) { set ("x", f (0)); set ("y", f (1)); set ("z", f (2)); }
        else if (what == "polar" && m.size() >= 2)   // azimuth (deg, 0 = front, clockwise), distance (m) [, height (m)]
        {
            const float a = juce::degreesToRadians (f (0)), d = f (1);
            set ("x", d * std::sin (a)); set ("y", d * std::cos (a));
            if (m.size() >= 3) set ("z", f (2));
        }
        else if (what == "spread" && m.size() >= 1) set ("spread", f (0));
        else if (what == "gain" && m.size() >= 1) set ("gain", f (0));
        else if (what == "rolloff" && m.size() >= 1) set ("rolloff", f (0));
        else if (what == "path" && m.size() >= 1) set ("path", f (0) > 0.5f ? 1.0f : 0.0f);
        else if (what == "script" && m.size() >= 1) set ("script", f (0) > 0.5f ? 1.0f : 0.0f);
    }
}

void ARSProcessor::takeOverRoom()
{
    Registry::get().forceRoom (this);
    Registry::get().setLayout (layout);
}

juce::Result ARSProcessor::setScript (const juce::String& code)
{
    scriptCode = code;
    auto r = motion.compile (code, *Registry::get().getLayout(), pathDecl());
    if (r.wasOk())
    {
        haveMotion = false;
        lastEvalTime = -1;
        if (auto* p = apvts.getParameter ("script")) p->setValueNotifyingHost (1.0f);
    }
    return r;
}

void ARSProcessor::walk (float fwd, float right, float dt)
{
    const float yaw = juce::degreesToRadians (Registry::get().lyaw.load());   // the direction you face (incl. tracker)
    const float v = 1.2f * dt;
    auto setP = [this] (const char* id, float val)
    {
        if (auto* prm = apvts.getParameter (id)) prm->setValueNotifyingHost (prm->convertTo0to1 (juce::jlimit (-12.0f, 12.0f, val)));
    };
    setP ("lx", apvts.getRawParameterValue ("lx")->load() + (-std::sin (yaw) * fwd + std::cos (yaw) * right) * v);
    setP ("ly", apvts.getRawParameterValue ("ly")->load() + (std::cos (yaw) * fwd + std::sin (yaw) * right) * v);
}

void ARSProcessor::recentreTracker()
{
    trkYawOffset = trkYaw.load();
    trkPitchOffset = trkPitch.load();
    trkRollOffset = trkRoll.load();
}

void ARSProcessor::updateTrackProperties (const TrackProperties& p)
{
    if (p.name) trackName = *p.name;
    if (p.colourARGB) { trackColour = *p.colourARGB | 0xff000000u; hasTrackColour = true; }
}

void ARSProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals nd;
    const int n = buffer.getNumSamples();
    const int nin = getTotalNumInputChannels();
    auto& reg = Registry::get();

    if (role() == roleSource)
    {
        const int s = slot.load();
        if (s >= 0)
        {
            auto& S = reg.slots[s];
            float x = apvts.getRawParameterValue ("x")->load(), y = apvts.getRawParameterValue ("y")->load();
            float spread = apvts.getRawParameterValue ("spread")->load(), rolloff = apvts.getRawParameterValue ("rolloff")->load();
            float gainDb = apvts.getRawParameterValue ("gain")->load();
            float z = apvts.getRawParameterValue ("z")->load();

            // song position (Live's transport; free-running when stopped)
            double t = freeTime, beat = freeTime * 2.0, bpm = 120.0;
            if (auto* ph = getPlayHead())
                if (auto pos = ph->getPosition())
                {
                    if (auto b = pos->getBpm()) bpm = *b;
                    beat = freeTime * bpm / 60.0;
                    if (pos->getIsPlaying())
                    {
                        if (auto ts = pos->getTimeInSeconds()) t = *ts;
                        if (auto pq = pos->getPpqPosition()) beat = *pq;
                    }
                }
            lastBeat.store (beat);

            // drawn path
            if (apvts.getRawParameterValue ("path")->load() > 0.5f)
                if (auto pth = std::atomic_load (&path); pth && pth->size() >= 2)
                {
                    const double len = juce::jmax (1.0f, apvts.getRawParameterValue ("pathlen")->load());
                    const double u = beat / len - std::floor (beat / len);
                    pathAt (*pth, u, x, y);
                }

            // live-coded motion: evaluated at most every ~5.8 ms, following Live's transport
            if (apvts.getRawParameterValue ("script")->load() > 0.5f && motion.isReady())
            {
                if (lastEvalTime < 0 || std::abs (t - lastEvalTime) >= 256.0 / sr)
                {
                    MotionScript::Out o;
                    if (motion.eval (t, beat, bpm, o)) { lastMotion = o; haveMotion = true; }
                    lastEvalTime = t;
                }
                if (haveMotion)
                {
                    if (lastMotion.hasXY) { x = lastMotion.x; y = lastMotion.y; }
                    if (lastMotion.hasZ) z = juce::jlimit (-2.0f, 20.0f, lastMotion.z);
                    if (lastMotion.hasSpread) spread = juce::jlimit (0.05f, 20.0f, lastMotion.spread);
                    if (lastMotion.hasGain) gainDb = juce::jlimit (-90.0f, 24.0f, lastMotion.gainDb);
                    if (lastMotion.hasRolloff) rolloff = juce::jlimit (0.5f, 60.0f, lastMotion.rolloff);
                }
            }
            freeTime += n / sr;
            S.x.store (x);
            S.y.store (y);
            S.z.store (z);
            S.spread.store (spread);
            S.rolloff.store (rolloff);
            S.gain.store (juce::Decibels::decibelsToGain (gainDb, -90.0f));
            const float* L = buffer.getReadPointer (0);
            const float* R = nin > 1 ? buffer.getReadPointer (1) : L;
            const int64_t w = S.writePos.load (std::memory_order_relaxed);
            for (int t = 0; t < n; ++t) S.ring[(w + t) & (SourceSlot::kRing - 1)] = 0.5f * (L[t] + R[t]);
            S.writePos.store (w + n, std::memory_order_release);
        }
        if (! reg.mixLinkActive()) buffer.clear();   // heard through the Room; with the Live link the track meter shows it (track output = Sends Only)
        return;
    }

    if (! reg.isRoom (this)) return;   // another Room is active: pass audio through untouched
    RoomParams p;
    p.lx = apvts.getRawParameterValue ("lx")->load();
    p.ly = apvts.getRawParameterValue ("ly")->load();
    p.yawDeg = apvts.getRawParameterValue ("yaw")->load();
    const bool trk = apvts.getRawParameterValue ("track")->load() > 0.5f && juce::Time::getMillisecondCounterHiRes() - trkLast.load() < 2000.0;
    if (trk)
    {
        p.yawDeg = wrap180 (p.yawDeg + trkYaw.load() - trkYawOffset);
        p.pitchDeg = trkPitch.load() - trkPitchOffset;
        p.rollDeg = trkRoll.load() - trkRollOffset;
    }
    p.focus = apvts.getRawParameterValue ("focus")->load();
    p.reflections = apvts.getRawParameterValue ("refl")->load();
    p.room = apvts.getRawParameterValue ("room")->load();
    p.levelDb = apvts.getRawParameterValue ("level")->load();
    p.distLaw = apvts.getRawParameterValue ("dlaw")->load();
    p.rearShadow = apvts.getRawParameterValue ("rear")->load();
    p.distRef = apvts.getRawParameterValue ("dref")->load();
    p.distCurve = apvts.getRawParameterValue ("dcurve")->load();
    reg.dlaw.store (p.distLaw); reg.dref.store (p.distRef); reg.dcurve.store (p.distCurve);
    p.air = apvts.getRawParameterValue ("air")->load();
    p.doppler = apvts.getRawParameterValue ("doppler")->load();
    p.speakerDirectivity = apvts.getRawParameterValue ("spkdir")->load();
    p.headphoneEq = apvts.getRawParameterValue ("hpeq")->load() > 0.5f;
    p.mode = (int) apvts.getRawParameterValue ("mode")->load();
    const int monitor = (int) apvts.getRawParameterValue ("monitor")->load();
    p.direct = monitor == 1;
    p.ambiMonitor = monitor == 2;
    p.ambiOrder = (int) apvts.getRawParameterValue ("ambiorder")->load();
    reg.direct.store (p.direct || p.ambiMonitor);   // maps: draw source -> listener lines
    reg.lx.store (p.lx); reg.ly.store (p.ly); reg.lyaw.store (p.yawDeg); reg.lfocus.store (p.focus);

    // dry: whatever reaches the Master that is not an ARS source (normal tracks, returns)
    const float dryDb = apvts.getRawParameterValue ("dry")->load();
    const bool addDry = p.mode == 0 && dryDb > -59.9f;
    if (addDry)
    {
        dryBuf.setSize (2, n, false, false, true);
        dryBuf.copyFrom (0, 0, buffer, 0, 0, n);
        dryBuf.copyFrom (1, 0, buffer, buffer.getNumChannels() > 1 ? 1 : 0, 0, n);
    }
    float* L = buffer.getWritePointer (0);
    float* R = buffer.getNumChannels() > 1 ? buffer.getWritePointer (1) : mono.data();
    for (int off = 0; off < n; off += blockSize)
        engine.process (L + off, R + off, juce::jmin (blockSize, n - off), p, &recorder, &ambiRecorder);
    if (addDry)
    {
        const float dg = juce::Decibels::decibelsToGain (dryDb);
        buffer.addFrom (0, 0, dryBuf, 0, 0, n, dg);
        if (buffer.getNumChannels() > 1) buffer.addFrom (1, 0, dryBuf, 1, 0, n, dg);
    }
}

bool ARSProcessor::loadLayoutFile (const juce::File& f, juce::String& err)
{
    Layout L;
    if (! Layout::fromJSON (f.loadFileAsString(), L, err)) return false;
    layout = std::make_shared<const Layout> (std::move (L));
    layoutPath = f.getFullPathName();
    { const juce::SpinLock::ScopedLockType sl (layoutTextLock); layoutJsonText = f.loadFileAsString(); }
    layoutVer.fetch_add (1);
    if (isActiveRoom()) Registry::get().setLayout (layout);
    reprepare();
    return true;
}

bool ARSProcessor::loadHrtfFile (const juce::File& f, juce::String& err)
{
    auto r = std::make_shared<HrirRaw>();
    if (f.hasFileExtension ("sofa"))
    {
        if (! HrirRaw::fromSofa (f, *r, err)) return false;
    }
    else
    {
        juce::MemoryBlock mb;
        if (! f.loadFileAsData (mb)) { err = "cannot read file"; return false; }
        if (! HrirRaw::fromArsh (mb.getData(), mb.getSize(), *r, err)) return false;
    }
    r->name = f.getFileNameWithoutExtension();
    hrir = r;
    hrtfPath = f.getFullPathName();
    builtKey.clear();
    requestModel();
    return true;
}

bool ARSProcessor::loadHeadphoneEqFile (const juce::File& f, juce::String& err)
{
    auto e = std::make_shared<HeadphoneEq>();
    if (! HeadphoneEq::parse (f.loadFileAsString(), *e, err)) return false;
    e->name = f.getFileName().startsWithIgnoreCase (f.getParentDirectory().getFileName()) || f.getFileName().containsIgnoreCase ("ParametricEQ")
                  ? f.getParentDirectory().getFileName() : f.getFileNameWithoutExtension();
    e->prepare (sr);
    engine.setHeadphoneEq (e);
    hpEqPath = f.getFullPathName();
    hpEqName = e->name + " (" + juce::String ((int) e->bands.size()) + " bands)";
    return true;
}

juce::File ARSProcessor::layoutsDir() const
{
    if (auto* d = std::getenv ("CHORO_LAYOUTS_DIR")) return juce::File (d);   // tests
    return juce::File::getSpecialLocation (juce::File::userMusicDirectory).getChildFile ("Chorochronos Layouts");
}

juce::String ARSProcessor::applyLayoutJson (const juce::String& json)
{
    Layout L;
    juce::String err;
    if (! Layout::fromJSON (json, L, err)) return err;
    if (L.speakers.size() > 64) return "more than 64 speakers";
    auto name = juce::File::createLegalFileName (L.name.trim());
    if (name.isEmpty()) name = "layout";
    auto f = layoutsDir().getChildFile (name + ".json");
    layoutsDir().createDirectory();
    if (! f.replaceWithText (json)) return "could not save " + f.getFullPathName();
    // load on the message thread (the server calls from its own thread)
    auto g = guard;
    juce::MessageManager::callAsync ([g, f]
    {
        std::lock_guard<std::mutex> lk (g->m);
        juce::String e;
        if (auto* self = g->p) self->loadLayoutFile (f, e);
    });
    return {};
}

juce::String ARSProcessor::openLayoutEditor()
{
    if (! editorServer.isRunning())
    {
        auto g = guard;
        EditorServer::Callbacks cb;
        cb.layoutJson = [g]
        {
            std::lock_guard<std::mutex> lk (g->m);
            if (auto* self = g->p)
            {
                const juce::SpinLock::ScopedLockType sl (self->layoutTextLock);
                if (self->layoutJsonText.isNotEmpty()) return self->layoutJsonText;
            }
            return juce::String::fromUTF8 (BinaryData::layout_default_json, BinaryData::layout_default_jsonSize);
        };
        cb.onLayout = [g] (const juce::String& json)
        {
            std::lock_guard<std::mutex> lk (g->m);
            return g->p != nullptr ? g->p->applyLayoutJson (json) : juce::String ("the Room was closed");
        };
        if (! editorServer.start (cb)) return {};
    }
    return editorServer.url();
}

void ARSProcessor::clearHeadphoneEq()
{
    engine.setHeadphoneEq (nullptr);
    hpEqPath.clear();
    hpEqName.clear();
}

juce::String ARSProcessor::phoneStateJson()
{
    auto& reg = Registry::get();
    auto lay = layout;
    juce::String j;
    j << "{\"listener\":{\"x\":" << reg.lx.load() << ",\"y\":" << reg.ly.load() << ",\"yaw\":" << reg.lyaw.load() << "},";
    j << "\"room\":{\"xMin\":" << lay->xMin << ",\"xMax\":" << lay->xMax << ",\"yMin\":" << lay->yMin << ",\"yMax\":" << lay->yMax << "},";
    j << "\"speakers\":[";
    for (size_t i = 0; i < lay->speakers.size(); ++i)
    {
        const auto& k = lay->speakers[i];
        j << (i ? "," : "") << "{\"ch\":" << k.ch << ",\"x\":" << k.x << ",\"y\":" << k.y << ",\"green\":" << (k.green ? "true" : "false")
          << ",\"level\":" << (i < 64 ? reg.speakerLevel[i].load() : 0.0f) << "}";
    }
    j << "],\"sources\":[";
    {
        Registry::Lock lk (reg);
        bool first = true;
        for (auto& s : reg.slots)
        {
            if (s.active.load() == 0) continue;
            const juce::String col = "#" + juce::String::toHexString ((int) (s.colour.load() & 0xffffffu)).paddedLeft ('0', 6);
            j << (first ? "" : ",") << "{\"x\":" << s.x.load() << ",\"y\":" << s.y.load() << ",\"spread\":" << s.spread.load()
              << ",\"level\":" << s.level.load() << ",\"colour\":\"" << col << "\",\"name\":" << juce::JSON::toString (s.getName()) << "}";
            first = false;
        }
    }
    j << "]}";
    return j;
}

juce::String ARSProcessor::statusText() const
{
    juce::String s;
    s << "HRTF: " << (hrir ? hrir->name : juce::String ("-"));
    if (hrir) s << "  [" << hrir->size() << " dirs, " << juce::String (hrir->fs / 1000.0, 1) << " kHz]";
    s << (building.load() > 0 || ! modelReady.load() ? "  (preparing...)" : "") << "\n";
    s << "Headphone EQ: " << (hpEqName.isNotEmpty() ? hpEqName : juce::String ("none (load an AutoEQ profile)")) << "\n";
    const double age = juce::Time::getMillisecondCounterHiRes() - trkLast.load();
    if (oscPort == 9000)
        s << "Head tracker: " << (age < 2000 ? "receiving  yaw " + juce::String (trkYaw.load() - trkYawOffset, 0) + "  pitch " + juce::String (trkPitch.load() - trkPitchOffset, 0)
                                             : juce::String ("waiting on UDP 9000 (/ypr in degrees)")) << "\n";
    else if (oscPort == 0) s << "Head tracker: UDP port 9000 is busy\n";
    if (phone.isRunning()) s << "Phone: " << phone.url() << "\n";
    else if (phoneErr.isNotEmpty()) s << "Phone server: " << phoneErr << "\n";
    s << "Live mixer link: " << (Registry::get().mixLinkActive() ? "active" : "off (enable the Chorochronos control surface in Live)") << "\n";
    s << "Layout: " << (layout ? layout->name : juce::String()) << "\n";
    s << "DSP load " << juce::String (engine.cpuLoad() * 100.0f, 0) << "%";
    return s;
}

bool ARSProcessor::startRecording()
{
    const double fs = getSampleRate() > 0 ? getSampleRate() : 48000.0;
    const int n = (int) layout->speakers.size();
    const bool split = apvts.getRawParameterValue ("recsplit")->load() > 0.5f;
    const int order = (int) apvts.getRawParameterValue ("ambiorder")->load();
    const auto stamp = juce::Time::getCurrentTime().formatted ("%Y%m%d_%H%M%S");
    const auto dir = renderDir();
    const auto target = split ? dir.getChildFile ("take_" + stamp) : dir.getChildFile ("speakers" + juce::String (n) + "_" + stamp + ".wav");
    if (! recorder.start (target, fs, n, split)) return false;
    if (order > 0)
    {
        // AmbiX: one interleaved WAV (ACN channel order, SN3D), next to the speaker feeds
        const auto name = "ambix_o" + juce::String (order) + "_" + stamp + ".wav";
        const auto f = split ? target.getChildFile (name) : dir.getChildFile (name);
        if (! ambiRecorder.start (f, fs, (order + 1) * (order + 1), false)) { recorder.stop(); return false; }
    }
    return true;
}

void ARSProcessor::stopRecording()
{
    recorder.stop();
    ambiRecorder.stop();
}

juce::File ARSProcessor::renderDir() const
{
    if (auto* d = std::getenv ("CHORO_RENDERS_DIR")) return juce::File (d);   // tests
    return juce::File::getSpecialLocation (juce::File::userMusicDirectory).getChildFile ("Chorochronos Renders");
}

juce::AudioProcessorEditor* ARSProcessor::createEditor() { return new ARSEditor (*this); }

void ARSProcessor::getStateInformation (juce::MemoryBlock& dest)
{
    auto state = apvts.copyState();
    state.setProperty ("layoutPath", layoutPath, nullptr);
    state.setProperty ("hrtfPath", hrtfPath, nullptr);
    state.setProperty ("hpEqPath", hpEqPath, nullptr);
    state.setProperty ("scriptCode", scriptCode, nullptr);
    {
        juce::String ps;
        for (auto& q : *getPath()) ps << q.t << "," << q.x << "," << q.y << ";";
        state.setProperty ("pathData", ps, nullptr);
    }
    if (auto xml = state.createXml()) copyXmlToBinary (*xml, dest);
}

void ARSProcessor::setStateInformation (const void* data, int size)
{
    if (auto xml = getXmlFromBinary (data, size))
    {
        auto vt = juce::ValueTree::fromXml (*xml);
        if (! vt.isValid()) return;
        apvts.replaceState (vt);
        juce::String err;
        const juce::String lp = vt.getProperty ("layoutPath").toString(), hp = vt.getProperty ("hrtfPath").toString(),
                           ep = vt.getProperty ("hpEqPath").toString();
        if (lp.isNotEmpty() && juce::File (lp).existsAsFile()) loadLayoutFile (juce::File (lp), err);
        if (hp.isNotEmpty() && juce::File (hp).existsAsFile()) loadHrtfFile (juce::File (hp), err);
        if (ep.isNotEmpty() && juce::File (ep).existsAsFile()) loadHeadphoneEqFile (juce::File (ep), err);
        if (vt.hasProperty ("pathData"))
        {
            auto pts = std::make_shared<Path>();
            for (auto& tok : juce::StringArray::fromTokens (vt.getProperty ("pathData").toString(), ";", ""))
            {
                auto v = juce::StringArray::fromTokens (tok, ",", "");
                if (v.size() == 3) pts->push_back ({ v[0].getFloatValue(), v[1].getFloatValue(), v[2].getFloatValue() });
            }
            std::atomic_store (&path, std::shared_ptr<const Path> (pts));
        }
        if (vt.hasProperty ("scriptCode"))
        {
            scriptCode = vt.getProperty ("scriptCode").toString();
            motion.compile (scriptCode, *Registry::get().getLayout(), pathDecl());   // errors are shown in the editor
        }
        syncRole();
    }
}

#if ! defined (CHORO_ROLE) || CHORO_ROLE < 2
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new ARSProcessor(); }
#endif
