#pragma once
#include <juce_gui_extra/juce_gui_extra.h>

// "Mission control, dark": black, bright hairlines, one orange accent, Futura caps.
namespace theme
{
inline const juce::Colour bg     { 0xff0b0b0a };
inline const juce::Colour fg     { 0xffede8dc };
inline const juce::Colour dim    { 0xff7d776b };
inline const juce::Colour faint  { 0xff2a2824 };
inline const juce::Colour accent { 0xffe0140c };   // soft H-alpha

inline juce::String family()
{
    static const juce::String f = []
    {
        const auto names = juce::Font::findAllTypefaceNames();
        for (auto n : { "Futura", "Century Gothic", "Avenir Next", "Segoe UI" })
            if (names.contains (n)) return juce::String (n);
        return juce::Font::getDefaultSansSerifFontName();
    }();
    return f;
}

inline juce::Font font (float size, bool bold = false, float kerning = 0.08f)
{
    return juce::Font (juce::FontOptions (family(), size, bold ? juce::Font::bold : juce::Font::plain).withKerningFactor (kerning));
}

class Look : public juce::LookAndFeel_V4
{
public:
    Look()
    {
        setColour (juce::ResizableWindow::backgroundColourId, bg);
        setColour (juce::Label::textColourId, fg);
        setColour (juce::Slider::textBoxTextColourId, fg);
        setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
        setColour (juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack);
        setColour (juce::Slider::textBoxHighlightColourId, accent.withAlpha (0.4f));
        setColour (juce::TextEditor::backgroundColourId, bg);
        setColour (juce::TextEditor::textColourId, fg);
        setColour (juce::TextEditor::outlineColourId, dim);
        setColour (juce::TextEditor::focusedOutlineColourId, accent);
        setColour (juce::CaretComponent::caretColourId, accent);
        setColour (juce::ComboBox::backgroundColourId, bg);
        setColour (juce::ComboBox::outlineColourId, dim);
        setColour (juce::ComboBox::textColourId, fg);
        setColour (juce::ComboBox::arrowColourId, fg);
        setColour (juce::PopupMenu::backgroundColourId, bg);
        setColour (juce::PopupMenu::textColourId, fg);
        setColour (juce::PopupMenu::highlightedBackgroundColourId, accent);
        setColour (juce::PopupMenu::highlightedTextColourId, bg);
        setColour (juce::TextButton::buttonColourId, bg);
        setColour (juce::TextButton::buttonOnColourId, accent);
        setColour (juce::TextButton::textColourOffId, fg);
        setColour (juce::TextButton::textColourOnId, bg);
        setColour (juce::ToggleButton::textColourId, fg);
        setColour (juce::ToggleButton::tickColourId, accent);
        setColour (juce::AlertWindow::backgroundColourId, bg);
        setColour (juce::AlertWindow::textColourId, fg);
        setColour (juce::AlertWindow::outlineColourId, dim);
        setColour (juce::Label::outlineColourId, juce::Colours::transparentBlack);
        setColour (juce::ScrollBar::thumbColourId, dim);
        setColour (juce::ScrollBar::trackColourId, juce::Colours::transparentBlack);
        setColour (juce::ScrollBar::backgroundColourId, juce::Colours::transparentBlack);
    }

    // labels (incl. slider value boxes): text only, no box
    void drawLabel (juce::Graphics& g, juce::Label& l) override
    {
        if (l.isBeingEdited()) return;
        g.setColour (l.findColour (juce::Label::textColourId).withMultipliedAlpha (l.isEnabled() ? 1.0f : 0.5f));
        g.setFont (getLabelFont (l));
        g.drawFittedText (l.getText(), l.getLocalBounds().reduced (2, 0), l.getJustificationType(), 3, 1.0f);
    }

    void drawScrollbar (juce::Graphics& g, juce::ScrollBar&, int x, int y, int w, int h, bool vertical,
                        int thumbStart, int thumbSize, bool over, bool) override
    {
        g.setColour (over ? fg : dim);
        if (vertical) g.fillRect ((float) x + (float) w * 0.5f - 1.0f, (float) thumbStart, 2.0f, (float) thumbSize);
        else g.fillRect ((float) thumbStart, (float) y + (float) h * 0.5f - 1.0f, (float) thumbSize, 2.0f);
    }

    // thin track + orange cursor (no fill, no thumb)
    void drawLinearSlider (juce::Graphics& g, int x, int y, int w, int h, float pos, float, float,
                           juce::Slider::SliderStyle, juce::Slider& s) override
    {
        const float cy = (float) y + (float) h * 0.5f;
        g.setColour (s.isEnabled() ? dim : faint);
        g.drawHorizontalLine ((int) cy, (float) x, (float) (x + w));
        g.setColour (s.isMouseOverOrDragging() ? accent.brighter (0.25f) : accent);
        g.fillRect (juce::Rectangle<float> (pos - 1.0f, cy - 7.0f, 2.0f, 14.0f));
    }

    juce::Slider::SliderLayout getSliderLayout (juce::Slider& s) override
    {
        juce::Slider::SliderLayout l;
        auto b = s.getLocalBounds();
        l.textBoxBounds = b.removeFromRight (72);
        l.sliderBounds = b.reduced (6, 0);
        return l;
    }

    juce::Label* createSliderTextBox (juce::Slider& s) override
    {
        auto* l = juce::LookAndFeel_V4::createSliderTextBox (s);
        l->setFont (font (11.5f, true, 0.02f));
        l->setJustificationType (juce::Justification::centredRight);
        return l;
    }

    juce::Font getLabelFont (juce::Label& l) override
    {
        if (dynamic_cast<juce::Slider*> (l.getParentComponent()) != nullptr) return font (11.5f, true, 0.02f);
        return font (11.0f, true, 0.1f);
    }

    void drawButtonBackground (juce::Graphics& g, juce::Button& b, const juce::Colour&, bool over, bool down) override
    {
        auto r = b.getLocalBounds().toFloat().reduced (0.5f);
        if ((bool) b.getProperties()["flat"])
        {
            if (over) { g.setColour (faint); g.fillRect (r); }
            return;
        }
        const bool hot = b.getToggleState() || (bool) b.getProperties()["accent"];
        if (down || b.getToggleState()) { g.setColour (hot ? accent.withAlpha (0.18f) : faint); g.fillRect (r); }
        else if (over) { g.setColour (faint); g.fillRect (r); }
        g.setColour (hot ? accent : (over ? fg : dim));
        g.drawRect (r, 1.0f);
    }

    juce::Font getTextButtonFont (juce::TextButton&, int) override { return font (11.0f, true, 0.12f); }

    void drawButtonText (juce::Graphics& g, juce::TextButton& b, bool, bool) override
    {
        const bool hot = b.getToggleState() || (bool) b.getProperties()["accent"];
        g.setFont (getTextButtonFont (b, b.getHeight()));
        g.setColour (hot ? accent : (bool) b.getProperties()["flat"] ? dim : fg);
        g.drawText (b.getButtonText().toUpperCase(), b.getLocalBounds(), juce::Justification::centred);
    }

    void drawToggleButton (juce::Graphics& g, juce::ToggleButton& b, bool over, bool) override
    {
        auto r = b.getLocalBounds();
        auto box = r.removeFromLeft (16).withSizeKeepingCentre (10, 10).toFloat();
        g.setColour (over ? fg : dim);
        g.drawRect (box, 1.0f);
        if (b.getToggleState()) { g.setColour (accent); g.fillRect (box.reduced (2.0f)); }
        g.setColour (fg);
        g.setFont (font (10.5f, true, 0.1f));
        g.drawText (b.getButtonText().toUpperCase(), r.withTrimmedLeft (4), juce::Justification::centredLeft);
    }

    void drawComboBox (juce::Graphics& g, int w, int h, bool, int, int, int, int, juce::ComboBox& c) override
    {
        auto r = juce::Rectangle<float> (0, 0, (float) w, (float) h).reduced (0.5f);
        g.setColour (c.isMouseOver() ? fg : dim);
        g.drawRect (r, 1.0f);
        const float ax = (float) w - 14.0f, ay = (float) h * 0.5f;
        juce::Path p;
        p.startNewSubPath (ax - 4, ay - 2);
        p.lineTo (ax, ay + 2);
        p.lineTo (ax + 4, ay - 2);
        g.setColour (fg);
        g.strokePath (p, juce::PathStrokeType (1.2f));
    }

    juce::Font getComboBoxFont (juce::ComboBox&) override { return font (11.0f, true, 0.1f); }
    juce::Font getPopupMenuFont() override { return font (12.0f, false, 0.06f); }

    void positionComboBoxText (juce::ComboBox& c, juce::Label& l) override
    {
        l.setBounds (8, 1, c.getWidth() - 28, c.getHeight() - 2);
        l.setFont (getComboBoxFont (c));
    }

    void drawPopupMenuBackground (juce::Graphics& g, int w, int h) override
    {
        g.fillAll (bg);
        g.setColour (dim);
        g.drawRect (0, 0, w, h, 1);
    }
};

// code colours for the motion-script editor
inline juce::CodeEditorComponent::ColourScheme codeScheme()
{
    juce::CodeEditorComponent::ColourScheme cs;
    cs.set ("Error", juce::Colour (0xffff4d4d));
    cs.set ("Comment", dim);
    cs.set ("Keyword", accent);
    cs.set ("Operator", fg);
    cs.set ("Identifier", fg);
    cs.set ("Integer", juce::Colour (0xffffb38a));
    cs.set ("Float", juce::Colour (0xffffb38a));
    cs.set ("String", juce::Colour (0xffc9b98f));
    cs.set ("Bracket", fg);
    cs.set ("Punctuation", fg);
    cs.set ("Preprocessor Text", dim);
    return cs;
}
} // namespace theme
