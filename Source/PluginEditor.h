#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include "PluginProcessor.h"

class MapView : public juce::Component
{
public:
    explicit MapView (ARSProcessor& p) : proc (p) {}
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;

private:
    juce::Point<float> toScreen (float x, float y) const;
    juce::Point<float> toWorld (juce::Point<float>) const;
    void computeTransform();
    int sourceAt (juce::Point<float>) const;
    void setSourceXY (int slot, float x, float y);
    void gesture (int slot, bool begin);
    void setParam (const juce::String& id, float v);
    void faceToward (juce::Point<float> world);

    ARSProcessor& proc;
    std::shared_ptr<const Layout> lay;
    float sc = 40, ox = 0, oy = 0;
    enum Drag { none, source, listener, rotate } drag = none;
    int dragSlot = -1;
    juce::String qrFor;
    std::vector<bool> qrBits;
    int qrSize = 0;
    void drawQr (juce::Graphics&, const juce::String& url);
};

// code editor that runs the script on Cmd/Ctrl+Enter
class ScriptEditor : public juce::CodeEditorComponent
{
public:
    ScriptEditor (juce::CodeDocument& d, juce::CodeTokeniser* t) : juce::CodeEditorComponent (d, t) {}
    std::function<void()> onRun;
    bool keyPressed (const juce::KeyPress& k) override
    {
        if (k.getKeyCode() == juce::KeyPress::returnKey && (k.getModifiers().isCommandDown() || k.getModifiers().isCtrlDown()))
        {
            if (onRun) onRun();
            return true;
        }
        return juce::CodeEditorComponent::keyPressed (k);
    }
};

class ARSEditor : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    explicit ARSEditor (ARSProcessor&);
    ~ARSEditor() override;
    void paint (juce::Graphics&) override;
    void resized() override;

private:
    void timerCallback() override;
    void updateVisibility();
    juce::Slider& addSlider (const juce::String& id, const juce::String& label);

    ARSProcessor& proc;
    MapView map;
    juce::ComboBox roleBox, modeBox, seatBox;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> roleAtt, modeAtt;
    struct LabeledSlider
    {
        juce::String id;
        std::unique_ptr<juce::Label> label;
        std::unique_ptr<juce::Slider> slider;
        std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> att;
    };
    std::vector<LabeledSlider> sliders;
    juce::TextButton recBtn { "Record 16-ch" }, layoutBtn { "Load layout..." }, hrtfBtn { "Load SOFA / HRTF..." }, revealBtn { "Show renders" },
        hpEqBtn { "Headphone EQ..." }, recentreBtn { "Recentre tracker" };
    juce::ToggleButton dfeTgl { "Diffuse-field EQ" }, hpEqTgl { "Headphone EQ on" }, trackTgl { "Head tracking (OSC 9000)" };
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> dfeAtt, hpEqAtt, trackAtt;
    juce::Label info;
    // live coding (Source role)
    juce::CodeDocument scriptDoc;
    juce::CPlusPlusCodeTokeniser tokeniser;
    std::unique_ptr<ScriptEditor> scriptEditor;
    juce::TextButton runBtn { juce::String::fromUTF8 ("Run  \xe2\x8c\x98\xe2\x86\xb5") }, exampleBtn { "Reset to example" };
    juce::ToggleButton scriptTgl { "Script drives motion" };
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> scriptAtt;
    juce::Label scriptStatus;
    void runScript();
    std::unique_ptr<juce::FileChooser> chooser;
    int lastRole = -1;
};
