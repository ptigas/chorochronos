#include "Layout.h"
#include "BinaryData.h"

static float num (const juce::var& v, float dflt)
{
    return v.isVoid() || v.isUndefined() ? dflt : (float) (double) v;
}

bool Layout::fromJSON (const juce::String& text, Layout& out, juce::String& error)
{
    juce::var root;
    auto res = juce::JSON::parse (text, root);
    if (res.failed()) { error = res.getErrorMessage(); return false; }
    if (! root.isObject()) { error = "layout is not a JSON object"; return false; }

    Layout L;
    L.name = root.getProperty ("name", "layout").toString();
    const float scale = num (root.getProperty ("scale", 1.0), 1.0f);
    L.earZ = num (root.getProperty ("ear_height", 1.2), 1.2f);

    auto models = root.getProperty ("models", juce::var());
    auto* spk = root.getProperty ("speakers", juce::var()).getArray();
    if (spk == nullptr || spk->isEmpty()) { error = "no 'speakers' array"; return false; }
    for (auto& s : *spk)
    {
        Speaker k;
        k.ch = (int) s.getProperty ("ch", (int) L.speakers.size() + 1);
        k.x = num (s.getProperty ("x", 0.0), 0) * scale;
        k.y = num (s.getProperty ("y", 0.0), 0) * scale;
        k.z = num (s.getProperty ("z", 1.8), 1.8f);
        k.model = s.getProperty ("model", "").toString();
        k.green = s.getProperty ("group", "").toString() == "green";
        if (models.isObject())
            k.hpHz = num (models.getProperty (k.model, juce::var()).getProperty ("hp_hz", 50.0), 50.0f);
        L.speakers.push_back (k);
        auto& K = L.speakers.back();
        const auto yawV = s.getProperty ("yaw", juce::var()), pitchV = s.getProperty ("pitch", juce::var());
        K.aimed = ! yawV.isVoid() || ! pitchV.isVoid();
        if (K.aimed)
        {
            // yaw: compass direction it faces (0 = stage, clockwise), pitch: + = up
            const float yr = juce::degreesToRadians (num (yawV, juce::radiansToDegrees (std::atan2 (-K.x, -K.y))));
            const float pr = juce::degreesToRadians (num (pitchV, 0.0f));
            K.ax = std::sin (yr) * std::cos (pr); K.ay = std::cos (yr) * std::cos (pr); K.az = std::sin (pr);
        }
    }

    float x0 = 1e9f, x1 = -1e9f, y0 = 1e9f, y1 = -1e9f;
    for (auto& k : L.speakers) { x0 = juce::jmin (x0, k.x); x1 = juce::jmax (x1, k.x); y0 = juce::jmin (y0, k.y); y1 = juce::jmax (y1, k.y); }
    auto room = root.getProperty ("room", juce::var());
    L.xMin = juce::jmin (x0 - 1.0f, num (room.getProperty ("x_min", x0 - 1.0f), x0 - 1.0f) * (room.hasProperty ("x_min") ? scale : 1.0f));
    L.xMax = juce::jmax (x1 + 1.0f, num (room.getProperty ("x_max", x1 + 1.0f), x1 + 1.0f) * (room.hasProperty ("x_max") ? scale : 1.0f));
    L.yMin = juce::jmin (y0 - 1.0f, num (room.getProperty ("y_min", y0 - 1.0f), y0 - 1.0f) * (room.hasProperty ("y_min") ? scale : 1.0f));
    L.yMax = juce::jmax (y1 + 1.0f, num (room.getProperty ("y_max", y1 + 1.0f), y1 + 1.0f) * (room.hasProperty ("y_max") ? scale : 1.0f));
    L.rt60 = num (room.getProperty ("rt60", 1.1), 1.1f);
    L.ceiling = num (room.getProperty ("ceiling", 5.0), 5.0f);

    if (auto* seats = root.getProperty ("seats", juce::var()).getDynamicObject())
        for (auto& p : seats->getProperties())
            L.seats.push_back ({ p.name.toString(), num (p.value.getProperty ("x", 0.0), 0) * scale,
                                 num (p.value.getProperty ("y", 0.0), 0) * scale, num (p.value.getProperty ("yaw", 0.0), 0) });
    for (auto& k : L.speakers)
        if (! k.aimed)
        {
            const float dx = -k.x, dy = -k.y, dz = L.earZ - k.z, n = std::sqrt (dx * dx + dy * dy + dz * dz);
            if (n > 1e-4f) { k.ax = dx / n; k.ay = dy / n; k.az = dz / n; }
        }
    out = std::move (L);
    return true;
}

Layout Layout::defaultLayout()
{
    Layout L;
    juce::String err;
    fromJSON (juce::String::fromUTF8 (BinaryData::layout_default_json, BinaryData::layout_default_jsonSize), L, err);
    jassert (err.isEmpty());
    return L;
}
