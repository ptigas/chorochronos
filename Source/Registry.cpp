#include "Registry.h"
#include <cstdio>
#include <cstdlib>
#include <mutex>
#if JUCE_WINDOWS
 #include <windows.h>
#endif

namespace
{
// process-wide environment (not the C runtime's copy: on Windows each plugin DLL has its own CRT)
juce::String readEnv (const char* key)
{
   #if JUCE_WINDOWS
    char buf[64] {};
    const DWORD n = GetEnvironmentVariableA (key, buf, (DWORD) sizeof (buf));
    return n > 0 && n < sizeof (buf) ? juce::String (buf) : juce::String();
   #else
    const char* v = std::getenv (key);
    return v != nullptr ? juce::String (v) : juce::String();
   #endif
}

void writeEnv (const char* key, const juce::String& value)
{
   #if JUCE_WINDOWS
    SetEnvironmentVariableA (key, value.toRawUTF8());
   #else
    setenv (key, value.toRawUTF8(), 1);
   #endif
}
} // namespace

Registry& Registry::get()
{
    static Registry* r = []
    {
        char key[96];
        std::snprintf (key, sizeof (key), "CHOROCHRONOS_BUS_%d_%llu", kAbi, (unsigned long long) sizeof (Registry));
        const auto v = readEnv (key);
        if (v.isNotEmpty())
            if (auto addr = (uintptr_t) v.getHexValue64(); addr != 0)
                return reinterpret_cast<Registry*> (addr);
        auto* fresh = new Registry();   // never freed: other binaries may still use it
        writeEnv (key, juce::String::toHexString ((juce::int64) reinterpret_cast<uintptr_t> (fresh)));
        return fresh;
    }();
    return *r;
}

int Registry::acquire (void* owner, void (*setParamFn) (void*, const char*, float), void (*gestureFn) (void*, const char*, bool))
{
    Lock lk (*this);
    for (int i = 0; i < kMaxSources; ++i)
        if (slots[i].active.load() == 0)
        {
            auto& s = slots[i];
            s.owner = owner;
            s.setParam = setParamFn;
            s.gesture = gestureFn;
            s.setName ("Source " + juce::String (i + 1));
            s.mixTime.store (0.0);
            s.kind.store (0);
            s.generation.fetch_add (1);
            s.active.store (1);
            return i;
        }
    return -1;
}

void Registry::release (int slot)
{
    if (slot < 0 || slot >= kMaxSources) return;
    Lock lk (*this);
    auto& s = slots[slot];
    s.active.store (0);
    s.owner = nullptr;
    s.setParam = nullptr;
    s.gesture = nullptr;
    s.level.store (0);
}

bool Registry::claimRoom (void* p)
{
    void* expected = nullptr;
    return roomOwner.compare_exchange_strong (expected, p) || expected == p;
}

void Registry::releaseRoom (void* p)
{
    void* expected = p;
    roomOwner.compare_exchange_strong (expected, nullptr);
}

void Registry::setSourceParam (int slot, const char* id, float v)
{
    if (slot < 0 || slot >= kMaxSources) return;
    void* owner = nullptr;
    void (*fn) (void*, const char*, float) = nullptr;
    {
        Lock lk (*this);
        if (slots[slot].active.load() != 0) { owner = slots[slot].owner; fn = slots[slot].setParam; }
    }
    if (fn != nullptr && owner != nullptr) fn (owner, id, v);   // message thread: the owner can't go away meanwhile
}

void Registry::sourceGesture (int slot, const char* id, bool begin)
{
    if (slot < 0 || slot >= kMaxSources) return;
    void* owner = nullptr;
    void (*fn) (void*, const char*, bool) = nullptr;
    {
        Lock lk (*this);
        if (slots[slot].active.load() != 0) { owner = slots[slot].owner; fn = slots[slot].gesture; }
    }
    if (fn != nullptr && owner != nullptr) fn (owner, id, begin);
}

void Registry::setLayout (std::shared_ptr<const Layout> l)
{
    if (l == nullptr) return;
    Lock lk (*this);
    LayoutPod& p = layout;
    p.n = juce::jmin ((int) l->speakers.size(), LayoutPod::kMaxSpk);
    for (int i = 0; i < p.n; ++i)
    {
        const auto& s = l->speakers[(size_t) i];
        p.spk[i] = { s.ch, s.x, s.y, s.z, s.green ? 1 : 0, s.hpHz };
    }
    p.earZ = l->earZ; p.xMin = l->xMin; p.xMax = l->xMax; p.yMin = l->yMin; p.yMax = l->yMax;
    p.rt60 = l->rt60; p.ceiling = l->ceiling;
    std::memset (p.name, 0, sizeof (p.name));
    l->name.copyToUTF8 (p.name, sizeof (p.name) - 1);
    layoutSeq.fetch_add (1);
}

std::shared_ptr<const Layout> Registry::getLayout()
{
    // per-binary cache, rebuilt when the Room publishes a new layout
    static std::mutex m;
    static std::shared_ptr<const Layout> cached;
    static uint32_t cachedSeq = 0xffffffffu;
    std::lock_guard<std::mutex> g (m);
    const uint32_t seq = layoutSeq.load();
    if (cached != nullptr && seq == cachedSeq) return cached;
    if (seq == 0)
        cached = std::make_shared<const Layout> (Layout::defaultLayout());
    else
    {
        auto L = std::make_shared<Layout>();
        Lock lk (*this);
        const LayoutPod& p = layout;
        L->name = juce::String::fromUTF8 (p.name);
        for (int i = 0; i < p.n; ++i)
        {
            Speaker s;
            s.ch = p.spk[i].ch; s.x = p.spk[i].x; s.y = p.spk[i].y; s.z = p.spk[i].z;
            s.green = p.spk[i].green != 0; s.hpHz = p.spk[i].hpHz;
            L->speakers.push_back (s);
        }
        L->earZ = p.earZ; L->xMin = p.xMin; L->xMax = p.xMax; L->yMin = p.yMin; L->yMax = p.yMax;
        L->rt60 = p.rt60; L->ceiling = p.ceiling;
        cached = L;
    }
    cachedSeq = seq;
    return cached;
}
