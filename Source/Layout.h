#pragma once
#include <juce_core/juce_core.h>
#include <vector>

struct Speaker
{
    int ch = 0;
    float x = 0, y = 0, z = 1.8f;
    juce::String model;
    bool green = false;
    float hpHz = 50.0f;
    // where the speaker points (unit vector, layout axes). Without yaw/pitch in the file it points
    // at the centre of the audience at ear height.
    float ax = 0, ay = 1, az = 0;
    bool aimed = false;   // yaw / pitch given in the layout
};

struct Seat
{
    juce::String name;
    float x = 0, y = 0, yaw = 0;
};

struct Layout
{
    juce::String name;
    std::vector<Speaker> speakers;
    std::vector<Seat> seats;
    float earZ = 1.2f;
    float xMin = -8, xMax = 8, yMin = -6, yMax = 6;
    float rt60 = 1.1f;
    float ceiling = 5.0f;

    static bool fromJSON (const juce::String& text, Layout& out, juce::String& error);
    static Layout defaultLayout();
};
