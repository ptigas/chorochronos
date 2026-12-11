#include "PluginEditor.h"
#include "RoomEngine.h"
#include "qrcodegen.hpp"

using namespace theme;

namespace
{
const juce::StringArray kSourceIds { "x", "y", "spread", "rolloff", "gain" };
const juce::StringArray kRoomIds { "lx", "ly", "yaw", "focus", "rear", "refl", "room", "dlaw", "dref", "dcurve", "level", "dry" };
constexpr int kHeader = 56, kPanelW = 318, kRow = 26, kSectionH = 24;

float levelNorm (float lin) { return juce::jlimit (0.0f, 1.0f, (juce::Decibels::gainToDecibels (lin, -60.0f) + 60.0f) / 60.0f); }

void dashed (juce::Graphics& g, juce::Point<float> a, juce::Point<float> b, float on, float off, float w)
{
    const float d[] = { on, off };
    g.drawDashedLine (juce::Line<float> (a, b), d, 2, w);
}
} // namespace

// =================================================================== QR
void QrView::setUrl (const juce::String& u)
{
    if (u == url) return;
    url = u;
    bits.clear();
    n = 0;
    if (url.isNotEmpty())
    {
        const auto q = qrcodegen::QrCode::encodeText (url.toRawUTF8(), qrcodegen::QrCode::Ecc::MEDIUM);
        n = q.getSize();
        bits.resize ((size_t) (n * n));
        for (int y = 0; y < n; ++y)
            for (int x = 0; x < n; ++x) bits[(size_t) (y * n + x)] = q.getModule (x, y);
    }
    repaint();
}

void QrView::paint (juce::Graphics& g)
{
    auto r = getLocalBounds().toFloat();
    if (n == 0)
    {
        g.setColour (faint);
        g.drawRect (r, 1.0f);
        return;
    }
    // bright modules on black, with a light quiet zone so phone cameras lock on
    g.setColour (fg);
    g.fillRect (r);
    const float quiet = 4.0f, cell = (r.getWidth() - 2 * quiet) / (float) n;
    g.setColour (bg);
    for (int y = 0; y < n; ++y)
        for (int x = 0; x < n; ++x)
            if (bits[(size_t) (y * n + x)])
                g.fillRect (r.getX() + quiet + (float) x * cell, r.getY() + quiet + (float) y * cell, cell + 0.25f, cell + 0.25f);
}

// =================================================================== MapView
void MapView::computeTransform()
{
    lay = proc.isActiveRoom() || proc.role() == ARSProcessor::roleRoom ? proc.getLayout() : Registry::get().getLayout();
    auto b = getLocalBounds().toFloat().reduced (28, 22);
    const float w = lay->xMax - lay->xMin, h = lay->yMax - lay->yMin;
    sc = juce::jmin (b.getWidth() / w, b.getHeight() / h);
    ox = b.getX() + (b.getWidth() - sc * w) * 0.5f;
    oy = b.getY() + (b.getHeight() - sc * h) * 0.5f;
}

juce::Point<float> MapView::toScreen (float x, float y) const { return { ox + (x - lay->xMin) * sc, oy + (lay->yMax - y) * sc }; }
juce::Point<float> MapView::toWorld (juce::Point<float> p) const { return { lay->xMin + (p.x - ox) / sc, lay->yMax - (p.y - oy) / sc }; }

void MapView::paint (juce::Graphics& g)
{
    computeTransform();
    auto& reg = Registry::get();
    g.fillAll (bg);
    const auto tl = toScreen (lay->xMin, lay->yMax), br = toScreen (lay->xMax, lay->yMin);
    const juce::Rectangle<float> roomR (tl, br);

    // room frame, corner brackets, metre rulers
    g.setColour (dim);
    g.drawRect (roomR, 1.0f);
    g.setColour (fg);
    for (auto [cx, cy, dx, dy] : { std::tuple<float, float, float, float> { tl.x, tl.y, 1, 1 }, { br.x, tl.y, -1, 1 }, { tl.x, br.y, 1, -1 }, { br.x, br.y, -1, -1 } })
    {
        g.drawLine (cx, cy, cx + dx * 14, cy, 1.5f);
        g.drawLine (cx, cy, cx, cy + dy * 14, 1.5f);
    }
    g.setColour (dim);
    for (int x = (int) std::ceil (lay->xMin); x <= (int) std::floor (lay->xMax); ++x)
    {
        const float sx = toScreen ((float) x, 0).x, len = x % 5 == 0 ? 12.0f : 6.0f;
        g.drawLine (sx, tl.y, sx, tl.y + len, 1.0f);
        g.drawLine (sx, br.y, sx, br.y - len, 1.0f);
    }
    for (int y = (int) std::ceil (lay->yMin); y <= (int) std::floor (lay->yMax); ++y)
    {
        const float sy = toScreen (0, (float) y).y, len = y % 5 == 0 ? 12.0f : 6.0f;
        g.drawLine (tl.x, sy, tl.x + len, sy, 1.0f);
        g.drawLine (br.x, sy, br.x - len, sy, 1.0f);
    }
    g.setFont (font (10.0f, true, 0.6f));
    g.drawText ("STAGE", juce::Rectangle<float> (tl.x, tl.y + 14, roomR.getWidth(), 14), juce::Justification::centred);

    g.saveState();
    g.reduceClipRegion (roomR.toNearestInt());

    // floor grid: 1 m, stronger every 5 m
    for (int x = (int) std::ceil (lay->xMin); x <= (int) std::floor (lay->xMax); ++x)
    {
        g.setColour (x % 5 == 0 ? faint.brighter (0.25f) : faint);
        g.drawVerticalLine ((int) toScreen ((float) x, 0).x, tl.y, br.y);
    }
    for (int y = (int) std::ceil (lay->yMin); y <= (int) std::floor (lay->yMax); ++y)
    {
        g.setColour (y % 5 == 0 ? faint.brighter (0.25f) : faint);
        g.drawHorizontalLine ((int) toScreen (0, (float) y).y, tl.x, br.x);
    }

    // distance-law rings around the audience centre
    {
        const float law = reg.dlaw.load(), ref = reg.dref.load(), curve = reg.dcurve.load();
        if (law > 0.05f)
        {
            const auto c = toScreen (0, 0);
            for (float L : { 0.0f, -12.0f, -24.0f })
            {
                float lo = 0.05f, hi = 60.0f;
                for (int it = 0; it < 40; ++it) { const float mid = 0.5f * (lo + hi); (RoomEngine::distanceGainDb (mid, law, ref, curve) > L ? lo : hi) = mid; }
                const float r = 0.5f * (lo + hi) * sc;
                g.setColour (dim.withAlpha (L == 0.0f ? 0.9f : 0.55f));
                g.drawEllipse (c.x - r, c.y - r, 2 * r, 2 * r, 0.8f);
                g.setFont (font (9.0f, false, 0.05f));
                g.drawText (juce::String ((int) L) + " dB", juce::Rectangle<float> (c.x + r * 0.7071f + 3, c.y - r * 0.7071f - 13, 50, 12), juce::Justification::left);
            }
        }
    }
    // seats
    g.setColour (dim);
    for (auto& s : lay->seats)
    {
        auto p = toScreen (s.x, s.y);
        g.drawLine (p.x - 3, p.y, p.x + 3, p.y, 1.0f);
        g.drawLine (p.x, p.y - 3, p.x, p.y + 3, 1.0f);
    }
    g.restoreState();

    const float lx = reg.lx.load(), ly = reg.ly.load(), yaw = juce::degreesToRadians (reg.lyaw.load()), focus = reg.lfocus.load();
    const auto lp = toScreen (lx, ly);
    const bool room = reg.hasRoom();

    const bool directMon = reg.direct.load();
    // signal lines: listener <- active speakers (or, in direct monitoring, <- sounding sources)
    if (room && directMon)
    {
        Registry::Lock lk (reg);
        for (auto& s : reg.slots)
        {
            if (s.active.load() == 0) continue;
            const float lv = levelNorm (s.level.load());
            if (lv < 0.4f) continue;
            g.setColour (accent.withAlpha (juce::jmap (lv, 0.4f, 1.0f, 0.35f, 1.0f)));
            g.drawLine (juce::Line<float> (toScreen (s.x.load(), s.y.load()), lp), 1.2f);
        }
    }
    if (room && ! directMon)
        for (size_t i = 0; i < lay->speakers.size() && i < 64; ++i)
        {
            const float lv = levelNorm (reg.speakerLevel[i].load());
            if (lv < 0.5f) continue;
            g.setColour (accent.withAlpha (juce::jmap (lv, 0.5f, 1.0f, 0.35f, 1.0f)));
            g.drawLine (juce::Line<float> (toScreen (lay->speakers[i].x, lay->speakers[i].y), lp), 1.2f);
        }

    // speakers: cabinet + woofer, filled orange while sounding
    for (size_t i = 0; i < lay->speakers.size(); ++i)
    {
        const auto& s = lay->speakers[i];
        const auto p = toScreen (s.x, s.y);
        const float lv = i < 64 ? levelNorm (reg.speakerLevel[i].load()) : 0.0f;
        const juce::Rectangle<float> cab (p.x - 8, p.y - 11, 16, 22);
        if (room && ! directMon && lv > 0.5f)
        {
            g.setColour (accent.withAlpha (juce::jmap (lv, 0.5f, 1.0f, 0.35f, 1.0f)));
            g.fillRect (cab);
        }
        g.setColour (fg);
        g.drawRect (cab, 1.2f);
        g.drawEllipse (p.x - 4.2f, p.y - 1.0f, 8.4f, 8.4f, 1.0f);
        g.drawEllipse (p.x - 1.8f, p.y - 8.0f, 3.6f, 3.6f, 0.8f);
        g.setFont (font (10.0f, true, 0.05f));
        g.drawText (juce::String (s.ch).paddedLeft ('0', 2), juce::Rectangle<float> (p.x - 15, p.y + 13, 30, 13), juce::Justification::centred);
    }

    // sources: circle + crosshair, spread halo, name in caps
    {
        Registry::Lock lk (reg);
        for (int i = 0; i < Registry::kMaxSources; ++i)
        {
            auto& s = reg.slots[i];
            if (s.active.load() == 0) continue;
            const auto p = toScreen (s.x.load(), s.y.load());
            const float lv = levelNorm (s.level.load());
            if (s.kind.load() == 1)   // a voice of Scatter / Ring: a particle, brighter while it sounds
            {
                if (lv < 0.05f) continue;
                const float r = 1.5f + 3.5f * lv;
                g.setColour (accent.withAlpha (0.35f + 0.65f * lv));
                g.fillEllipse (p.x - r, p.y - r, 2 * r, 2 * r);
                continue;
            }
            const bool mine = i == proc.slotIndex();
            const auto col = mine ? accent : fg;
            const float sr = s.spread.load() * sc;
            g.setColour (col.withAlpha (0.35f));
            for (int k = 0; k < 48; k += 2)   // dotted spread halo
            {
                const float a0 = juce::MathConstants<float>::twoPi * (float) k / 48.0f, a1 = juce::MathConstants<float>::twoPi * (float) (k + 1) / 48.0f;
                g.drawLine (p.x + sr * std::cos (a0), p.y + sr * std::sin (a0), p.x + sr * std::cos (a1), p.y + sr * std::sin (a1), 0.8f);
            }
            const float r = 6.0f + 8.0f * lv;
            g.setColour (col);
            g.drawEllipse (p.x - r, p.y - r, 2 * r, 2 * r, 1.2f);
            g.drawLine (p.x - r - 5, p.y, p.x + r + 5, p.y, 0.7f);
            g.drawLine (p.x, p.y - r - 5, p.x, p.y + r + 5, 0.7f);
            g.setFont (font (9.5f, true, 0.1f));
            const auto nm = s.getName().toUpperCase();
            const float tw = juce::GlyphArrangement::getStringWidth (g.getCurrentFont(), nm);
            if (p.x + r + 7 + tw > (float) getWidth() - 8)
                g.drawText (nm, juce::Rectangle<float> (p.x - r - 7 - tw, p.y - 14, tw, 12), juce::Justification::right);
            else
                g.drawText (nm, juce::Rectangle<float> (p.x + r + 7, p.y - 14, tw + 4, 12), juce::Justification::left);
        }
    }

    // listener: head, nose, dashed view cone (narrows with focus)
    if (room)
    {
        const float fx = -std::sin (yaw), fy = std::cos (yaw);
        const float half = juce::jmap (focus, 0.55f, 0.18f);
        g.setColour (accent);
        for (float a : { -half, half })
            dashed (g, lp, { lp.x - std::sin (yaw + a) * 130.0f, lp.y - std::cos (yaw + a) * 130.0f }, 4.0f, 3.0f, 0.9f);
        g.setColour (bg);
        g.fillEllipse (lp.x - 11, lp.y - 11, 22, 22);
        g.setColour (accent);
        g.drawEllipse (lp.x - 11, lp.y - 11, 22, 22, 1.5f);
        g.drawLine (lp.x, lp.y, lp.x + fx * 19, lp.y - fy * 19, 2.0f);
        g.setFont (font (9.5f, true, 0.1f));
        auto num = [] (float v, int d) { auto t = juce::String (v, d); return t.startsWith ("-") && t.getFloatValue() == 0.0f ? t.substring (1) : t; };
        g.drawText ("YOU  " + num (lx, 1) + "  " + num (ly, 1) + "  " + num (juce::radiansToDegrees (yaw), 0) + juce::String::fromUTF8 ("\xc2\xb0"),
                    juce::Rectangle<float> (lp.x + 16, lp.y + 14, 200, 12), juce::Justification::left);
    }
    else
    {
        g.setColour (accent);
        g.setFont (font (11.0f, true, 0.1f));
        g.drawText ("NO ROOM YET - ADD CHOROCHRONOS ROOM TO THE MASTER TRACK", getLocalBounds().removeFromBottom (30), juce::Justification::centred);
    }
}

int MapView::sourceAt (juce::Point<float> sp) const
{
    auto& reg = Registry::get();
    int best = -1;
    float bestD = 18.0f;
    for (int i = 0; i < Registry::kMaxSources; ++i)
    {
        auto& s = reg.slots[i];
        if (s.active.load() == 0 || s.kind.load() != 0) continue;
        const float d = toScreen (s.x.load(), s.y.load()).getDistanceFrom (sp);
        if (d < bestD) { bestD = d; best = i; }
    }
    return best;
}

void MapView::gesture (int slot, bool begin)
{
    for (auto id : { "x", "y" }) Registry::get().sourceGesture (slot, id, begin);
}

void MapView::setSourceXY (int slot, float x, float y)
{
    Registry::get().setSourceParam (slot, "x", x);
    Registry::get().setSourceParam (slot, "y", y);
}

void MapView::setParam (const juce::String& id, float v)
{
    if (auto* prm = proc.apvts.getParameter (id)) prm->setValueNotifyingHost (prm->convertTo0to1 (v));
}

void MapView::faceToward (juce::Point<float> w)
{
    auto& reg = Registry::get();
    const float dx = w.x - reg.lx.load(), dy = w.y - reg.ly.load();
    if (std::abs (dx) + std::abs (dy) < 0.01f) return;
    setParam ("yaw", juce::radiansToDegrees (std::atan2 (-dx, dy)));
}

void MapView::mouseDown (const juce::MouseEvent& e)
{
    computeTransform();
    const bool isRoom = proc.role() == ARSProcessor::roleRoom;
    dragSlot = sourceAt (e.position);
    if (isRoom && (e.mods.isRightButtonDown() || e.mods.isAltDown()))
    {
        drag = rotate;
        if (auto* prm = proc.apvts.getParameter ("yaw")) prm->beginChangeGesture();
        faceToward (toWorld (e.position));
    }
    else if (dragSlot >= 0)
    {
        drag = source;
        gesture (dragSlot, true);
    }
    else if (isRoom)
    {
        drag = listener;
        for (auto id : { "lx", "ly" })
            if (auto* prm = proc.apvts.getParameter (id)) prm->beginChangeGesture();
        auto w = toWorld (e.position);
        setParam ("lx", w.x);
        setParam ("ly", w.y);
    }
    else if (proc.slotIndex() >= 0)
    {
        drag = source;
        dragSlot = proc.slotIndex();
        gesture (dragSlot, true);
        auto w = toWorld (e.position);
        setSourceXY (dragSlot, w.x, w.y);
    }
}

void MapView::mouseDrag (const juce::MouseEvent& e)
{
    auto w = toWorld (e.position);
    if (drag == source && dragSlot >= 0) setSourceXY (dragSlot, w.x, w.y);
    else if (drag == listener) { setParam ("lx", w.x); setParam ("ly", w.y); }
    else if (drag == rotate) faceToward (w);
}

void MapView::mouseUp (const juce::MouseEvent&)
{
    if (drag == source && dragSlot >= 0) gesture (dragSlot, false);
    if (drag == listener)
        for (auto id : { "lx", "ly" })
            if (auto* prm = proc.apvts.getParameter (id)) prm->endChangeGesture();
    if (drag == rotate)
        if (auto* prm = proc.apvts.getParameter ("yaw")) prm->endChangeGesture();
    drag = none;
    dragSlot = -1;
}

void MapView::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (proc.role() != ARSProcessor::roleRoom) return;
    computeTransform();
    for (auto& s : lay->speakers)
        if (toScreen (s.x, s.y).getDistanceFrom (e.position) < 20) { faceToward ({ s.x, s.y }); return; }
}

void MapView::mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails& w)
{
    if (proc.role() != ARSProcessor::roleRoom) return;
    if (auto* prm = proc.apvts.getParameter ("yaw"))
    {
        float v = prm->convertFrom0to1 (prm->getValue()) + w.deltaY * 30.0f;
        while (v > 180) v -= 360;
        while (v < -180) v += 360;
        prm->setValueNotifyingHost (prm->convertTo0to1 (v));
    }
}

// =================================================================== Editor
void ARSEditor::addSlider (const juce::String& id, const juce::String& label)
{
    LabeledSlider ls;
    ls.id = id;
    ls.label = std::make_unique<juce::Label> (id, label);
    ls.slider = std::make_unique<juce::Slider> (juce::Slider::LinearHorizontal, juce::Slider::TextBoxRight);
    ls.slider->setTextBoxStyle (juce::Slider::TextBoxRight, false, 72, 20);
    ls.slider->setMouseDragSensitivity (300);
    ls.att = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (proc.apvts, id, *ls.slider);
    if (auto* prm = dynamic_cast<juce::RangedAudioParameter*> (proc.apvts.getParameter (id)))
    {
        const auto unit = prm->getLabel();
        ls.slider->textFromValueFunction = [prm, unit] (double v)
        {
            auto t = prm->getText (prm->convertTo0to1 ((float) v), 12);
            if (t == "-0.00" || t == "-0.0") t = t.substring (1);
            return unit.isEmpty() ? t : t + " " + unit;
        };
        ls.slider->updateText();
    }
    addAndMakeVisible (*ls.label);
    addAndMakeVisible (*ls.slider);
    sliders.push_back (std::move (ls));
}

ARSEditor::ARSEditor (ARSProcessor& p) : AudioProcessorEditor (p), proc (p), map (p)
{
    setLookAndFeel (&look);
    addAndMakeVisible (map);
    addAndMakeVisible (qr);

    roleBox.addItemList ({ "SOURCE", "ROOM (MASTER)" }, 1);
    roleAtt = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (proc.apvts, "role", roleBox);
    if (! ARSProcessor::roleMenuHidden()) addAndMakeVisible (roleBox);

    addSlider ("x", "X");
    addSlider ("y", "Y");
    addSlider ("spread", "SPREAD");
    addSlider ("rolloff", "ROLLOFF");
    addSlider ("gain", "GAIN");
    addSlider ("lx", "X");
    addSlider ("ly", "Y");
    addSlider ("yaw", "HEAD");
    addSlider ("focus", "FOCUS");
    addSlider ("rear", "FRONT/BACK");
    addSlider ("refl", "REFLECTIONS");
    addSlider ("room", "LATE REVERB");
    addSlider ("dlaw", "LAW");
    addSlider ("dref", "NEAR");
    addSlider ("dcurve", "CURVE");
    addSlider ("level", "WET");
    addSlider ("dry", "DRY");

    juce::StringArray modes;
    for (auto m : proc.apvts.getParameter ("mode")->getAllValueStrings()) modes.add (m.toUpperCase());
    modeBox.addItemList (modes, 1);
    modeAtt = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (proc.apvts, "mode", modeBox);
    addAndMakeVisible (modeBox);

    monitorBox.addItemList ({ "SPEAKERS", "DIRECT", "AMBISONICS" }, 1);
    monitorAtt = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (proc.apvts, "monitor", monitorBox);
    monitorBox.setTooltip ("Headphones: the speaker array as it would sound in the venue, the sources directly, or the Ambisonics version decoded binaurally");
    addAndMakeVisible (monitorBox);
    ambiBox.addItemList ({ "OFF", "1ST ORDER - 4 CH", "2ND ORDER - 9 CH", "3RD ORDER - 16 CH", "4TH ORDER - 25 CH", "5TH ORDER - 36 CH", "6TH ORDER - 49 CH", "7TH ORDER - 64 CH" }, 1);
    ambiAtt = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (proc.apvts, "ambiorder", ambiBox);
    ambiBox.setTooltip ("Also render an AmbiX (ACN / SN3D) version: recorded next to the speaker feeds, and heard with Monitor = Ambisonics");
    addAndMakeVisible (ambiBox);
    ambiLabel.setText ("AMBISONICS", juce::dontSendNotification);
    addAndMakeVisible (ambiLabel);
    addAndMakeVisible (monitorLabel);

    seatBox.setTextWhenNothingSelected ("JUMP TO SEAT");
    seatBox.onChange = [this]
    {
        const int i = seatBox.getSelectedItemIndex();
        auto lay = proc.getLayout();
        if (i < 0 || lay == nullptr || i >= (int) lay->seats.size()) return;
        const auto& s = lay->seats[(size_t) i];
        for (auto [id, v] : { std::pair<const char*, float> { "lx", s.x }, { "ly", s.y }, { "yaw", s.yaw } })
            if (auto* prm = proc.apvts.getParameter (id)) prm->setValueNotifyingHost (prm->convertTo0to1 (v));
        seatBox.setSelectedItemIndex (-1, juce::dontSendNotification);
    };
    addAndMakeVisible (seatBox);
    addAndMakeVisible (seatLabel);

    recBtn.getProperties().set ("accent", true);
    recBtn.onClick = [this]
    {
        if (proc.recorder.isRecording()) { proc.stopRecording(); return; }
        if (! proc.startRecording())
            info.setText ("COULD NOT START RECORDING", juce::dontSendNotification);
    };
    layoutBtn.onClick = [this]
    {
        juce::PopupMenu m;
        m.addItem (1, "Open layout editor (browser)");
        m.addItem (2, "Load layout file...");
        m.addItem (3, "Show saved layouts");
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&layoutBtn), [this] (int r)
        {
            if (r == 1)
            {
                const auto url = proc.openLayoutEditor();
                if (url.isEmpty()) juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Layout editor", "Could not start the editor (ports 8490-8499 are busy).");
                else juce::URL (url).launchInDefaultBrowser();
            }
            else if (r == 2) loadLayoutFromFile();
            else if (r == 3) { proc.layoutsDir().createDirectory(); proc.layoutsDir().startAsProcess(); }
        });
    };
    hpEqBtn.onClick = [this]
    {
        chooser = std::make_unique<juce::FileChooser> ("AutoEQ profile for your headphones (ParametricEQ.txt)", juce::File(), "*.txt");
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [this] (const juce::FileChooser& fc)
        {
            juce::String err;
            if (fc.getResult().existsAsFile() && ! proc.loadHeadphoneEqFile (fc.getResult(), err))
                juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Headphone EQ", err);
        });
    };
    hrtfBtn.onClick = [this]
    {
        chooser = std::make_unique<juce::FileChooser> ("HRTF: a SOFA file (SimpleFreeFieldHRIR) or .arshrtf", juce::File(), "*.sofa;*.arshrtf");
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [this] (const juce::FileChooser& fc)
        {
            juce::String err;
            if (fc.getResult().existsAsFile() && ! proc.loadHrtfFile (fc.getResult(), err))
                juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "HRTF", err);
        });
    };
    recentreBtn.onClick = [this] { proc.recentreTracker(); };
    revealBtn.onClick = [this] { proc.renderDir().createDirectory(); proc.renderDir().revealToUser(); };
    for (auto* b : { &recBtn, &revealBtn, &layoutBtn, &hrtfBtn, &hpEqBtn, &recentreBtn }) addAndMakeVisible (*b);

    dfeAtt = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (proc.apvts, "dfe", dfeTgl);
    hpEqAtt = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (proc.apvts, "hpeq", hpEqTgl);
    trackAtt = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (proc.apvts, "track", trackTgl);
    splitAtt = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (proc.apvts, "recsplit", splitTgl);
    splitTgl.setTooltip ("On: one mono WAV per speaker in a take folder. Off: one multichannel WAV.");
    for (auto* t : { &dfeTgl, &hpEqTgl, &trackTgl, &splitTgl }) addAndMakeVisible (*t);

    // live coding
    scriptDoc.replaceAllContent (proc.getScript());
    scriptDoc.clearUndoHistory();
    scriptEditor = std::make_unique<ScriptEditor> (scriptDoc, &tokeniser);
    scriptEditor->setFont (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 13.0f, juce::Font::plain));
    scriptEditor->setColourScheme (codeScheme());
    scriptEditor->setColour (juce::CodeEditorComponent::backgroundColourId, bg);
    scriptEditor->setColour (juce::CodeEditorComponent::defaultTextColourId, fg);
    scriptEditor->setColour (juce::CodeEditorComponent::lineNumberBackgroundId, bg);
    scriptEditor->setColour (juce::CodeEditorComponent::lineNumberTextId, dim);
    scriptEditor->setColour (juce::CodeEditorComponent::highlightColourId, accent.withAlpha (0.25f));
    scriptEditor->setColour (juce::CaretComponent::caretColourId, accent);
    scriptEditor->setTabSize (2, true);
    scriptEditor->onRun = [this] { runScript(); };
    addAndMakeVisible (*scriptEditor);
    runBtn.getProperties().set ("accent", true);
    runBtn.onClick = [this] { runScript(); };
    exampleBtn.onClick = [this] { scriptDoc.replaceAllContent (MotionScript::defaultCode()); runScript(); };
    scriptAtt = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (proc.apvts, "script", scriptTgl);
    scriptStatus.setFont (font (10.5f, true, 0.08f));
    scriptStatus.setJustificationType (juce::Justification::centredLeft);
    for (juce::Component* c : { (juce::Component*) &runBtn, (juce::Component*) &exampleBtn, (juce::Component*) &scriptTgl, (juce::Component*) &scriptStatus })
        addAndMakeVisible (*c);

    // updates
    versionBtn.setButtonText ("v" + Updater::currentVersion());
    versionBtn.getProperties().set ("flat", true);
    versionBtn.setTooltip ("Check for updates");
    versionBtn.onClick = [] { Updater::get().checkNow(); };
    updBtn.getProperties().set ("accent", true);
    updBtn.onClick = [] { Updater::get().install(); };
    laterBtn.onClick = [] { Updater::get().later(); };
    skipBtn.onClick = [] { Updater::get().skip(); };
    updLabel.setFont (font (11.0f, true, 0.12f));
    updLabel.setJustificationType (juce::Justification::centredLeft);
    autoUpdTgl.setToggleState (Updater::get().autoCheck(), juce::dontSendNotification);
    autoUpdTgl.onClick = [this] { Updater::get().setAutoCheck (autoUpdTgl.getToggleState()); };
    for (juce::Component* c : { (juce::Component*) &versionBtn, (juce::Component*) &updBtn, (juce::Component*) &laterBtn,
                                (juce::Component*) &skipBtn, (juce::Component*) &updLabel, (juce::Component*) &autoUpdTgl })
        addAndMakeVisible (*c);
    Updater::get().checkIfDue();

    info.setColour (juce::Label::textColourId, dim);
    info.setJustificationType (juce::Justification::topLeft);
    info.setFont (font (10.0f, false, 0.04f));
    addAndMakeVisible (info);

    setResizable (true, true);
    setResizeLimits (900, 850, 2000, 1400);
    setSize (1120, 952);
    updateVisibility();
    startTimerHz (30);
}

ARSEditor::~ARSEditor()
{
    stopTimer();
    setLookAndFeel (nullptr);
}

void ARSEditor::updateVisibility()
{
    const bool room = proc.role() == ARSProcessor::roleRoom;
    for (auto& s : sliders)
    {
        const bool vis = room ? kRoomIds.contains (s.id) : kSourceIds.contains (s.id);
        s.label->setVisible (vis);
        s.slider->setVisible (vis);
    }
    for (juce::Component* c : { (juce::Component*) &modeBox, (juce::Component*) &seatBox, (juce::Component*) &seatLabel,
                                (juce::Component*) &monitorBox, (juce::Component*) &monitorLabel, (juce::Component*) &ambiBox, (juce::Component*) &ambiLabel, (juce::Component*) &recBtn,
                                (juce::Component*) &layoutBtn, (juce::Component*) &hrtfBtn, (juce::Component*) &revealBtn,
                                (juce::Component*) &hpEqBtn, (juce::Component*) &recentreBtn, (juce::Component*) &dfeTgl,
                                (juce::Component*) &hpEqTgl, (juce::Component*) &trackTgl, (juce::Component*) &splitTgl, (juce::Component*) &autoUpdTgl, (juce::Component*) &qr })
        c->setVisible (room);
    for (juce::Component* c : { (juce::Component*) scriptEditor.get(), (juce::Component*) &runBtn, (juce::Component*) &exampleBtn,
                                (juce::Component*) &scriptTgl, (juce::Component*) &scriptStatus })
        c->setVisible (! room);
    seatBox.clear (juce::dontSendNotification);
    if (auto lay = proc.getLayout())
        for (size_t i = 0; i < lay->seats.size(); ++i) seatBox.addItem (lay->seats[i].name.toUpperCase(), (int) i + 1);
    resized();
    repaint();
}

void ARSEditor::runScript()
{
    auto r = proc.setScript (scriptDoc.getAllContent());
    scriptStatus.setText (r.wasOk() ? juce::String ("OK - RUNNING") : r.getErrorMessage(), juce::dontSendNotification);
}

void ARSEditor::refreshUpdateBanner()
{
    using S = Updater::State;
    auto& u = Updater::get();
    const auto s = u.state();
    juce::String text;
    bool showUpd = false, showLater = false, showSkip = false;
    switch (s)
    {
        case S::checking:    text = "CHECKING FOR UPDATES"; break;
        case S::upToDate:    text = "UP TO DATE (V" + Updater::currentVersion() + ")"; showLater = true; break;
        case S::available:   text = "UPDATE V" + u.latestVersion() + " AVAILABLE"; showUpd = showLater = showSkip = true; break;
        case S::downloading: text = "UPDATING TO V" + u.latestVersion() + "  " + juce::String (juce::roundToInt (u.progress() * 100)) + "%"; break;
        case S::installed:   text = "UPDATED TO V" + u.latestVersion() + " - RESTART YOUR DAW TO LOAD IT"; break;
        case S::failed:      text = "UPDATE: " + u.message().toUpperCase(); showLater = true; break;
        case S::idle:        break;
    }
    updLabel.setText (text, juce::dontSendNotification);
    updLabel.setColour (juce::Label::textColourId, s == S::failed ? juce::Colour (0xffff4d4d) : (s == S::available || s == S::installed) ? accent : dim);
    laterBtn.setButtonText (s == S::available ? "Later" : "OK");
    updBtn.setVisible (showUpd);
    laterBtn.setVisible (showLater);
    skipBtn.setVisible (showSkip);
    const bool vis = s != S::idle;
    updLabel.setVisible (vis);
    if (vis != bannerVisible) { bannerVisible = vis; resized(); repaint(); }
}

void ARSEditor::timerCallback()
{
    refreshUpdateBanner();
    if ((int) proc.role() != lastRole) { lastRole = (int) proc.role(); updateVisibility(); }
    if (proc.layoutVersion() != lastLayoutVer) { lastLayoutVer = proc.layoutVersion(); updateVisibility(); repaint(); }
    map.repaint();
    const bool room = proc.role() == ARSProcessor::roleRoom;
    if (! room)
    {
        const auto err = proc.scriptError();
        scriptStatus.setText (err.isNotEmpty() ? "ERROR: " + err : proc.scriptRunning() ? juce::String ("SCRIPT RUNNING")
                                                                                       : juce::String ("SCRIPT OFF - CMD+ENTER TO RUN"),
                              juce::dontSendNotification);
        scriptStatus.setColour (juce::Label::textColourId, err.isNotEmpty() ? juce::Colour (0xffff4d4d) : proc.scriptRunning() ? accent : dim);
    }

    juce::String s;
    if (room)
    {
        if (! proc.isActiveRoom()) s << "ANOTHER ROOM IS ACTIVE - THIS ONE PASSES AUDIO THROUGH\n";
        juce::String hrtf, hp, dsp;
        for (auto line : juce::StringArray::fromLines (proc.statusText()))
        {
            if (line.startsWith ("HRTF: ")) hrtf = line.fromFirstOccurrenceOf ("HRTF: ", false, false).upToFirstOccurrenceOf (" (", false, false).upToFirstOccurrenceOf ("  [", false, false);
            else if (line.startsWith ("Headphone EQ: ")) hp = line.fromFirstOccurrenceOf (": ", false, false).upToFirstOccurrenceOf (" (", false, false);
            else if (line.startsWith ("DSP")) dsp = juce::String (juce::roundToInt (line.retainCharacters ("0123456789.").getFloatValue())) + "%";
        }
        const juce::String dot = juce::String::fromUTF8 ("  \xc2\xb7  ");
        s << ("HRTF " + hrtf + dot + "HP EQ " + (hp.isEmpty() ? juce::String ("none") : hp)).toUpperCase() << "\n"
          << "DSP " << dsp << dot << (Registry::get().mixLinkActive() ? "LIVE MIXER LINK ON" : "LIVE MIXER LINK OFF");
        if (proc.recorder.isRecording())
            s << "\nREC " << juce::String (proc.recorder.seconds(), 1) << " S  " << proc.recorder.file().getFileName().toUpperCase();
        {
            const int order = (int) proc.apvts.getRawParameterValue ("ambiorder")->load();
            const auto what = "Rec " + juce::String ((int) proc.getLayout()->speakers.size()) + "ch" + (order > 0 ? " + HOA" + juce::String (order) : juce::String());
            recBtn.setButtonText (proc.recorder.isRecording() ? "Stop rec" : what);
        }
        recBtn.setToggleState (proc.recorder.isRecording(), juce::dontSendNotification);

        const auto url = proc.phoneUrl();
        qr.setUrl (url);
        const juce::String st = proc.trackerReceiving() ? "TRACKING" : url.isNotEmpty() ? "WAITING FOR PHONE" : "SERVER OFF";
        if (url != phoneUrl || st != phoneState) { phoneUrl = url; phoneState = st; repaint (phoneText); }
    }
    else
    {
        s << (proc.slotIndex() >= 0 ? "SOURCE SLOT " + juce::String (proc.slotIndex() + 1) : juce::String ("NO FREE SLOT")) << "\n";
        if (! Registry::get().hasRoom()) s << "NO ROOM FOUND - ADD CHOROCHRONOS ROOM TO THE MASTER TRACK\n";
        if (! ARSProcessor::roleMenuHidden()) s << "LEGACY PLUGIN - FOR NEW WORK USE CHOROCHRONOS SOURCE / ROOM\n";
        s << "THIS TRACK IS HEARD THROUGH THE ROOM ON THE MASTER.\nDRAG THE DOT OR WRITE A MOTION SCRIPT.";
    }
    info.setText (s, juce::dontSendNotification);
}

void ARSEditor::paint (juce::Graphics& g)
{
    g.fillAll (bg);
    const bool room = proc.role() == ARSProcessor::roleRoom;

    // header
    g.setColour (fg);
    g.setFont (font (20.0f, false, 0.32f));
    g.drawText ("CHOROCHRONOS", 24, 12, 300, 30, juce::Justification::centredLeft);
    g.setColour (dim);
    g.setFont (font (11.0f, true, 0.22f));
    const auto lay = proc.getLayout();
    const juce::String dot = juce::String::fromUTF8 ("  \xc2\xb7  ");
    const juce::String sub = room ? "ROOM" + dot + juce::String ((int) lay->speakers.size()) + " CH" + dot
                                        + (Registry::get().direct.load() ? "DIRECT MONITOR" : "SPEAKER MONITOR")
                                  : juce::String ("SOURCE");
    if (! bannerVisible)
    {
        const int x0 = versionBtn.getRight() + 18;
        const int x1 = room && modeBox.isVisible() ? modeBox.getX() - 16 : getWidth() - 24 - (roleBox.isVisible() ? 170 : 0);
        g.drawText (sub, x0, 14, juce::jmax (40, x1 - x0), 26, juce::Justification::centredLeft);
    }
    g.drawHorizontalLine (kHeader - 6, 24.0f, (float) getWidth() - 24.0f);

    // panel divider + section titles
    g.drawVerticalLine (panelX - 16, (float) kHeader + 8, (float) getHeight() - 20);
    for (auto& s : sections)
    {
        g.setColour (dim);
        g.setFont (font (10.0f, true, 0.35f));
        const int tw = juce::GlyphArrangement::getStringWidthInt (g.getCurrentFont(), s.title) + 10;
        g.drawText (s.title, s.r.withWidth (tw), juce::Justification::centredLeft);
        g.drawHorizontalLine (s.r.getCentreY(), (float) (s.r.getX() + tw), (float) s.r.getRight());
    }

    // phone block
    if (room && ! phoneText.isEmpty())
    {
        auto t = phoneText;
        g.setColour (fg);
        g.setFont (font (10.5f, true, 0.12f));
        g.drawText ("SCAN FOR HEAD TRACKING", t.removeFromTop (16), juce::Justification::centredLeft);
        g.setColour (dim);
        g.setFont (font (10.0f, false, 0.02f));
        g.drawText (phoneUrl.isNotEmpty() ? phoneUrl : juce::String ("-"), t.removeFromTop (16), juce::Justification::centredLeft);
        t.removeFromTop (6);
        g.setColour (phoneState == "TRACKING" ? accent : dim);
        g.setFont (font (10.0f, true, 0.12f));
        g.drawText (juce::String::fromUTF8 ("\xe2\x97\x8f  ") + phoneState, t.removeFromTop (16), juce::Justification::centredLeft);
    }

    // code panel frame (Source)
    if (! room && ! codeFrame.isEmpty())
    {
        g.setColour (dim);
        g.drawRect (codeFrame.toFloat(), 1.0f);
    }
}

void ARSEditor::resized()
{
    const bool room = proc.role() == ARSProcessor::roleRoom;
    auto r = getLocalBounds();
    panelX = r.getRight() - kPanelW - 20;

    // header controls (right)
    auto header = r.removeFromTop (kHeader).reduced (24, 14);
    if (! ARSProcessor::roleMenuHidden()) { roleBox.setBounds (header.removeFromRight (150)); header.removeFromRight (8); }
    if (room) { modeBox.setBounds (header.removeFromRight (190)); header.removeFromRight (16); }
    header.removeFromLeft (290);                     // title
    versionBtn.setBounds (header.removeFromLeft (60));
    header.removeFromLeft (10);
    if (skipBtn.isVisible()) { skipBtn.setBounds (header.removeFromRight (60)); header.removeFromRight (6); }
    if (laterBtn.isVisible()) { laterBtn.setBounds (header.removeFromRight (64)); header.removeFromRight (6); }
    if (updBtn.isVisible()) { updBtn.setBounds (header.removeFromRight (80)); header.removeFromRight (10); }
    updLabel.setBounds (header);

    auto side = juce::Rectangle<int> (panelX, kHeader + 14, kPanelW, getHeight() - kHeader - 30);
    auto left = juce::Rectangle<int> (0, kHeader, panelX - 24, getHeight() - kHeader);
    sections.clear();
    codeFrame = {};
    phoneText = {};

    if (! room && scriptEditor != nullptr)
    {
        auto code = left.removeFromBottom ((int) ((float) left.getHeight() * 0.46f)).reduced (24, 8);
        auto bar = code.removeFromTop (28);
        runBtn.setBounds (bar.removeFromLeft (84));
        bar.removeFromLeft (8);
        exampleBtn.setBounds (bar.removeFromLeft (84));
        bar.removeFromLeft (14);
        scriptTgl.setBounds (bar.removeFromLeft (190));
        bar.removeFromLeft (8);
        scriptStatus.setBounds (bar);
        code.removeFromTop (8);
        codeFrame = code;
        scriptEditor->setBounds (code.reduced (1));
    }
    map.setBounds (left);

    auto section = [&] (const juce::String& title)
    {
        sections.push_back ({ title, side.removeFromTop (kSectionH) });
        side.removeFromTop (2);
    };
    auto sliderRows = [&] (std::initializer_list<const char*> ids)
    {
        for (auto id : ids)
            for (auto& s : sliders)
                if (s.id == id)
                {
                    auto row = side.removeFromTop (kRow);
                    s.label->setBounds (row.removeFromLeft (98));
                    s.slider->setBounds (row);
                }
        side.removeFromTop (8);
    };

    if (room)
    {
        section ("LISTENER");
        {
            auto row = side.removeFromTop (kRow);
            seatLabel.setBounds (row.removeFromLeft (98));
            seatBox.setBounds (row.reduced (6, 2));
        }
        sliderRows ({ "lx", "ly", "yaw", "focus" });
        section ("PERCEPTION");
        sliderRows ({ "rear", "refl", "room" });
        section ("DISTANCE");
        sliderRows ({ "dlaw", "dref", "dcurve" });
        section ("OUTPUT");
        {
            auto row = side.removeFromTop (kRow);
            monitorLabel.setBounds (row.removeFromLeft (98));
            monitorBox.setBounds (row.reduced (6, 2));
            auto row2 = side.removeFromTop (kRow);
            ambiLabel.setBounds (row2.removeFromLeft (98));
            ambiBox.setBounds (row2.reduced (6, 2));
        }
        sliderRows ({ "level", "dry" });

        auto grid = [&] (juce::TextButton& a, juce::TextButton& b)
        {
            auto row = side.removeFromTop (26);
            a.setBounds (row.removeFromLeft (row.getWidth() / 2 - 4));
            row.removeFromLeft (8);
            b.setBounds (row);
            side.removeFromTop (6);
        };
        grid (recBtn, revealBtn);
        grid (layoutBtn, hrtfBtn);
        grid (hpEqBtn, recentreBtn);
        {
            auto row = side.removeFromTop (20);
            dfeTgl.setBounds (row.removeFromLeft (row.getWidth() / 2));
            hpEqTgl.setBounds (row);
            auto row2 = side.removeFromTop (20);
            trackTgl.setBounds (row2.removeFromLeft (row2.getWidth() / 2));
            splitTgl.setBounds (row2);
            autoUpdTgl.setBounds (side.removeFromTop (20).removeFromLeft (kPanelW / 2));
        }
        side.removeFromTop (10);
        section ("PHONE");
        auto ph = side.removeFromTop (96);
        qr.setBounds (ph.removeFromLeft (92).withHeight (92));
        ph.removeFromLeft (14);
        phoneText = ph.withTrimmedTop (6);
        side.removeFromTop (6);
        info.setBounds (side);
    }
    else
    {
        section ("SOURCE");
        sliderRows ({ "x", "y", "spread", "rolloff", "gain" });
        info.setBounds (side.removeFromTop (110));
    }
}

void ARSEditor::loadLayoutFromFile()
{
    chooser = std::make_unique<juce::FileChooser> ("Speaker layout (JSON)", proc.layoutsDir(), "*.json");
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [this] (const juce::FileChooser& fc)
    {
        juce::String err;
        if (fc.getResult().existsAsFile() && ! proc.loadLayoutFile (fc.getResult(), err))
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Layout", err);
        updateVisibility();
    });
}
