#include "PluginEditor.h"
#include "RoomEngine.h"
#include "qrcodegen.hpp"

namespace
{
const juce::Colour bg (0xff141518), panel (0xff1c1d22), roomCol (0xff22242a), grid (0xff2c2f36), txt (0xffcfd2d8),
    dim (0xff7a7f8a), listenerCol (0xff78aaff), accent (0xffffc84a);
const juce::StringArray kSourceIds { "x", "y", "spread", "rolloff", "gain" };
const juce::StringArray kRoomIds { "lx", "ly", "yaw", "focus", "rear", "refl", "room", "dlaw", "dref", "dcurve", "level", "dry" };
}

// =================================================================== MapView
void MapView::computeTransform()
{
    lay = proc.isActiveRoom() || proc.role() == ARSProcessor::roleRoom ? proc.getLayout() : Registry::get().getLayout();
    auto b = getLocalBounds().toFloat().reduced (16);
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
    auto tl = toScreen (lay->xMin, lay->yMax), br = toScreen (lay->xMax, lay->yMin);
    g.setColour (roomCol);
    g.fillRect (juce::Rectangle<float> (tl, br));
    g.setColour (grid);
    for (int x = (int) std::ceil (lay->xMin); x <= (int) std::floor (lay->xMax); ++x)
        g.drawVerticalLine ((int) toScreen ((float) x, 0).x, tl.y, br.y);
    for (int y = (int) std::ceil (lay->yMin); y <= (int) std::floor (lay->yMax); ++y)
        g.drawHorizontalLine ((int) toScreen (0, (float) y).y, tl.x, br.x);
    g.setColour (dim);
    g.setFont (juce::FontOptions (12.0f));
    g.drawText (juce::String::fromUTF8 ("1 m grid   \xe2\x86\x91 FRONT   ") + lay->name, juce::Rectangle<float> (tl.x + 6, tl.y + 4, 500, 16),
                juce::Justification::left);

    // distance-law level rings around the audience centre
    {
        const float law = Registry::get().dlaw.load(), ref = Registry::get().dref.load(), curve = Registry::get().dcurve.load();
        if (law > 0.05f)
        {
            const auto c = toScreen (0, 0);
            const float levels[] = { 0.0f, -6.0f, -12.0f, -24.0f };
            for (float L : levels)
            {
                // invert the law: find distance where level == L
                float lo = 0.05f, hi = 60.0f;
                for (int it = 0; it < 40; ++it) { const float mid = 0.5f * (lo + hi); (RoomEngine::distanceGainDb (mid, law, ref, curve) > L ? lo : hi) = mid; }
                const float r = 0.5f * (lo + hi) * sc;
                g.setColour (juce::Colour (0xffb48cff).withAlpha (L == 0.0f ? 0.45f : 0.22f));
                g.drawEllipse (c.x - r, c.y - r, 2 * r, 2 * r, L == 0.0f ? 1.5f : 1.0f);
                g.setFont (juce::FontOptions (10.0f));
                g.drawText (juce::String ((int) L) + " dB", juce::Rectangle<float> (c.x + r * 0.7071f + 2, c.y - r * 0.7071f - 12, 50, 12), juce::Justification::left);
            }
        }
    }

    // seats
    for (auto& s : lay->seats)
    {
        auto p = toScreen (s.x, s.y);
        g.setColour (dim.withAlpha (0.6f));
        g.fillEllipse (p.x - 3, p.y - 3, 6, 6);
    }

    const float lx = reg.lx.load(), ly = reg.ly.load(), yaw = juce::degreesToRadians (reg.lyaw.load()), focus = reg.lfocus.load();
    const auto lp = toScreen (lx, ly);
    const bool room = reg.hasRoom();

    // speakers
    for (size_t i = 0; i < lay->speakers.size(); ++i)
    {
        const auto& s = lay->speakers[i];
        auto p = toScreen (s.x, s.y);
        const float lv = juce::jlimit (0.0f, 1.0f, (juce::Decibels::gainToDecibels (reg.speakerLevel[i].load(), -60.0f) + 60.0f) / 60.0f);
        if (lv > 0.05f && room)
        {
            g.setColour (juce::Colour (0xff3cc86e).withAlpha (0.25f + 0.5f * lv));
            g.drawLine (juce::Line<float> (p, lp), 1.0f);
            g.drawEllipse (p.x - 14 - 16 * lv, p.y - 14 - 16 * lv, 2 * (14 + 16 * lv), 2 * (14 + 16 * lv), 1.5f);
        }
        juce::Rectangle<float> box (p.x - 10, p.y - 14, 20, 28);
        g.setColour (s.green ? juce::Colour (0xff50c846) : juce::Colour (0xffe1e1e1));
        g.fillRoundedRectangle (box, 3.0f);
        g.setColour (juce::Colours::black);
        g.drawEllipse (p.x - 5, p.y - 1, 10, 10, 1.6f);
        g.drawEllipse (p.x - 2.5f, p.y - 10, 5, 5, 1.0f);
        g.setColour (txt);
        g.setFont (juce::FontOptions (13.0f, juce::Font::bold));
        g.drawText (juce::String (s.ch), juce::Rectangle<float> (p.x - 15, p.y + 15, 30, 16), juce::Justification::centred);
        g.setColour (dim);
        g.setFont (juce::FontOptions (10.0f));
        g.drawText (s.model.replace ("Genelec ", ""), juce::Rectangle<float> (p.x - 25, p.y - 28, 50, 12), juce::Justification::centred);
    }

    // sources
    {
        std::lock_guard<std::mutex> lk (reg.mutex);
        for (int i = 0; i < Registry::kMaxSources; ++i)
        {
            auto& s = reg.slots[i];
            if (s.active.load() == 0) continue;
            auto c = juce::Colour (s.colour.load());
            auto p = toScreen (s.x.load(), s.y.load());
            const float lv = juce::jlimit (0.0f, 1.0f, (juce::Decibels::gainToDecibels (s.level.load(), -60.0f) + 60.0f) / 60.0f);
            g.setColour (c.withAlpha (0.18f));
            const float r = s.spread.load() * sc;
            g.fillEllipse (p.x - r, p.y - r, 2 * r, 2 * r);
            g.setColour (c);
            const float d = 7 + 7 * lv;
            g.fillEllipse (p.x - d, p.y - d, 2 * d, 2 * d);
            if (i == proc.slotIndex())
            {
                g.setColour (juce::Colours::white);
                g.drawEllipse (p.x - d - 3, p.y - d - 3, 2 * d + 6, 2 * d + 6, 2.0f);
            }
            g.setFont (juce::FontOptions (12.0f, juce::Font::bold));
            g.drawText (s.name, juce::Rectangle<float> (p.x + d + 4, p.y - 8, 160, 16), juce::Justification::left);
        }
    }

    // listener: head, nose, ears and focus cone
    if (room)
    {
        const float fx = -std::sin (yaw), fy = std::cos (yaw);
        const float halfAngle = juce::jmap (focus, 1.3f, 0.25f);
        juce::Path cone;
        cone.startNewSubPath (lp);
        for (int k = 0; k <= 16; ++k)
        {
            const float a = yaw - halfAngle + 2 * halfAngle * (float) k / 16.0f;
            cone.lineTo (lp.x - std::sin (a) * 110.0f, lp.y - std::cos (a) * 110.0f);
        }
        cone.closeSubPath();
        g.setColour (listenerCol.withAlpha (0.10f + 0.15f * focus));
        g.fillPath (cone);
        g.setColour (listenerCol);
        g.fillEllipse (lp.x - 12, lp.y - 12, 24, 24);
        g.setColour (juce::Colours::white);
        g.drawLine (lp.x, lp.y, lp.x + fx * 24, lp.y - fy * 24, 3.0f);
        const float rx = std::cos (yaw), ry = std::sin (yaw);
        g.setColour (listenerCol.darker (0.3f));
        g.fillEllipse (lp.x + rx * 13 - 4, lp.y - ry * 13 - 4, 8, 8);
        g.fillEllipse (lp.x - rx * 13 - 4, lp.y + ry * 13 - 4, 8, 8);
    }
    if (room && proc.role() == ARSProcessor::roleRoom)
    {
        const auto url = proc.phoneUrl();
        if (url.isNotEmpty() && ! proc.trackerReceiving()) drawQr (g, url);
        else if (proc.trackerReceiving())
        {
            g.setColour (juce::Colour (0xff7fd39a));
            g.setFont (juce::FontOptions (12.0f));
            g.drawText ("head tracker connected", getLocalBounds().removeFromBottom (24).removeFromRight (220), juce::Justification::centredRight);
        }
    }
    if (! room)
    {
        g.setColour (accent);
        g.setFont (juce::FontOptions (14.0f));
        g.drawText ("No Room yet: put another ARS Spatial on the Master and set Role = Room",
                    getLocalBounds().removeFromBottom (30), juce::Justification::centred);
    }
}

void MapView::drawQr (juce::Graphics& g, const juce::String& url)
{
    if (url != qrFor)
    {
        qrFor = url;
        const auto qr = qrcodegen::QrCode::encodeText (url.toRawUTF8(), qrcodegen::QrCode::Ecc::MEDIUM);
        qrSize = qr.getSize();
        qrBits.assign ((size_t) (qrSize * qrSize), false);
        for (int y = 0; y < qrSize; ++y)
            for (int x = 0; x < qrSize; ++x) qrBits[(size_t) (y * qrSize + x)] = qr.getModule (x, y);
    }
    const float box = 150.0f, quiet = 8.0f;
    auto area = getLocalBounds().toFloat().removeFromBottom (box + 34).removeFromRight (box + 20).reduced (10, 4);
    auto sq = area.removeFromTop (box);
    g.setColour (juce::Colours::white);
    g.fillRoundedRectangle (sq, 6.0f);
    const float cell = (box - 2 * quiet) / (float) qrSize;
    g.setColour (juce::Colours::black);
    for (int y = 0; y < qrSize; ++y)
        for (int x = 0; x < qrSize; ++x)
            if (qrBits[(size_t) (y * qrSize + x)])
                g.fillRect (sq.getX() + quiet + x * cell, sq.getY() + quiet + y * cell, cell + 0.3f, cell + 0.3f);
    g.setColour (txt);
    g.setFont (juce::FontOptions (11.0f));
    g.drawText ("Scan: phone head tracking", area.removeFromTop (14), juce::Justification::centred);
    g.setColour (dim);
    g.drawText (url, area.removeFromTop (14), juce::Justification::centred);
}

int MapView::sourceAt (juce::Point<float> sp) const
{
    auto& reg = Registry::get();
    int best = -1;
    float bestD = 18.0f;
    for (int i = 0; i < Registry::kMaxSources; ++i)
    {
        auto& s = reg.slots[i];
        if (s.active.load() == 0) continue;
        const float d = toScreen (s.x.load(), s.y.load()).getDistanceFrom (sp);
        if (d < bestD) { bestD = d; best = i; }
    }
    return best;
}

void MapView::gesture (int slot, bool begin)
{
    auto& reg = Registry::get();
    std::lock_guard<std::mutex> lk (reg.mutex);
    if (auto* p = dynamic_cast<ARSProcessor*> (reg.slots[slot].owner))
        for (auto id : { "x", "y" })
            if (auto* prm = p->apvts.getParameter (id))
                begin ? prm->beginChangeGesture() : prm->endChangeGesture();
}

void MapView::setSourceXY (int slot, float x, float y)
{
    auto& reg = Registry::get();
    std::lock_guard<std::mutex> lk (reg.mutex);
    if (auto* p = dynamic_cast<ARSProcessor*> (reg.slots[slot].owner))
    {
        if (auto* px = p->apvts.getParameter ("x")) px->setValueNotifyingHost (px->convertTo0to1 (x));
        if (auto* py = p->apvts.getParameter ("y")) py->setValueNotifyingHost (py->convertTo0to1 (y));
    }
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
    // double-click a speaker (Room): turn to face it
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
juce::Slider& ARSEditor::addSlider (const juce::String& id, const juce::String& label)
{
    LabeledSlider ls;
    ls.id = id;
    ls.label = std::make_unique<juce::Label> (id, label);
    ls.label->setColour (juce::Label::textColourId, txt);
    ls.slider = std::make_unique<juce::Slider> (juce::Slider::LinearHorizontal, juce::Slider::TextBoxRight);
    ls.slider->setTextBoxStyle (juce::Slider::TextBoxRight, false, 70, 20);
    ls.att = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (proc.apvts, id, *ls.slider);
    addAndMakeVisible (*ls.label);
    addAndMakeVisible (*ls.slider);
    sliders.push_back (std::move (ls));
    return *sliders.back().slider;
}

ARSEditor::ARSEditor (ARSProcessor& p) : AudioProcessorEditor (p), proc (p), map (p)
{
    addAndMakeVisible (map);
    roleBox.addItemList ({ "Source", "Room (Master)" }, 1);
    roleAtt = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (proc.apvts, "role", roleBox);
    addAndMakeVisible (roleBox);

    addSlider ("x", "X (m)");
    addSlider ("y", "Y (m)");
    addSlider ("spread", "Spread (m)");
    addSlider ("rolloff", "Rolloff (dB)");
    addSlider ("gain", "Gain (dB)");
    addSlider ("lx", "You X (m)");
    addSlider ("ly", "You Y (m)");
    addSlider ("yaw", "Facing (deg)");
    addSlider ("focus", "Focus");
    addSlider ("rear", "Front/back");
    addSlider ("refl", "Reflections");
    addSlider ("room", "Late reverb");
    addSlider ("dlaw", "Dist. law dB");
    addSlider ("dref", "Near dist (m)");
    addSlider ("dcurve", "Dist. curve");
    addSlider ("level", "Wet (dB)");
    addSlider ("dry", "Dry (dB)");

    modeBox.addItemList (proc.apvts.getParameter ("mode")->getAllValueStrings(), 1);
    modeAtt = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (proc.apvts, "mode", modeBox);
    addAndMakeVisible (modeBox);

    seatBox.setTextWhenNothingSelected ("Jump to seat...");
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

    recBtn.onClick = [this]
    {
        if (proc.recorder.isRecording()) { proc.recorder.stop(); return; }
        auto f = proc.renderDir().getChildFile ("speakers16_" + juce::Time::getCurrentTime().formatted ("%Y%m%d_%H%M%S") + ".wav");
        auto lay = proc.getLayout();
        if (! proc.recorder.start (f, proc.getSampleRate() > 0 ? proc.getSampleRate() : 48000.0, (int) lay->speakers.size()))
            info.setText ("Could not start recording", juce::dontSendNotification);
    };
    layoutBtn.onClick = [this]
    {
        chooser = std::make_unique<juce::FileChooser> ("Speaker layout (JSON)", juce::File(), "*.json");
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [this] (const juce::FileChooser& fc)
        {
            juce::String err;
            if (fc.getResult().existsAsFile() && ! proc.loadLayoutFile (fc.getResult(), err))
                juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Layout", err);
            updateVisibility();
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
    recentreBtn.onClick = [this] { proc.recentreTracker(); };
    dfeAtt = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (proc.apvts, "dfe", dfeTgl);
    hpEqAtt = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (proc.apvts, "hpeq", hpEqTgl);
    trackAtt = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (proc.apvts, "track", trackTgl);
    for (auto* t : { &dfeTgl, &hpEqTgl, &trackTgl }) { t->setColour (juce::ToggleButton::textColourId, txt); addAndMakeVisible (*t); }
    for (auto* b : { &hpEqBtn, &recentreBtn }) addAndMakeVisible (*b);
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
    revealBtn.onClick = [this] { proc.renderDir().createDirectory(); proc.renderDir().revealToUser(); };
    for (auto* b : { &recBtn, &layoutBtn, &hrtfBtn, &revealBtn }) addAndMakeVisible (*b);

    scriptDoc.replaceAllContent (proc.getScript());
    scriptDoc.clearUndoHistory();
    scriptEditor = std::make_unique<ScriptEditor> (scriptDoc, &tokeniser);
    scriptEditor->setFont (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 13.0f, juce::Font::plain));
    scriptEditor->setColourScheme (tokeniser.getDefaultColourScheme());
    scriptEditor->setColour (juce::CodeEditorComponent::backgroundColourId, juce::Colour (0xff101114));
    scriptEditor->setColour (juce::CodeEditorComponent::defaultTextColourId, juce::Colour (0xffd8dbe2));
    scriptEditor->setColour (juce::CodeEditorComponent::lineNumberBackgroundId, juce::Colour (0xff18191d));
    scriptEditor->setColour (juce::CodeEditorComponent::highlightColourId, juce::Colour (0x553c78d8));
    scriptEditor->setColour (juce::CaretComponent::caretColourId, juce::Colours::white);
    scriptEditor->setTabSize (2, true);
    scriptEditor->onRun = [this] { runScript(); };
    addAndMakeVisible (*scriptEditor);
    runBtn.onClick = [this] { runScript(); };
    exampleBtn.onClick = [this] { scriptDoc.replaceAllContent (MotionScript::defaultCode()); runScript(); };
    scriptAtt = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (proc.apvts, "script", scriptTgl);
    scriptTgl.setColour (juce::ToggleButton::textColourId, txt);
    scriptStatus.setFont (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 12.0f, juce::Font::plain));
    scriptStatus.setJustificationType (juce::Justification::topLeft);
    for (juce::Component* c : { (juce::Component*) &runBtn, (juce::Component*) &exampleBtn, (juce::Component*) &scriptTgl, (juce::Component*) &scriptStatus })
        addAndMakeVisible (*c);

    info.setColour (juce::Label::textColourId, dim);
    info.setJustificationType (juce::Justification::topLeft);
    info.setFont (juce::FontOptions (12.0f));
    addAndMakeVisible (info);

    setResizable (true, true);
    setResizeLimits (860, 720, 2000, 1400);
    setSize (1100, 880);
    updateVisibility();
    startTimerHz (30);
}

ARSEditor::~ARSEditor() { stopTimer(); }

void ARSEditor::updateVisibility()
{
    const bool room = proc.role() == ARSProcessor::roleRoom;
    for (auto& s : sliders)
    {
        const bool vis = room ? kRoomIds.contains (s.id) : kSourceIds.contains (s.id);
        s.label->setVisible (vis);
        s.slider->setVisible (vis);
    }
    for (juce::Component* c : { (juce::Component*) &modeBox, (juce::Component*) &seatBox, (juce::Component*) &recBtn,
                                (juce::Component*) &layoutBtn, (juce::Component*) &hrtfBtn, (juce::Component*) &revealBtn,
                                (juce::Component*) &hpEqBtn, (juce::Component*) &recentreBtn, (juce::Component*) &dfeTgl,
                                (juce::Component*) &hpEqTgl, (juce::Component*) &trackTgl })
        c->setVisible (room);
    for (juce::Component* c : { (juce::Component*) scriptEditor.get(), (juce::Component*) &runBtn, (juce::Component*) &exampleBtn,
                                (juce::Component*) &scriptTgl, (juce::Component*) &scriptStatus })
        c->setVisible (! room);
    seatBox.clear (juce::dontSendNotification);
    if (auto lay = proc.getLayout())
        for (size_t i = 0; i < lay->seats.size(); ++i) seatBox.addItem (lay->seats[i].name, (int) i + 1);
    resized();
}

void ARSEditor::runScript()
{
    auto r = proc.setScript (scriptDoc.getAllContent());
    scriptStatus.setText (r.wasOk() ? juce::String ("OK - running") : r.getErrorMessage(), juce::dontSendNotification);
}

void ARSEditor::timerCallback()
{
    if (proc.role() != ARSProcessor::roleRoom)
    {
        const auto err = proc.scriptError();
        const juce::String st = err.isNotEmpty() ? "Error: " + err
                              : proc.scriptRunning() ? juce::String ("running")
                              : juce::String ("not running - Cmd+Enter to run");
        scriptStatus.setText (st, juce::dontSendNotification);
        scriptStatus.setColour (juce::Label::textColourId, err.isNotEmpty() ? juce::Colour (0xffff6b6b) : juce::Colour (0xff7fd39a));
    }
    if ((int) proc.role() != lastRole) { lastRole = (int) proc.role(); updateVisibility(); }
    map.repaint();
    const bool room = proc.role() == ARSProcessor::roleRoom;
    juce::String s;
    if (room)
    {
        if (! proc.isActiveRoom()) s << "Another Room instance is active - this one is silent.\n";
        s << proc.statusText() << "\n";
        if (proc.recorder.isRecording())
            s << "REC " << juce::String (proc.recorder.seconds(), 1) << " s -> " << proc.recorder.file().getFileName() << "\n";
        s << "\nMap: drag yourself / sources. Right/alt-drag: face a point.\nWheel: turn. Double-click a speaker: face it.";
        recBtn.setButtonText (proc.recorder.isRecording() ? "Stop recording" : "Record 16-ch");
        recBtn.setColour (juce::TextButton::buttonColourId, proc.recorder.isRecording() ? juce::Colours::darkred : panel.brighter (0.15f));
    }
    else
    {
        s << (proc.slotIndex() >= 0 ? "Source slot " + juce::String (proc.slotIndex() + 1) : juce::String ("no free slot")) << "\n";
        if (! Registry::get().hasRoom()) s << "No Room found: add ARS Spatial to the Master, Role = Room.\n";
        s << "\nThis track's output is muted; you hear it\nthrough the Room on the Master.\nDrag the dot, or write a motion script below.";
    }
    info.setText (s, juce::dontSendNotification);
}

void ARSEditor::paint (juce::Graphics& g)
{
    g.fillAll (panel);
    g.setColour (juce::Colours::white);
    g.setFont (juce::FontOptions (17.0f, juce::Font::bold));
    g.drawText ("ARS Spatial", getWidth() - 320, 8, 300, 24, juce::Justification::left);
}

void ARSEditor::resized()
{
    auto r = getLocalBounds();
    auto side = r.removeFromRight (330).reduced (12);
    if (proc.role() != ARSProcessor::roleRoom && scriptEditor != nullptr)
    {
        auto code = r.removeFromBottom ((int) (r.getHeight() * 0.48f));
        auto bar = code.removeFromTop (30).reduced (6, 3);
        runBtn.setBounds (bar.removeFromLeft (90));
        bar.removeFromLeft (6);
        exampleBtn.setBounds (bar.removeFromLeft (130));
        bar.removeFromLeft (10);
        scriptTgl.setBounds (bar.removeFromLeft (180));
        scriptStatus.setBounds (code.removeFromBottom (36).reduced (6, 2));
        scriptEditor->setBounds (code.reduced (6, 0));
    }
    map.setBounds (r);
    side.removeFromTop (30);
    roleBox.setBounds (side.removeFromTop (26));
    side.removeFromTop (10);
    const bool room = proc.role() == ARSProcessor::roleRoom;
    if (room)
    {
        seatBox.setBounds (side.removeFromTop (26));
        side.removeFromTop (8);
    }
    for (auto& s : sliders)
    {
        if (! s.slider->isVisible()) continue;
        auto row = side.removeFromTop (28);
        s.label->setBounds (row.removeFromLeft (92));
        s.slider->setBounds (row);
        side.removeFromTop (2);
    }
    if (room)
    {
        side.removeFromTop (8);
        modeBox.setBounds (side.removeFromTop (26));
        side.removeFromTop (8);
        auto row = side.removeFromTop (28);
        recBtn.setBounds (row.removeFromLeft (row.getWidth() / 2 - 3));
        row.removeFromLeft (6);
        revealBtn.setBounds (row);
        side.removeFromTop (6);
        row = side.removeFromTop (28);
        layoutBtn.setBounds (row.removeFromLeft (row.getWidth() / 2 - 3));
        row.removeFromLeft (6);
        hrtfBtn.setBounds (row);
        side.removeFromTop (6);
        row = side.removeFromTop (28);
        hpEqBtn.setBounds (row.removeFromLeft (row.getWidth() / 2 - 3));
        row.removeFromLeft (6);
        recentreBtn.setBounds (row);
        side.removeFromTop (4);
        row = side.removeFromTop (24);
        dfeTgl.setBounds (row.removeFromLeft (row.getWidth() / 2));
        hpEqTgl.setBounds (row);
        trackTgl.setBounds (side.removeFromTop (24));
        side.removeFromTop (6);
    }
    info.setBounds (side);
}
