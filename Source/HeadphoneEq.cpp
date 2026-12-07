#include "HeadphoneEq.h"
#include <cmath>

bool HeadphoneEq::parse (const juce::String& text, HeadphoneEq& out, juce::String& err)
{
    HeadphoneEq e;
    for (auto line : juce::StringArray::fromLines (text))
    {
        line = line.trim();
        if (line.startsWithIgnoreCase ("Preamp:"))
            e.preampDb = line.fromFirstOccurrenceOf (":", false, false).trim().getDoubleValue();
        else if (line.startsWithIgnoreCase ("Filter") && line.containsIgnoreCase (" ON "))
        {
            auto tok = juce::StringArray::fromTokens (line.fromFirstOccurrenceOf (" ON ", false, true), " ", "");
            tok.removeEmptyStrings();
            if (tok.isEmpty()) continue;
            Band b;
            b.type = tok[0].toUpperCase();
            for (int i = 1; i + 1 < tok.size(); ++i)
            {
                if (tok[i] == "Fc") b.fc = tok[i + 1].getDoubleValue();
                else if (tok[i] == "Gain") b.gainDb = tok[i + 1].getDoubleValue();
                else if (tok[i] == "Q") b.q = tok[i + 1].getDoubleValue();
            }
            if (b.fc > 0 && (b.type == "PK" || b.type == "LSC" || b.type == "HSC" || b.type == "LS" || b.type == "HS"))
                e.bands.push_back (b);
        }
    }
    if (e.bands.empty()) { err = "no filters found (expecting an AutoEQ ParametricEQ.txt)"; return false; }
    out = std::move (e);
    return true;
}

void HeadphoneEq::prepare (double fs)
{
    sections.clear();
    preamp = (float) std::pow (10.0, preampDb / 20.0);
    for (auto& b : bands)
    {
        const double A = std::pow (10.0, b.gainDb / 40.0), w0 = juce::MathConstants<double>::twoPi * std::min (b.fc, fs * 0.45) / fs;
        const double cw = std::cos (w0), sw = std::sin (w0), alpha = sw / (2.0 * std::max (b.q, 0.05));
        double b0, b1, b2, a0, a1, a2;
        if (b.type == "PK")
        {
            b0 = 1 + alpha * A; b1 = -2 * cw; b2 = 1 - alpha * A; a0 = 1 + alpha / A; a1 = -2 * cw; a2 = 1 - alpha / A;
        }
        else if (b.type == "LSC" || b.type == "LS")
        {
            const double s = 2 * std::sqrt (A) * alpha;
            b0 = A * ((A + 1) - (A - 1) * cw + s); b1 = 2 * A * ((A - 1) - (A + 1) * cw); b2 = A * ((A + 1) - (A - 1) * cw - s);
            a0 = (A + 1) + (A - 1) * cw + s; a1 = -2 * ((A - 1) + (A + 1) * cw); a2 = (A + 1) + (A - 1) * cw - s;
        }
        else
        {
            const double s = 2 * std::sqrt (A) * alpha;
            b0 = A * ((A + 1) + (A - 1) * cw + s); b1 = -2 * A * ((A - 1) + (A + 1) * cw); b2 = A * ((A + 1) + (A - 1) * cw - s);
            a0 = (A + 1) - (A - 1) * cw + s; a1 = 2 * ((A - 1) - (A + 1) * cw); a2 = (A + 1) - (A - 1) * cw - s;
        }
        Biquad q;
        q.b0 = (float) (b0 / a0); q.b1 = (float) (b1 / a0); q.b2 = (float) (b2 / a0); q.a1 = (float) (a1 / a0); q.a2 = (float) (a2 / a0);
        sections.push_back (q);
    }
}

void HeadphoneEq::process (float* L, float* R, int n)
{
    float* ch[2] = { L, R };
    for (int c = 0; c < 2; ++c)
    {
        float* x = ch[c];
        for (int t = 0; t < n; ++t) x[t] *= preamp;
        for (auto& s : sections)
            for (int t = 0; t < n; ++t)
            {
                const float in = x[t];
                const float y = s.b0 * in + s.z1[c];
                s.z1[c] = s.b1 * in - s.a1 * y + s.z2[c];
                s.z2[c] = s.b2 * in - s.a2 * y;
                x[t] = y;
            }
    }
}
