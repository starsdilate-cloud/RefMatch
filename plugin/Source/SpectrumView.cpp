#include "SpectrumView.h"

namespace
{
    constexpr double minHz = 20.0, maxHz = 20000.0;

    double tilt (double hz, double dbPerOct) { return dbPerOct * std::log2 (hz / 1000.0); }
}

void SpectrumView::setData (const DisplaySnapshot& s, double smoothingOctaves)
{
    mixLearned = s.mixLearned.smoothed (smoothingOctaves);
    refProfile = s.refProfile.smoothed (smoothingOctaves);
    mixLive = s.mixLive.smoothed (1.0 / 6.0);
    refLive = s.refLive.smoothed (1.0 / 6.0);
    curve = s.matchCurve;
    learning = s.learning;
    repaint();
}

juce::Rectangle<float> SpectrumView::plotArea() const
{
    return getLocalBounds().toFloat().reduced (12.0f).withTrimmedLeft (26.0f).withTrimmedRight (26.0f).withTrimmedBottom (16.0f).withTrimmedTop (22.0f);
}

float SpectrumView::xForHz (double hz) const
{
    const auto r = plotArea();
    const double t = std::log (hz / minHz) / std::log (maxHz / minHz);
    return r.getX() + (float) t * r.getWidth();
}

float SpectrumView::yForSpectrumDb (double db) const
{
    const auto r = plotArea();
    const double t = (spectrumTop - db) / (spectrumTop - spectrumBottom);
    return r.getY() + (float) juce::jlimit (0.0, 1.0, t) * r.getHeight();
}

float SpectrumView::yForEqDb (double db) const
{
    const auto r = plotArea();
    const double t = (eqRange - db) / (2.0 * eqRange);
    return r.getY() + (float) juce::jlimit (0.0, 1.0, t) * r.getHeight();
}

double SpectrumView::tiltedMean (const refmatch::SpectrumProfile& p)
{
    // Average over the core range so both curves sit at the same height and
    // only their *shape* differs, which is what the match EQ acts on.
    double sum = 0.0;
    int count = 0;
    for (int i = 0; i < refmatch::SpectrumProfile::numPoints; ++i)
    {
        const double f = refmatch::SpectrumProfile::frequencyAt (i);
        if (f >= 40.0 && f <= 16000.0)
        {
            sum += p.powerDb[(size_t) i] + tilt (f, tiltDbPerOctave);
            ++count;
        }
    }
    return count > 0 ? sum / count : 0.0;
}

juce::Path SpectrumView::makeSpectrumPath (const refmatch::SpectrumProfile& p, double offset, bool closed) const
{
    juce::Path path;
    if (! p.isValid())
        return path;

    const auto r = plotArea();
    for (int i = 0; i < refmatch::SpectrumProfile::numPoints; ++i)
    {
        const double f = refmatch::SpectrumProfile::frequencyAt (i);
        const float x = xForHz (f);
        const float y = yForSpectrumDb (p.powerDb[(size_t) i] + tilt (f, tiltDbPerOctave) - offset);
        if (i == 0)
        {
            if (closed)
            {
                path.startNewSubPath (x, r.getBottom());
                path.lineTo (x, y);
            }
            else
                path.startNewSubPath (x, y);
        }
        else
            path.lineTo (x, y);
    }
    if (closed)
    {
        path.lineTo (xForHz (refmatch::SpectrumProfile::frequencyAt (refmatch::SpectrumProfile::numPoints - 1)), r.getBottom());
        path.closeSubPath();
    }
    return path;
}

void SpectrumView::paint (juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat();
    g.setColour (Colours_::panel);
    g.fillRoundedRectangle (bounds, 8.0f);
    g.setColour (Colours_::panelEdge);
    g.drawRoundedRectangle (bounds.reduced (0.5f), 8.0f, 1.0f);

    const auto r = plotArea();

    // Grid
    g.setFont (juce::FontOptions (11.0f));
    for (double f : { 20.0, 50.0, 100.0, 200.0, 500.0, 1000.0, 2000.0, 5000.0, 10000.0, 20000.0 })
    {
        const float x = xForHz (f);
        g.setColour (Colours_::grid);
        g.drawVerticalLine ((int) x, r.getY(), r.getBottom());
        g.setColour (Colours_::dimText);
        const juce::String label = f >= 1000.0 ? juce::String ((int) (f / 1000.0)) + "k" : juce::String ((int) f);
        g.drawText (label, juce::Rectangle<float> (x - 20, r.getBottom() + 2, 40, 14), juce::Justification::centred);
    }
    for (double db = -12.0; db <= 12.0; db += 6.0)
    {
        const float y = yForEqDb (db);
        g.setColour (std::abs (db) < 0.01 ? Colours_::panelEdge.brighter (0.3f) : Colours_::grid);
        g.drawHorizontalLine ((int) y, r.getX(), r.getRight());
        g.setColour (Colours_::match.withAlpha (0.8f));
        g.drawText ((db > 0 ? "+" : "") + juce::String ((int) db), juce::Rectangle<float> (r.getRight() + 2, y - 7, 24, 14),
                    juce::Justification::centredLeft);
    }

    // Live spectra (filled, faint)
    if (mixLive.isValid())
    {
        const double offset = mixLearned.isValid() ? tiltedMean (mixLearned) : tiltedMean (mixLive);
        auto p = makeSpectrumPath (mixLive, offset, true);
        g.setColour (Colours_::mix.withAlpha (0.12f));
        g.fillPath (p);
    }
    if (refLive.isValid())
    {
        const double offset = refProfile.isValid() ? tiltedMean (refProfile) : tiltedMean (refLive);
        auto p = makeSpectrumPath (refLive, offset, true);
        g.setColour (Colours_::reference.withAlpha (0.10f));
        g.fillPath (p);
    }

    // Long-term averages
    if (refProfile.isValid())
    {
        g.setColour (Colours_::reference);
        g.strokePath (makeSpectrumPath (refProfile, tiltedMean (refProfile), false), juce::PathStrokeType (1.8f));
    }
    if (mixLearned.isValid())
    {
        g.setColour (Colours_::mix);
        g.strokePath (makeSpectrumPath (mixLearned, tiltedMean (mixLearned), false), juce::PathStrokeType (1.8f));
    }

    // Match EQ curve
    if ((int) curve.size() == refmatch::SpectrumProfile::numPoints)
    {
        juce::Path eq, fill;
        const float zeroY = yForEqDb (0.0);
        for (int i = 0; i < refmatch::SpectrumProfile::numPoints; ++i)
        {
            const float x = xForHz (refmatch::SpectrumProfile::frequencyAt (i));
            const float y = yForEqDb (curve[(size_t) i]);
            if (i == 0) { eq.startNewSubPath (x, y); fill.startNewSubPath (x, zeroY); }
            else eq.lineTo (x, y);
            fill.lineTo (x, y);
        }
        fill.lineTo (xForHz (refmatch::SpectrumProfile::frequencyAt (refmatch::SpectrumProfile::numPoints - 1)), zeroY);
        fill.closeSubPath();
        g.setColour (Colours_::match.withAlpha (0.12f));
        g.fillPath (fill);
        g.setColour (Colours_::match);
        g.strokePath (eq, juce::PathStrokeType (2.4f));
    }

    // Legend
    auto legend = juce::Rectangle<float> (r.getX() + 8, bounds.getY() + 6, 600, 16);
    auto item = [&] (juce::Colour c, const juce::String& t)
    {
        g.setColour (c);
        g.fillRoundedRectangle (legend.removeFromLeft (12).reduced (0, 5), 2.0f);
        legend.removeFromLeft (5);
        g.setColour (Colours_::text);
        const float w = (float) juce::GlyphArrangement::getStringWidthInt (g.getCurrentFont(), t) + 16.0f;
        g.drawText (t, legend.removeFromLeft (w), juce::Justification::centredLeft);
    };
    g.setFont (juce::FontOptions (12.0f));
    item (Colours_::mix, learning ? "Your mix (learning...)" : "Your mix");
    item (Colours_::reference, "Reference");
    item (Colours_::match, "Match EQ (right scale)");

    if (! mixLearned.isValid() || ! refProfile.isValid())
    {
        g.setColour (Colours_::dimText);
        g.setFont (juce::FontOptions (14.0f));
        juce::String hint;
        if (! refProfile.isValid())
            hint = "1. Load a reference track (or capture one from the sidechain input).";
        else
            hint = "2. Press Learn Mix and play your song. The match EQ appears as it listens.";
        g.drawFittedText (hint, r.reduced (40).toNearestInt(), juce::Justification::centred, 2);
    }
}
