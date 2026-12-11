#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include <atomic>
#include <cstring>
#include <memory>
#include <thread>
#include "Layout.h"

// The bus shared by every Chorochronos plugin instance in the host process.
//
// Chorochronos Source and Chorochronos Room are separate binaries, so a plain C++ static would
// give each its own copy. Instead the bus is one heap object, found through a process-wide
// environment variable whose name encodes the struct layout (kAbi + sizeof), so mismatched
// builds simply don't see each other. Everything in it is plain data (atomics, fixed arrays,
// C function pointers): no JUCE objects, no std::mutex, no vtables - it must stay valid
// whichever binary created it, and it is never freed.
//
// Source instances write their mono signal into a lock-free ring; the Room (on the Master,
// processed after all tracks in each audio cycle) reads it.

struct SourceSlot
{
    static constexpr int kRing = 1 << 15;
    std::atomic<int> active { 0 };
    std::atomic<uint32_t> generation { 0 };
    std::atomic<int64_t> writePos { 0 };
    float ring[kRing] {};

    std::atomic<float> x { 0 }, y { 0 }, z { 1.2f }, spread { 0.8f }, rolloff { 6.0f }, gain { 1.0f }, level { 0 };
    std::atomic<uint32_t> colour { 0xffff7a5a };
    // Live mixer link: the track's fader (linear, 0 when muted / not soloed), last update time
    std::atomic<float> mix { 1.0f };
    std::atomic<double> mixTime { 0.0 };
    std::atomic<int> kind { 0 };   // 0 = a track's source, 1 = a voice of an effect (Scatter grain, Ring voice)

    // guarded by Registry::Lock
    char name[64] {};
    void* owner = nullptr;
    // calls into the owning Source (message thread only, while the slot is active)
    void (*setParam) (void* owner, const char* paramId, float value) = nullptr;
    void (*gesture) (void* owner, const char* paramId, bool begin) = nullptr;

    juce::String getName() const { return juce::String::fromUTF8 (name); }
    void setName (const juce::String& s) { std::memset (name, 0, sizeof (name)); s.copyToUTF8 (name, sizeof (name) - 1); }
};

struct LayoutPod
{
    static constexpr int kMaxSpk = 64;
    struct Spk { int ch; float x, y, z; int green; float hpHz; };
    int n = 0;
    Spk spk[kMaxSpk] {};
    float earZ = 1.2f, xMin = -8, xMax = 8, yMin = -6, yMax = 6, rt60 = 1.1f, ceiling = 5.0f;
    char name[128] {};
};

struct Registry
{
    static constexpr int kAbi = 5;
    static constexpr int kMaxSources = 64;
    static Registry& get();

    struct Lock   // tiny spin lock (message-thread bookkeeping only; the audio path is lock-free)
    {
        explicit Lock (Registry& r) : reg (r) { while (reg.lockFlag.exchange (1, std::memory_order_acquire) != 0) std::this_thread::yield(); }
        ~Lock() { reg.lockFlag.store (0, std::memory_order_release); }
        Registry& reg;
    };

    int acquire (void* owner, void (*setParam) (void*, const char*, float), void (*gesture) (void*, const char*, bool));
    void release (int slot);

    bool claimRoom (void* p);   // only one Room reads the bus
    void releaseRoom (void* p);
    void forceRoom (void* p) { roomOwner.store (p); }
    bool isRoom (const void* p) const { return roomOwner.load() == p; }
    bool hasRoom() const { return roomOwner.load() != nullptr; }

    std::shared_ptr<const Layout> getLayout();             // message thread; cached per binary
    void setLayout (std::shared_ptr<const Layout>);

    // call a Source's parameter setter (outside the lock)
    void setSourceParam (int slot, const char* id, float v);
    void sourceGesture (int slot, const char* id, bool begin);

    SourceSlot slots[kMaxSources];

    // listener state published by the Room (for display in Source editors)
    std::atomic<float> lx { 0 }, ly { 0 }, lyaw { 0 }, lfocus { 0 };
    std::atomic<float> dlaw { 6 }, dref { 2 }, dcurve { 1 };
    std::atomic<bool> direct { false };
    std::atomic<double> mixLinkTime { 0.0 };   // last /choro/mix message (Live control-surface script)
    bool mixLinkActive() const { return juce::Time::getMillisecondCounterHiRes() - mixLinkTime.load() < 3000.0; }
    std::atomic<float> speakerLevel[64] {};

    std::atomic<int> lockFlag { 0 };
    std::atomic<void*> roomOwner { nullptr };
    std::atomic<uint32_t> layoutSeq { 0 };     // 0 = none published yet
    LayoutPod layout;                           // guarded by Lock
};
