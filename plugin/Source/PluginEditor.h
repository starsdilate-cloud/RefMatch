#pragma once

#include "PluginProcessor.h"
#include "SpectrumView.h"

#include <juce_audio_utils/juce_audio_utils.h>

class RefMatchLookAndFeel : public juce::LookAndFeel_V4
{
public:
    RefMatchLookAndFeel();
    void drawRotarySlider (juce::Graphics&, int x, int y, int w, int h, float pos,
                           float start, float end, juce::Slider&) override;
    void drawButtonBackground (juce::Graphics&, juce::Button&, const juce::Colour&, bool over, bool down) override;
};

class RefMatchEditor : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    explicit RefMatchEditor (RefMatchProcessor&);
    ~RefMatchEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    void timerCallback() override;
    void paintLoudnessPanel (juce::Graphics&, juce::Rectangle<int>);
    void paintSpotifyPanel (juce::Graphics&, juce::Rectangle<int>);
    void setMonitor (int index);
    void chooseReferenceFile();
    void saveProfile();
    void loadProfile();

    using SliderAttachment = juce::AudioProcessorValueTreeState::SliderAttachment;
    using ButtonAttachment = juce::AudioProcessorValueTreeState::ButtonAttachment;
    using ComboAttachment = juce::AudioProcessorValueTreeState::ComboBoxAttachment;

    struct Knob
    {
        juce::Slider slider { juce::Slider::RotaryHorizontalVerticalDrag, juce::Slider::TextBoxBelow };
        juce::Label label;
        std::unique_ptr<SliderAttachment> attachment;
    };

    RefMatchProcessor& processor;
    RefMatchLookAndFeel lnf;
    DisplaySnapshot snapshot;

    SpectrumView spectrum;

    juce::TextButton loadRefButton { "Load Reference..." }, sidechainButton { "Capture Sidechain" };
    juce::TextButton saveProfileButton { "Save Profile" }, loadProfileButton { "Load Profile" };
    juce::TextButton mixButton { "MIX" }, refButton { "REF" }, restartButton { "Restart" };
    juce::Label refNameLabel, statusLabel;

    juce::ToggleButton levelMatchToggle { "Level-match reference" };
    juce::TextButton resetMetersButton { "Reset" };
    juce::ComboBox spotifyBox;

    juce::TextButton learnButton { "Learn Mix" }, clearButton { "Clear" };
    juce::ToggleButton matchToggle { "Match EQ" };
    juce::ComboBox smoothingBox, phaseBox;
    juce::Label smoothingLabel, phaseLabel, learnLabel;
    Knob amount, maxBoost, maxCut, lowHz, highHz, output;

    std::unique_ptr<ButtonAttachment> levelMatchAttachment, matchAttachment;
    std::unique_ptr<ComboAttachment> spotifyAttachment, smoothingAttachment, phaseAttachment;

    std::unique_ptr<juce::FileChooser> chooser;

    juce::Rectangle<int> headerArea, loudnessArea, spotifyArea, matchArea;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (RefMatchEditor)
};
