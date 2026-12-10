#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include <atomic>
#include <memory>
#include <mutex>
#include "Layout.h"

// In-process bus shared by all "ARS Spatial" instances in the host (they live in the same binary).
// Source instances write their mono signal into a lock-free ring; the Room instance (on the
// Master, processed after all tracks in each audio cycle) reads it.

struct SourceSlot
{
    static constexpr int kRing = 1 << 15;
    std::atomic<int> active { 0 };
    std::atomic<uint32_t> generation { 0 };
    std::atomic<int64_t> writePos { 0 };
    float ring[kRing] {};

    std::atomic<float> x { 0 }, y { 0 }, spread { 0.8f }, rolloff { 6.0f }, gain { 1.0f }, level { 0 };
    std::atomic<uint32_t> colour { 0xffff7a5a };
    // Live mixer link: the track's fader (linear, 0 when muted / not soloed), last update time
    std::atomic<float> mix { 1.0f };
    std::atomic<double> mixTime { 0.0 };
    juce::String name;                         // guarded by Registry::mutex
    juce::AudioProcessor* owner = nullptr;     // guarded by Registry::mutex
};

struct Registry
{
    static constexpr int kMaxSources = 64;
    static Registry& get();

    int acquire (juce::AudioProcessor* owner);  // message thread
    void release (int slot);

    bool claimRoom (juce::AudioProcessor* p);   // only one Room reads the bus
    void releaseRoom (juce::AudioProcessor* p);
    void forceRoom (juce::AudioProcessor* p) { roomOwner.store (p); }
    bool isRoom (juce::AudioProcessor* p) const { return roomOwner.load() == p; }
    bool hasRoom() const { return roomOwner.load() != nullptr; }

    std::shared_ptr<const Layout> getLayout();
    void setLayout (std::shared_ptr<const Layout>);

    SourceSlot slots[kMaxSources];
    std::mutex mutex;

    // listener state published by the Room (for display in Source editors)
    std::atomic<float> lx { 0 }, ly { 0 }, lyaw { 0 }, lfocus { 0 };
    std::atomic<float> dlaw { 6 }, dref { 2 }, dcurve { 1 };
    std::atomic<bool> direct { false };
    std::atomic<double> mixLinkTime { 0.0 };   // last /ars/mix message (Live control-surface script)
    bool mixLinkActive() const { return juce::Time::getMillisecondCounterHiRes() - mixLinkTime.load() < 3000.0; }
    std::atomic<float> speakerLevel[64] {};

private:
    std::atomic<juce::AudioProcessor*> roomOwner { nullptr };
    std::shared_ptr<const Layout> layout;
};
