#pragma once
#include <juce_core/juce_core.h>
#include <vector>

// Headphone correction from an AutoEQ "ParametricEQ.txt" profile
// (https://github.com/jaakkopasanen/AutoEq - profiles for thousands of headphone models), e.g.
//   Preamp: -6.4 dB
//   Filter 1: ON LSC Fc 105 Hz Gain 5.8 dB Q 0.70
//   Filter 2: ON PK Fc 210 Hz Gain -3.1 dB Q 0.53
//   Filter 9: ON HSC Fc 10000 Hz Gain -2.0 dB Q 0.70
struct HeadphoneEq
{
    struct Band { juce::String type; double fc = 1000, gainDb = 0, q = 0.707; };
    juce::String name;
    double preampDb = 0;
    std::vector<Band> bands;

    static bool parse (const juce::String& text, HeadphoneEq& out, juce::String& err);

    // runtime
    struct Biquad { float b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1[2] {}, z2[2] {}; };
    std::vector<Biquad> sections;
    float preamp = 1.0f;
    void prepare (double fs);
    void process (float* L, float* R, int n);
};
