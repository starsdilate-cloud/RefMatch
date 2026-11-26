#pragma once

#include "PluginProcessor.h"

#include <juce_gui_basics/juce_gui_basics.h>

namespace Colours_
{
    inline const juce::Colour background   { 0xff121419 };
    inline const juce::Colour panel        { 0xff1b1e25 };
    inline const juce::Colour panelEdge    { 0xff2a2e38 };
    inline const juce::Colour text         { 0xffe6e8ee };
    inline const juce::Colour dimText      { 0xff8a90a0 };
    inline const juce::Colour grid         { 0xff262a33 };
    inline const juce::Colour mix          { 0xff4ea8ff };
    inline const juce::Colour reference    { 0xffffa23e };
    inline const juce::Colour match        { 0xff3ddc97 };
    inline const juce::Colour warning      { 0xffffc857 };
    inline const juce::Colour spotify      { 0xff1ed760 };
}

/** Log-frequency display of the mix, the reference and the match EQ curve. */
class SpectrumView : public juce::Component
{
public:
    void setData (const DisplaySnapshot& snapshot, double smoothingOctaves);
    void paint (juce::Graphics&) override;

private:
    float xForHz (double hz) const;
    float yForSpectrumDb (double db) const;
    float yForEqDb (double db) const;
    juce::Rectangle<float> plotArea() const;
    juce::Path makeSpectrumPath (const refmatch::SpectrumProfile& p, double offset, bool closed) const;
    static double tiltedMean (const refmatch::SpectrumProfile& p);

    refmatch::SpectrumProfile mixLearned, mixLive, refProfile, refLive;
    std::vector<float> curve;
    bool learning = false;

    static constexpr double spectrumTop = 15.0, spectrumBottom = -33.0;
    static constexpr double eqRange = 12.0;
    static constexpr double tiltDbPerOctave = 3.0; // pink-noise referenced view
};
