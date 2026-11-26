#include "PluginEditor.h"

namespace
{
    constexpr double smoothingValues[] = { 1.0 / 12, 1.0 / 6, 1.0 / 3, 1.0 / 2, 1.0 };

    juce::String lufs (double v) { return v <= -70.0 ? juce::String (juce::CharPointer_UTF8 ("\xe2\x80\x94")) : juce::String (v, 1); }
    juce::String dbtp (double v) { return v <= -100.0 ? juce::String (juce::CharPointer_UTF8 ("\xe2\x80\x94")) : juce::String (v, 1); }
    juce::String signedDb (double v) { return (v > 0.05 ? "+" : "") + juce::String (v, 1) + " dB"; }
    juce::String duration (double seconds)
    {
        const int s = (int) seconds;
        return juce::String (s / 60) + ":" + juce::String (s % 60).paddedLeft ('0', 2);
    }
}

//==============================================================================
RefMatchLookAndFeel::RefMatchLookAndFeel()
{
    setColour (juce::ResizableWindow::backgroundColourId, Colours_::background);
    setColour (juce::TextButton::buttonColourId, Colours_::panelEdge);
    setColour (juce::TextButton::buttonOnColourId, Colours_::mix.withSaturation (0.6f).darker (0.2f));
    setColour (juce::TextButton::textColourOffId, Colours_::text);
    setColour (juce::TextButton::textColourOnId, juce::Colours::white);
    setColour (juce::ComboBox::backgroundColourId, Colours_::panelEdge);
    setColour (juce::ComboBox::outlineColourId, Colours_::panelEdge.brighter (0.2f));
    setColour (juce::ComboBox::textColourId, Colours_::text);
    setColour (juce::ComboBox::arrowColourId, Colours_::dimText);
    setColour (juce::PopupMenu::backgroundColourId, Colours_::panel);
    setColour (juce::PopupMenu::highlightedBackgroundColourId, Colours_::panelEdge.brighter (0.2f));
    setColour (juce::Label::textColourId, Colours_::text);
    setColour (juce::Slider::textBoxTextColourId, Colours_::text);
    setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
    setColour (juce::Slider::rotarySliderFillColourId, Colours_::match);
    setColour (juce::Slider::rotarySliderOutlineColourId, Colours_::panelEdge);
    setColour (juce::ToggleButton::textColourId, Colours_::text);
    setColour (juce::ToggleButton::tickColourId, Colours_::match);
    setColour (juce::ToggleButton::tickDisabledColourId, Colours_::dimText);
}

void RefMatchLookAndFeel::drawRotarySlider (juce::Graphics& g, int x, int y, int w, int h, float pos,
                                            float start, float end, juce::Slider& s)
{
    const auto bounds = juce::Rectangle<int> (x, y, w, h).toFloat().reduced (4.0f);
    const float radius = juce::jmin (bounds.getWidth(), bounds.getHeight()) / 2.0f;
    const auto centre = bounds.getCentre();
    const float angle = start + pos * (end - start);
    const float track = 4.0f;

    juce::Path bg;
    bg.addCentredArc (centre.x, centre.y, radius - track, radius - track, 0.0f, start, end, true);
    g.setColour (s.findColour (juce::Slider::rotarySliderOutlineColourId));
    g.strokePath (bg, juce::PathStrokeType (track, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    juce::Path value;
    value.addCentredArc (centre.x, centre.y, radius - track, radius - track, 0.0f, start, angle, true);
    g.setColour (s.findColour (juce::Slider::rotarySliderFillColourId).withAlpha (s.isEnabled() ? 1.0f : 0.4f));
    g.strokePath (value, juce::PathStrokeType (track, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    const float inner = radius - track * 2.5f;
    g.setColour (Colours_::panelEdge.brighter (0.1f));
    g.fillEllipse (centre.x - inner, centre.y - inner, inner * 2, inner * 2);
    const auto tip = centre.getPointOnCircumference (inner - 3.0f, angle);
    g.setColour (Colours_::text);
    g.drawLine ({ centre.getPointOnCircumference (inner * 0.35f, angle), tip }, 2.0f);
}

void RefMatchLookAndFeel::drawButtonBackground (juce::Graphics& g, juce::Button& b, const juce::Colour& base,
                                                bool over, bool down)
{
    auto c = b.getToggleState() ? b.findColour (juce::TextButton::buttonOnColourId) : base;
    if (down) c = c.brighter (0.15f);
    else if (over) c = c.brighter (0.07f);
    g.setColour (c);
    g.fillRoundedRectangle (b.getLocalBounds().toFloat().reduced (0.5f), 5.0f);
}

//==============================================================================
RefMatchEditor::RefMatchEditor (RefMatchProcessor& p)
    : AudioProcessorEditor (p), processor (p)
{
    setLookAndFeel (&lnf);
    auto& apvts = processor.apvts;

    addAndMakeVisible (spectrum);

    for (auto* b : { &loadRefButton, &sidechainButton, &saveProfileButton, &loadProfileButton,
                     &mixButton, &refButton, &restartButton, &resetMetersButton, &learnButton, &clearButton })
        addAndMakeVisible (*b);

    loadRefButton.onClick = [this] { chooseReferenceFile(); };
    saveProfileButton.onClick = [this] { saveProfile(); };
    loadProfileButton.onClick = [this] { loadProfile(); };
    saveProfileButton.setTooltip ("Save the reference's measurements (no audio) so you can reuse them later.");

    sidechainButton.setClickingTogglesState (true);
    sidechainButton.setTooltip ("Measure whatever arrives on the plug-in's sidechain input. "
                                "Only the spectrum and loudness are kept, never the audio.");
    sidechainButton.onClick = [this] { processor.setSidechainCapture (sidechainButton.getToggleState()); };

    mixButton.onClick = [this] { setMonitor (0); };
    refButton.onClick = [this] { setMonitor (1); };
    mixButton.setColour (juce::TextButton::buttonOnColourId, Colours_::mix.darker (0.3f));
    refButton.setColour (juce::TextButton::buttonOnColourId, Colours_::reference.darker (0.3f));
    restartButton.onClick = [this] { processor.restartReference(); };
    restartButton.setTooltip ("Play the reference from the beginning");

    for (auto* l : { &refNameLabel, &statusLabel })
        addAndMakeVisible (*l);
    refNameLabel.setFont (juce::FontOptions (15.0f, juce::Font::bold));
    refNameLabel.setColour (juce::Label::textColourId, Colours_::reference);
    statusLabel.setFont (juce::FontOptions (12.0f));
    statusLabel.setColour (juce::Label::textColourId, Colours_::dimText);

    // Loudness / Spotify
    addAndMakeVisible (levelMatchToggle);
    levelMatchAttachment = std::make_unique<ButtonAttachment> (apvts, ParamIDs::levelMatch, levelMatchToggle);
    resetMetersButton.onClick = [this] { processor.resetMixMeter(); };
    resetMetersButton.setTooltip ("Restart the mix loudness measurement");

    addAndMakeVisible (spotifyBox);
    spotifyBox.addItemList (apvts.getParameter (ParamIDs::spotify)->getAllValueStrings(), 1);
    spotifyAttachment = std::make_unique<ComboAttachment> (apvts, ParamIDs::spotify, spotifyBox);

    // Match EQ
    learnButton.setClickingTogglesState (true);
    learnButton.setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xffd9455f));
    learnButton.onClick = [this] { processor.setLearning (learnButton.getToggleState()); };
    learnButton.setTooltip ("Listen to your mix (play the whole song, or the section you want to match)");
    clearButton.onClick = [this] { processor.clearLearnedMix(); };

    addAndMakeVisible (matchToggle);
    matchAttachment = std::make_unique<ButtonAttachment> (apvts, ParamIDs::matchOn, matchToggle);

    for (auto* c : { &smoothingBox, &phaseBox })
        addAndMakeVisible (*c);
    smoothingBox.addItemList (apvts.getParameter (ParamIDs::smoothing)->getAllValueStrings(), 1);
    phaseBox.addItemList (apvts.getParameter (ParamIDs::phase)->getAllValueStrings(), 1);
    smoothingAttachment = std::make_unique<ComboAttachment> (apvts, ParamIDs::smoothing, smoothingBox);
    phaseAttachment = std::make_unique<ComboAttachment> (apvts, ParamIDs::phase, phaseBox);
    phaseBox.setTooltip ("Minimum phase: no added latency. Linear phase: no phase shift, adds ~85 ms latency.");

    for (auto* l : { &smoothingLabel, &phaseLabel, &learnLabel })
    {
        addAndMakeVisible (*l);
        l->setFont (juce::FontOptions (12.0f));
        l->setColour (juce::Label::textColourId, Colours_::dimText);
    }
    smoothingLabel.setText ("Smoothing", juce::dontSendNotification);
    phaseLabel.setText ("Phase", juce::dontSendNotification);

    auto setupKnob = [&] (Knob& k, const char* id, const juce::String& name)
    {
        addAndMakeVisible (k.slider);
        addAndMakeVisible (k.label);
        k.slider.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 72, 16);
        k.label.setText (name, juce::dontSendNotification);
        k.label.setJustificationType (juce::Justification::centred);
        k.label.setFont (juce::FontOptions (12.0f));
        k.label.setColour (juce::Label::textColourId, Colours_::dimText);
        k.attachment = std::make_unique<SliderAttachment> (apvts, id, k.slider);
    };
    setupKnob (amount, ParamIDs::amount, "Amount");
    setupKnob (maxBoost, ParamIDs::maxBoost, "Max Boost");
    setupKnob (maxCut, ParamIDs::maxCut, "Max Cut");
    setupKnob (lowHz, ParamIDs::lowHz, "Low Limit");
    setupKnob (highHz, ParamIDs::highHz, "High Limit");
    setupKnob (output, ParamIDs::outputGain, "Output");
    amount.slider.setTextValueSuffix (" %");
    output.slider.setColour (juce::Slider::rotarySliderFillColourId, Colours_::mix);

    setResizable (true, true);
    setResizeLimits (980, 660, 1800, 1200);
    setSize (1120, 720);
    timerCallback();
    startTimerHz (20);
}

RefMatchEditor::~RefMatchEditor()
{
    stopTimer();
    setLookAndFeel (nullptr);
}

//==============================================================================
void RefMatchEditor::resized()
{
    auto r = getLocalBounds().reduced (12);

    headerArea = r.removeFromTop (48);
    {
        auto h = headerArea;
        h.removeFromLeft (128); // title
        auto ab = h.removeFromRight (230);
        restartButton.setBounds (ab.removeFromRight (70).reduced (2, 8));
        ab.removeFromRight (6);
        refButton.setBounds (ab.removeFromRight (72).reduced (2, 6));
        mixButton.setBounds (ab.removeFromRight (72).reduced (2, 6));

        loadRefButton.setBounds (h.removeFromLeft (140).reduced (2, 8));
        sidechainButton.setBounds (h.removeFromLeft (140).reduced (2, 8));
        loadProfileButton.setBounds (h.removeFromLeft (104).reduced (2, 8));
        saveProfileButton.setBounds (h.removeFromLeft (104).reduced (2, 8));
        h.removeFromLeft (10);
        refNameLabel.setBounds (h.removeFromTop (h.getHeight() / 2 + 2));
        statusLabel.setBounds (h);
    }
    r.removeFromTop (8);

    matchArea = r.removeFromBottom (150);
    r.removeFromBottom (10);

    auto side = r.removeFromRight (350);
    r.removeFromRight (10);
    spectrum.setBounds (r);

    loudnessArea = side.removeFromTop (juce::jmax (250, side.getHeight() / 2));
    side.removeFromTop (10);
    spotifyArea = side;

    resetMetersButton.setBounds (loudnessArea.getRight() - 72, loudnessArea.getY() + 8, 62, 22);
    levelMatchToggle.setBounds (loudnessArea.getX() + 12, loudnessArea.getBottom() - 54, 220, 22);
    spotifyBox.setBounds (spotifyArea.getX() + 12, spotifyArea.getY() + 36, spotifyArea.getWidth() - 24, 26);

    // Match EQ row
    auto m = matchArea.reduced (14, 10);
    m.removeFromTop (22); // section title
    auto left = m.removeFromLeft (190);
    {
        auto row = left.removeFromTop (30);
        learnButton.setBounds (row.removeFromLeft (110).reduced (0, 2));
        row.removeFromLeft (6);
        clearButton.setBounds (row.removeFromLeft (64).reduced (0, 2));
        left.removeFromTop (4);
        learnLabel.setBounds (left.removeFromTop (18));
        left.removeFromTop (8);
        matchToggle.setBounds (left.removeFromTop (24));
    }
    m.removeFromLeft (10);
    auto combos = m.removeFromLeft (150);
    smoothingLabel.setBounds (combos.removeFromTop (16));
    smoothingBox.setBounds (combos.removeFromTop (26));
    combos.removeFromTop (8);
    phaseLabel.setBounds (combos.removeFromTop (16));
    phaseBox.setBounds (combos.removeFromTop (26));
    m.removeFromLeft (14);

    Knob* knobs[] = { &amount, &maxBoost, &maxCut, &lowHz, &highHz, &output };
    const int w = m.getWidth() / 6;
    for (auto* k : knobs)
    {
        auto cell = m.removeFromLeft (w);
        k->label.setBounds (cell.removeFromTop (16));
        k->slider.setBounds (cell.reduced (4, 0));
    }
}

void RefMatchEditor::paint (juce::Graphics& g)
{
    g.fillAll (Colours_::background);

    // Title
    g.setColour (Colours_::text);
    g.setFont (juce::FontOptions (22.0f, juce::Font::bold));
    g.drawText ("RefMatch", headerArea.withWidth (128), juce::Justification::centredLeft);

    auto panel = [&] (juce::Rectangle<int> area, const juce::String& title, juce::Colour accent)
    {
        g.setColour (Colours_::panel);
        g.fillRoundedRectangle (area.toFloat(), 8.0f);
        g.setColour (Colours_::panelEdge);
        g.drawRoundedRectangle (area.toFloat().reduced (0.5f), 8.0f, 1.0f);
        g.setColour (accent);
        g.fillEllipse ((float) area.getX() + 12, (float) area.getY() + 14, 8, 8);
        g.setColour (Colours_::text);
        g.setFont (juce::FontOptions (14.0f, juce::Font::bold));
        g.drawText (title, area.getX() + 26, area.getY() + 8, 260, 20, juce::Justification::centredLeft);
    };

    panel (loudnessArea, "Loudness", Colours_::mix);
    panel (spotifyArea, "Spotify Preview", Colours_::spotify);
    panel (matchArea, "Match EQ", Colours_::match);

    paintLoudnessPanel (g, loudnessArea);
    paintSpotifyPanel (g, spotifyArea);
}

void RefMatchEditor::paintLoudnessPanel (juce::Graphics& g, juce::Rectangle<int> area)
{
    auto r = area.reduced (12).withTrimmedTop (30);
    const int labelW = 120;
    const int colW = (r.getWidth() - labelW) / 2;

    auto row = [&] (const juce::String& label, const juce::String& a, const juce::String& b, juce::Colour ca, juce::Colour cb)
    {
        auto line = r.removeFromTop (20);
        g.setColour (Colours_::dimText);
        g.setFont (juce::FontOptions (12.5f));
        g.drawText (label, line.removeFromLeft (labelW), juce::Justification::centredLeft);
        g.setFont (juce::FontOptions (14.0f, juce::Font::bold));
        g.setColour (ca);
        g.drawText (a, line.removeFromLeft (colW), juce::Justification::centredRight);
        g.setColour (cb);
        g.drawText (b, line.removeFromLeft (colW), juce::Justification::centredRight);
    };

    const auto& s = snapshot;
    const bool hasRef = s.refProfile.isValid();
    const auto dash = juce::String (juce::CharPointer_UTF8 ("\xe2\x80\x94"));
    auto refVal = [&] (double v, bool peak) { return hasRef ? (peak ? dbtp (v) : lufs (v)) : dash; };
    auto peakColour = [] (double v) { return v > -1.0 ? Colours_::warning : Colours_::text; };

    row ("", "Mix", "Reference", Colours_::mix, Colours_::reference);
    r.removeFromTop (2);
    row ("Integrated (LUFS)", lufs (s.mix.integrated), refVal (s.ref.integrated, false), Colours_::text, Colours_::text);
    row ("Short-term (LUFS)", lufs (s.mix.shortTerm),
         s.refSource == RefSource::sidechain ? dash : (hasRef ? lufs (s.ref.shortTerm) + "*" : dash),
         Colours_::text, Colours_::text);
    row ("Momentary (LUFS)", lufs (s.mix.momentary), dash, Colours_::text, Colours_::text);
    row ("Loudness range (LU)", s.mix.seconds > 3 ? juce::String (s.mix.lra, 1) : dash,
         hasRef ? juce::String (s.ref.lra, 1) : dash, Colours_::text, Colours_::text);
    row ("True peak (dBTP)", dbtp (s.mix.truePeak), refVal (s.ref.truePeak, true),
         peakColour (s.mix.truePeak), hasRef ? peakColour (s.ref.truePeak) : Colours_::text);

    g.setFont (juce::FontOptions (11.0f));
    g.setColour (Colours_::dimText);
    auto note = r.removeFromTop (16);
    g.drawText ("Mix measured over " + duration (s.mix.seconds) + (hasRef && s.refSource == RefSource::file ? "   * loudest 3 s" : ""),
                note, juce::Justification::centredLeft);

    // Level-match summary under the toggle
    auto summary = juce::Rectangle<int> (area.getX() + 12, area.getBottom() - 30, area.getWidth() - 24, 22);
    g.setFont (juce::FontOptions (12.5f));
    if (hasRef && s.mixLufsForMatching > -70.0 && s.ref.integrated > -70.0)
    {
        const double diff = s.ref.integrated - s.mixLufsForMatching;
        juce::String text;
        if (std::abs (diff) < 0.3)
            text = "Reference and mix are equally loud.";
        else
            text = "Reference is " + juce::String (std::abs (diff), 1) + " dB " + (diff > 0 ? "louder" : "quieter") + " than your mix.";
        g.setColour (Colours_::text);
        g.drawText (text, summary, juce::Justification::centredLeft);
    }
    else
    {
        g.setColour (Colours_::dimText);
        g.drawText ("Play your mix to measure it.", summary, juce::Justification::centredLeft);
    }
}

void RefMatchEditor::paintSpotifyPanel (juce::Graphics& g, juce::Rectangle<int> area)
{
    auto r = area.reduced (14).withTrimmedTop (58);
    const auto& s = snapshot;

    const auto mode = s.spotifyMode == refmatch::SpotifyMode::off ? refmatch::SpotifyMode::normal : s.spotifyMode;
    const auto mixGain = refmatch::computeSpotifyGain (s.mixLufsForMatching, s.mix.truePeak, mode);
    const double target = refmatch::spotifyTargetLufs (mode);

    auto para = [&] (const juce::String& text, float size, juce::Colour c, int height, bool bold = false)
    {
        g.setColour (c);
        g.setFont (juce::FontOptions (size, bold ? juce::Font::bold : juce::Font::plain));
        g.drawFittedText (text, r.removeFromTop (height), juce::Justification::topLeft, 4, 1.0f);
    };

    if (s.mixLufsForMatching <= -70.0)
    {
        para ("Play your mix to see how Spotify will treat it.", 13.0f, Colours_::dimText, 40);
        return;
    }

    const juce::String modeName = juce::String (mode == refmatch::SpotifyMode::quiet ? "Quiet" : mode == refmatch::SpotifyMode::loud ? "Loud" : "Normal")
                                + " (" + juce::String ((int) target) + " LUFS)";

    juce::String headline;
    if (mixGain.limitedByPeak && mixGain.gainDb < 0.1)
        headline = "Spotify can't turn your track up.";
    else if (std::abs (mixGain.gainDb) < 0.1)
        headline = "Spotify won't change your level.";
    else
        headline = "Spotify will turn your track " + juce::String (mixGain.gainDb < 0 ? "DOWN " : "UP ")
                 + juce::String (std::abs (mixGain.gainDb), 1) + " dB";
    para (headline, 17.0f, Colours_::spotify, 26, true);
    para ("at the " + modeName + " setting" + (s.spotifyMode == refmatch::SpotifyMode::off ? " (the default)." : "."),
          12.5f, Colours_::dimText, 20);
    r.removeFromTop (4);

    if (mixGain.limitedByPeak)
        para ("It needs +" + juce::String (mixGain.wantedGainDb, 1) + " dB to reach the target, but "
                  + (mixGain.gainDb < 0.1 ? juce::String ("your peaks are already above -1 dBTP, so it adds none")
                                          : "only adds +" + juce::String (mixGain.gainDb, 1) + " dB before your peaks pass -1 dBTP")
                  + ". It will play "
                  + juce::String (mixGain.wantedGainDb - mixGain.gainDb, 1) + " dB quieter than other songs.",
              12.5f, Colours_::warning, 50);
    else if (mixGain.gainDb < -1.0)
        para ("Mastering louder than " + juce::String ((int) target)
                  + " LUFS won't make it louder on Spotify. It only costs you dynamics.",
              12.5f, Colours_::text, 36);
    else if (mixGain.usesLimiter)
        para ("Loud mode adds gain and runs Spotify's limiter at -1 dBFS. Listen for squashed transients.",
              12.5f, Colours_::text, 36);

    if (s.mix.truePeak > -1.0)
        para ("True peak " + juce::String (s.mix.truePeak, 1) + " dBTP. Spotify recommends -1 dBTP or lower"
                  + juce::String (s.mixLufsForMatching > -14.0 ? " (-2 dBTP for masters louder than -14 LUFS)" : "")
                  + " so the encoded stream doesn't distort.",
              12.5f, Colours_::warning, 50);

    if (s.refProfile.isValid() && s.ref.integrated > -70.0)
    {
        const auto refGain = refmatch::computeSpotifyGain (s.ref.integrated, s.ref.truePeak, mode);
        para ("Reference gets " + signedDb (refGain.gainDb) + ".", 12.5f, Colours_::reference, 20);
    }

    r.removeFromTop (4);
    if (s.spotifyMode == refmatch::SpotifyMode::off)
        para ("Pick a setting above to hear your mix and reference at Spotify's playback level.", 12.0f, Colours_::dimText, 34);
    else
        para ("Now hearing the Spotify level (mix " + signedDb (s.appliedMixGainDb) + ", ref " + signedDb (s.appliedRefGainDb)
                  + "). Monitoring only. Turn this off before you bounce.",
              12.0f, Colours_::warning, 34);

    if (s.mix.seconds < 30.0)
        para ("Spotify measures the whole song. Play it all for an exact number.", 11.5f, Colours_::dimText, 30);
}

//==============================================================================
void RefMatchEditor::timerCallback()
{
    snapshot = processor.getSnapshot();
    const int smoothingIndex = juce::jlimit (0, 4, smoothingBox.getSelectedItemIndex());
    spectrum.setData (snapshot, smoothingValues[smoothingIndex]);

    const bool monitorRef = processor.apvts.getRawParameterValue (ParamIDs::monitor)->load() > 0.5f;
    mixButton.setToggleState (! monitorRef, juce::dontSendNotification);
    refButton.setToggleState (monitorRef, juce::dontSendNotification);
    refButton.setEnabled (snapshot.refPlayable || monitorRef);
    restartButton.setEnabled (snapshot.refSource == RefSource::file && snapshot.refPlayable);

    learnButton.setToggleState (snapshot.learning, juce::dontSendNotification);
    learnButton.setButtonText (snapshot.learning ? "Learning..." : "Learn Mix");
    sidechainButton.setToggleState (snapshot.capturing, juce::dontSendNotification);
    sidechainButton.setButtonText (snapshot.capturing ? "Capturing..." : "Capture Sidechain");
    saveProfileButton.setEnabled (snapshot.refProfile.isValid());

    learnLabel.setText (snapshot.learnedSeconds > 0 ? "Learned " + duration (snapshot.learnedSeconds) + " of your mix"
                                                    : "Not learned yet",
                        juce::dontSendNotification);

    juce::String name = snapshot.refName.isNotEmpty() ? snapshot.refName : juce::String ("No reference loaded");
    refNameLabel.setText (name, juce::dontSendNotification);

    juce::String status = snapshot.status;
    if (status.isEmpty())
    {
        if (snapshot.refSource == RefSource::sidechain)
            status = snapshot.sidechainConnected ? (snapshot.capturing ? "Measuring sidechain input (audio is not stored)"
                                                                       : "Reference measured from sidechain")
                                                 : "Sidechain input not connected in your host";
        else if (snapshot.refSource == RefSource::file && ! snapshot.refPlayable && snapshot.refProfile.isValid())
            status = "Profile only: A/B listening needs the audio file";
        else if (snapshot.refPlayable && snapshot.refLengthSeconds > 0)
            status = duration (snapshot.refPositionSeconds) + " / " + duration (snapshot.refLengthSeconds)
                   + "   (A/B follows your transport)";
    }
    if (snapshot.latencySamples > 0 && snapshot.sampleRate > 0)
        status << "   Latency " << juce::String (1000.0 * snapshot.latencySamples / snapshot.sampleRate, 1) << " ms";
    statusLabel.setText (status, juce::dontSendNotification);

    repaint (loudnessArea);
    repaint (spotifyArea);
}

void RefMatchEditor::setMonitor (int index)
{
    if (auto* p = processor.apvts.getParameter (ParamIDs::monitor))
    {
        p->beginChangeGesture();
        p->setValueNotifyingHost (p->convertTo0to1 ((float) index));
        p->endChangeGesture();
    }
}

void RefMatchEditor::chooseReferenceFile()
{
    chooser = std::make_unique<juce::FileChooser> ("Choose a reference track",
                                                   juce::File::getSpecialLocation (juce::File::userMusicDirectory),
                                                   ReferenceLoader::wildcard());
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                          [this] (const juce::FileChooser& fc)
                          {
                              const auto f = fc.getResult();
                              if (f.existsAsFile())
                                  processor.loadReferenceFile (f);
                          });
}

void RefMatchEditor::saveProfile()
{
    chooser = std::make_unique<juce::FileChooser> ("Save reference profile",
                                                   juce::File::getSpecialLocation (juce::File::userDocumentsDirectory)
                                                       .getChildFile (snapshot.refName.isNotEmpty() ? snapshot.refName : "Reference")
                                                       .withFileExtension ("refmatch"),
                                                   "*.refmatch");
    chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::warnAboutOverwriting,
                          [this] (const juce::FileChooser& fc)
                          {
                              const auto f = fc.getResult();
                              if (f == juce::File())
                                  return;
                              juce::String error;
                              if (! processor.saveReferenceProfile (f.withFileExtension ("refmatch"), error))
                                  juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "RefMatch", error);
                          });
}

void RefMatchEditor::loadProfile()
{
    chooser = std::make_unique<juce::FileChooser> ("Load reference profile",
                                                   juce::File::getSpecialLocation (juce::File::userDocumentsDirectory),
                                                   "*.refmatch");
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                          [this] (const juce::FileChooser& fc)
                          {
                              const auto f = fc.getResult();
                              if (! f.existsAsFile())
                                  return;
                              juce::String error;
                              if (! processor.loadReferenceProfile (f, error))
                                  juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "RefMatch", error);
                          });
}
