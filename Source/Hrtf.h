#pragma once
#include <juce_core/juce_core.h>
#include <memory>
#include <vector>

// Head frame used everywhere: x = right, y = front, z = up (unit vectors).

// Raw measured HRIRs, as loaded from a SOFA file or the embedded set.
struct HrirRaw
{
    juce::String name;
    double fs = 48000.0;
    int length = 0;
    std::vector<float> x, y, z;   // direction of each measurement
    std::vector<float> L, R;      // ndirs * length (forward time order)
    int size() const { return (int) x.size(); }

    static bool fromArsh (const void* data, size_t bytes, HrirRaw& out, juce::String& err);
    static bool fromSofa (const juce::File& file, HrirRaw& out, juce::String& err);   // via libmysofa
    HrirRaw resampled (double newFs) const;
};

// Processed model used for rendering (SPARTA-style):
//  * each HRIR split into a minimum-phase filter + a per-ear (fractional) delay from the
//    cross-correlation ITD of the low-passed responses
//  * optional diffuse-field equalisation (1/3-octave smoothed, +-18 dB limited)
//  * VBAP-style triangulated interpolation between the 3 measurements around any direction,
//    precomputed on a 1 degree grid
struct HrtfModel
{
    static constexpr int kTaps = 128;       // min-phase filter length for the direct sound
    static constexpr int kShortTaps = 32;   // for early reflections
    juce::String name;
    double fs = 48000.0;
    int ndirs = 0;
    bool diffuseEq = true;
    std::vector<float> h;                   // ndirs * 2 * kTaps (forward), ear-major per dir
    std::vector<float> dL, dR;              // per-ear delay in samples (includes a constant headroom)
    std::vector<float> ux, uy, uz;

    struct Tri { int i[3]; float w[3]; };
    std::vector<Tri> table;                 // 360 (az, -180..179, + = right) x 181 (el -90..90)

    const float* ir (int dir, int ear) const { return h.data() + ((size_t) dir * 2 + (size_t) ear) * kTaps; }
    const Tri& lookup (float x, float y, float z) const;

    static std::shared_ptr<const HrtfModel> build (const HrirRaw& raw, double hostFs, bool diffuseEq);
};
