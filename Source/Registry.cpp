#include "Registry.h"

Registry& Registry::get()
{
    static Registry r;
    return r;
}

int Registry::acquire (juce::AudioProcessor* owner)
{
    std::lock_guard<std::mutex> lk (mutex);
    for (int i = 0; i < kMaxSources; ++i)
        if (slots[i].active.load() == 0)
        {
            auto& s = slots[i];
            s.owner = owner;
            s.name = "Source " + juce::String (i + 1);
            s.generation.fetch_add (1);
            s.active.store (1);
            return i;
        }
    return -1;
}

void Registry::release (int slot)
{
    if (slot < 0 || slot >= kMaxSources) return;
    std::lock_guard<std::mutex> lk (mutex);
    slots[slot].active.store (0);
    slots[slot].owner = nullptr;
    slots[slot].level.store (0);
}

bool Registry::claimRoom (juce::AudioProcessor* p)
{
    juce::AudioProcessor* expected = nullptr;
    return roomOwner.compare_exchange_strong (expected, p) || expected == p;
}

void Registry::releaseRoom (juce::AudioProcessor* p)
{
    juce::AudioProcessor* expected = p;
    roomOwner.compare_exchange_strong (expected, nullptr);
}

std::shared_ptr<const Layout> Registry::getLayout()
{
    std::lock_guard<std::mutex> lk (mutex);
    if (! layout) layout = std::make_shared<const Layout> (Layout::defaultLayout());
    return layout;
}

void Registry::setLayout (std::shared_ptr<const Layout> l)
{
    std::lock_guard<std::mutex> lk (mutex);
    layout = std::move (l);
}
