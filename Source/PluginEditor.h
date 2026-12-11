#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include "PluginProcessor.h"
#include "Theme.h"
#include "Updater.h"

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
};

// QR code for the phone page (cached per URL)
class QrView : public juce::Component
{
public:
    void setUrl (const juce::String& u);
    void paint (juce::Graphics&) override;

private:
    juce::String url;
    std::vector<bool> bits;
    int n = 0;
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
    void refreshForTesting() { timerCallback(); }

private:
    void timerCallback() override;
    void updateVisibility();
    void loadLayoutFromFile();
    int lastLayoutVer = -1;
    void addSlider (const juce::String& id, const juce::String& label);
    void runScript();

    theme::Look look;
    ARSProcessor& proc;
    MapView map;
    QrView qr;
    juce::ComboBox roleBox, modeBox, seatBox, monitorBox;
    juce::Label monitorLabel { {}, "MONITOR" }, ambiLabel;
    juce::ComboBox ambiBox;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> ambiAtt;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> roleAtt, modeAtt, monitorAtt;
    struct LabeledSlider
    {
        juce::String id;
        std::unique_ptr<juce::Label> label;
        std::unique_ptr<juce::Slider> slider;
        std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> att;
    };
    std::vector<LabeledSlider> sliders;
    juce::Label seatLabel { {}, "SEAT" };
    juce::TextButton recBtn { "Rec 16ch" }, revealBtn { "Renders" }, layoutBtn { "Layout" }, hrtfBtn { "SOFA / HRTF" },
        hpEqBtn { "HP EQ" }, recentreBtn { "Recentre" };
    juce::ToggleButton dfeTgl { "Diffuse-field EQ" }, hpEqTgl { "HP EQ on" }, trackTgl { "Head tracking" }, splitTgl { "Split files" };
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> dfeAtt, hpEqAtt, trackAtt, splitAtt;
    juce::Label info;

    // updates
    juce::TextButton versionBtn, updBtn { "Update" }, laterBtn { "Later" }, skipBtn { "Skip" };
    juce::Label updLabel;
    juce::ToggleButton autoUpdTgl { "Auto-check updates" };
    void refreshUpdateBanner();
    bool bannerVisible = false;

    // live coding (Source role)
    juce::CodeDocument scriptDoc;
    juce::CPlusPlusCodeTokeniser tokeniser;
    std::unique_ptr<ScriptEditor> scriptEditor;
    juce::TextButton runBtn { juce::String::fromUTF8 ("Run \xe2\x8c\x98\xe2\x86\xb5") }, exampleBtn { "Example" };
    juce::ToggleButton scriptTgl { "Script drives motion" };
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> scriptAtt;
    juce::Label scriptStatus;

    std::unique_ptr<juce::FileChooser> chooser;
    int lastRole = -1;

    // painted chrome, laid out in resized()
    struct Section { juce::String title; juce::Rectangle<int> r; };
    std::vector<Section> sections;
    juce::Rectangle<int> phoneText, codeFrame;
    int panelX = 0;
    juce::String phoneUrl, phoneState;
};
