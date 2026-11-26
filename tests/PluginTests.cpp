// Integration test: drives the real plug-in processor the way a host would.
//  - loads a reference file (written to a temp WAV)
//  - learns a mix, checks the match EQ moves it toward the reference
//  - checks level match, Spotify preview gains, latency, A/B output and state recall
//  - renders the editor to a PNG
//  - fuzzes block sizes / parameter changes for NaNs

#include "../plugin/Source/PluginEditor.h"
#include "../plugin/Source/PluginProcessor.h"

#include <random>

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter();

static int failures = 0;
static void check (bool ok, const juce::String& what)
{
    std::printf ("  %s %s\n", ok ? "ok  " : "FAIL", what.toRawUTF8());
    if (! ok) ++failures;
}

static void pump (int ms)
{
    juce::MessageManager::getInstance()->runDispatchLoopUntil (ms);
}

// Coloured noise: one-pole tilt filter on white noise
static void makeNoise (juce::AudioBuffer<float>& b, float gain, float tiltCoeff, unsigned seed)
{
    std::mt19937 rng (seed);
    std::normal_distribution<float> d (0.0f, 1.0f);
    for (int c = 0; c < b.getNumChannels(); ++c)
    {
        float z = 0.0f;
        auto* x = b.getWritePointer (c);
        for (int i = 0; i < b.getNumSamples(); ++i)
        {
            const float w = d (rng);
            z = tiltCoeff * z + (1.0f - std::abs (tiltCoeff)) * w; // >0: darker, <0: brighter
            x[i] = gain * (tiltCoeff == 0.0f ? w : z * 3.0f);
        }
    }
}

static void process (RefMatchProcessor& p, juce::AudioBuffer<float>& source, int blockSize, int64_t& pos, double seconds, double fs)
{
    juce::AudioBuffer<float> io (2, blockSize);
    juce::MidiBuffer midi;
    const auto total = (int64_t) (seconds * fs);
    for (int64_t done = 0; done < total; done += blockSize)
    {
        for (int c = 0; c < 2; ++c)
            for (int i = 0; i < blockSize; ++i)
                io.setSample (c, i, source.getSample (c, (int) ((pos + i) % source.getNumSamples())));
        pos += blockSize;
        p.processBlock (io, midi);
        if ((done / blockSize) % 40 == 0)
            pump (1);
    }
}

static double avgCurve (const std::vector<float>& c, double lo, double hi)
{
    double s = 0; int n = 0;
    for (int i = 0; i < refmatch::SpectrumProfile::numPoints; ++i)
    {
        const double f = refmatch::SpectrumProfile::frequencyAt (i);
        if (f >= lo && f <= hi) { s += c[(size_t) i]; ++n; }
    }
    return n ? s / n : 0;
}

static void setParam (RefMatchProcessor& p, const char* id, float value)
{
    auto* param = p.apvts.getParameter (id);
    param->setValueNotifyingHost (param->convertTo0to1 (value));
}

int main()
{
    juce::ScopedJuceInitialiser_GUI init;
    const double fs = 48000.0;
    const int block = 512;

    std::unique_ptr<RefMatchProcessor> p (dynamic_cast<RefMatchProcessor*> (createPluginFilter()));
    p->setPlayConfigDetails (2, 2, fs, block);
    p->prepareToPlay (fs, block);

    std::printf ("Reference file\n");
    // Reference: darker and louder than the mix
    const auto refFile = juce::File::createTempFile (".wav");
    {
        juce::AudioBuffer<float> ref (2, (int) fs * 20);
        makeNoise (ref, 0.25f, 0.9f, 7);
        juce::WavAudioFormat wav;
        std::unique_ptr<juce::OutputStream> os (refFile.createOutputStream().release());
        std::unique_ptr<juce::AudioFormatWriter> w (wav.createWriterFor (os.get(), fs, 2, 24, {}, 0));
        check (w != nullptr, "write temp reference WAV");
        os.release();
        w->writeFromAudioSampleBuffer (ref, 0, ref.getNumSamples());
    }
    p->loadReferenceFile (refFile);
    for (int i = 0; i < 200 && ! p->getSnapshot().refPlayable; ++i)
        pump (50);
    auto snap = p->getSnapshot();
    check (snap.refProfile.isValid(), "reference analysed");
    check (snap.refPlayable, "reference ready for A/B playback");
    check (snap.ref.integrated > -40 && snap.ref.integrated < 0, "reference loudness " + juce::String (snap.ref.integrated, 1) + " LUFS");

    std::printf ("Learn mix + match EQ\n");
    juce::AudioBuffer<float> mix (2, (int) fs * 10);
    makeNoise (mix, 0.05f, 0.0f, 3); // white = much brighter than the reference
    int64_t pos = 0;
    p->setLearning (true);
    process (*p, mix, block, pos, 8.0, fs);
    pump (600);
    p->setLearning (false);
    pump (200);
    snap = p->getSnapshot();
    check (snap.mixLearned.isValid(), "mix learned (" + juce::String (snap.learnedSeconds, 1) + " s)");
    const double lowBoost = avgCurve (snap.matchCurve, 60, 200);
    const double highCut = avgCurve (snap.matchCurve, 4000, 12000);
    check (lowBoost > 1.0 && highCut < -1.0, "curve boosts lows (" + juce::String (lowBoost, 1) + " dB) and cuts highs ("
                                              + juce::String (highCut, 1) + " dB) toward a darker reference");
    double peak = 0;
    for (float v : snap.matchCurve) peak = std::max (peak, (double) std::abs (v));
    check (peak <= 6.01, "curve respects 6 dB default limit (peak " + juce::String (peak, 2) + ")");

    // Applying the EQ should move the processed mix's spectrum toward the reference.
    process (*p, mix, block, pos, 6.0, fs);
    pump (100);
    snap = p->getSnapshot();
    {
        auto tiltDiff = [] (const refmatch::SpectrumProfile& a)
        { return a.smoothed (1.0).valueAt (100) - a.smoothed (1.0).valueAt (8000); };
        const double before = tiltDiff (snap.mixLearned);
        const double after = tiltDiff (snap.mixLive);
        const double target = tiltDiff (snap.refProfile);
        check (std::abs (after - target) < std::abs (before - target),
               "processed mix tilt " + juce::String (after, 1) + " dB is closer to reference " + juce::String (target, 1)
                   + " than unprocessed " + juce::String (before, 1));
    }

    std::printf ("Latency\n");
    check (p->getLatencySamples() == 240, "min-phase latency = limiter lookahead only (" + juce::String (p->getLatencySamples()) + ")");
    setParam (*p, ParamIDs::phase, 1.0f);
    pump (200);
    check (p->getLatencySamples() == 240 + refmatch::recommendedFilterLength (fs) / 2,
           "linear-phase latency reported (" + juce::String (p->getLatencySamples()) + ")");
    setParam (*p, ParamIDs::phase, 0.0f);
    pump (200);

    std::printf ("Level match + Spotify\n");
    // The EQ changed the mix's loudness, so re-measure it (as a user would press Reset).
    p->resetMixMeter();
    process (*p, mix, block, pos, 10.0, fs);
    pump (200);
    snap = p->getSnapshot();
    check (std::abs (snap.appliedRefGainDb - (snap.mixLufsForMatching - snap.ref.integrated)) < 0.05,
           "reference level-matched by " + juce::String (snap.appliedRefGainDb, 1) + " dB");
    setParam (*p, ParamIDs::spotify, 2.0f); // Normal
    process (*p, mix, block, pos, 1.0, fs);
    pump (200);
    snap = p->getSnapshot();
    const auto expect = refmatch::computeSpotifyGain (snap.mixLufsForMatching, snap.mix.truePeak, refmatch::SpotifyMode::normal);
    check (std::abs (snap.appliedMixGainDb - expect.gainDb) < 0.2, "Spotify Normal gain on mix " + juce::String (snap.appliedMixGainDb, 1) + " dB");
    check (snap.appliedRefGainDb < 0, "Spotify turns louder reference down " + juce::String (snap.appliedRefGainDb, 1) + " dB");

    // Output loudness with preview on should land at -14 LUFS (mix wasn't peak-limited)
    {
        refmatch::LoudnessMeter m; m.prepare (fs, 2);
        juce::AudioBuffer<float> io (2, block); juce::MidiBuffer midi;
        for (int b = 0; b < (int) (8 * fs / block); ++b)
        {
            for (int c = 0; c < 2; ++c)
                for (int i = 0; i < block; ++i)
                    io.setSample (c, i, mix.getSample (c, (int) ((pos + i) % mix.getNumSamples())));
            pos += block;
            p->processBlock (io, midi);
            if (b > 40) m.process (io.getArrayOfReadPointers(), 2, block);
            if (b % 40 == 0) pump (1);
        }
        const double outLufs = m.getIntegratedLufs();
        const bool capped = expect.limitedByPeak;
        check (capped || std::abs (outLufs + 14.0) < 0.5, "preview output at " + juce::String (outLufs, 1) + " LUFS (target -14)");
    }

    std::printf ("Spotify Loud limiter\n");
    setParam (*p, ParamIDs::spotify, 3.0f);
    pump (200);
    {
        juce::AudioBuffer<float> io (2, block); juce::MidiBuffer midi;
        float maxOut = 0;
        for (int b = 0; b < 200; ++b)
        {
            for (int c = 0; c < 2; ++c)
                for (int i = 0; i < block; ++i)
                    io.setSample (c, i, mix.getSample (c, (int) ((pos + i) % mix.getNumSamples())) * 6.0f);
            pos += block;
            p->processBlock (io, midi);
            if (b > 20) maxOut = std::max (maxOut, io.getMagnitude (0, block));
        }
        check (juce::Decibels::gainToDecibels (maxOut) <= -0.99f, "Loud mode output peak " + juce::String (juce::Decibels::gainToDecibels (maxOut), 2) + " dBFS");
    }
    setParam (*p, ParamIDs::spotify, 0.0f);
    pump (200);

    std::printf ("A/B monitoring\n");
    {
        setParam (*p, ParamIDs::monitor, 1.0f);
        juce::AudioBuffer<float> io (2, block); juce::MidiBuffer midi;
        double refEnergy = 0;
        for (int b = 0; b < 100; ++b)
        {
            io.clear(); // silent mix input: anything we hear is the reference
            p->processBlock (io, midi);
            if (b > 10) refEnergy += io.getRMSLevel (0, 0, block);
        }
        check (refEnergy > 0.01, "REF monitoring plays the reference");
        setParam (*p, ParamIDs::monitor, 0.0f);
        for (int b = 0; b < 20; ++b) { io.clear(); p->processBlock (io, midi); }
        io.clear(); p->processBlock (io, midi);
        check (io.getMagnitude (0, block) < 1e-6f, "MIX monitoring: silence in, silence out");
    }

    std::printf ("State recall\n");
    {
        setParam (*p, ParamIDs::amount, 80.0f);
        juce::MemoryBlock state;
        p->getStateInformation (state);
        std::unique_ptr<RefMatchProcessor> q (dynamic_cast<RefMatchProcessor*> (createPluginFilter()));
        q->setPlayConfigDetails (2, 2, fs, block);
        q->prepareToPlay (fs, block);
        q->setStateInformation (state.getData(), (int) state.getSize());
        for (int i = 0; i < 200 && ! q->getSnapshot().refPlayable; ++i)
            pump (50);
        pump (200);
        auto qs = q->getSnapshot();
        check (std::abs (q->apvts.getRawParameterValue (ParamIDs::amount)->load() - 80.0f) < 0.01f, "parameters restored");
        check (qs.mixLearned.isValid() && qs.refProfile.isValid(), "learned mix + reference profile restored");
        check (qs.refPlayable, "reference audio re-opened from file");
        double maxDiff = 0;
        const auto ps = p->getSnapshot();
        for (size_t i = 0; i < qs.matchCurve.size(); ++i)
            maxDiff = std::max (maxDiff, (double) std::abs (qs.matchCurve[i] - ps.matchCurve[i]));
        check (maxDiff < 0.01, "restored match curve identical");
    }

    std::printf ("Profile save/load\n");
    {
        const auto prof = juce::File::createTempFile (".refmatch");
        juce::String err;
        check (p->saveReferenceProfile (prof, err), "save profile");
        check (p->loadReferenceProfile (prof, err), "load profile");
        pump (200);
        check (p->getSnapshot().refProfile.isValid() && ! p->getSnapshot().refPlayable, "profile-only reference (no audio)");
        prof.deleteFile();
    }

    std::printf ("Robustness\n");
    {
        std::mt19937 rng (99);
        std::uniform_int_distribution<int> sizes (1, 4096);
        juce::MidiBuffer midi;
        bool finite = true;
        p->setLearning (true);
        for (int iter = 0; iter < 300; ++iter)
        {
            const int n = sizes (rng);
            juce::AudioBuffer<float> io (2, n);
            for (int c = 0; c < 2; ++c)
                for (int i = 0; i < n; ++i)
                    io.setSample (c, i, mix.getSample (c, (int) ((pos + i) % mix.getNumSamples())));
            pos += n;
            if (iter % 25 == 0)
            {
                setParam (*p, ParamIDs::amount, (float) (iter % 100));
                setParam (*p, ParamIDs::phase, (float) ((iter / 25) % 2));
                setParam (*p, ParamIDs::spotify, (float) ((iter / 25) % 4));
                setParam (*p, ParamIDs::monitor, (float) ((iter / 50) % 2));
                pump (5);
            }
            p->processBlock (io, midi);
            for (int c = 0; c < 2; ++c)
                for (int i = 0; i < n; ++i)
                    if (! std::isfinite (io.getSample (c, i))) finite = false;
        }
        p->setLearning (false);
        check (finite, "random block sizes + automation: output always finite");

        // mono layout
        std::unique_ptr<RefMatchProcessor> m (dynamic_cast<RefMatchProcessor*> (createPluginFilter()));
        auto layout = m->getBusesLayout();
        layout.inputBuses.getReference (0) = juce::AudioChannelSet::mono();
        layout.outputBuses.getReference (0) = juce::AudioChannelSet::mono();
        check (m->setBusesLayout (layout), "mono layout accepted");
        m->prepareToPlay (44100, 256);
        juce::AudioBuffer<float> io (m->getTotalNumInputChannels() > 1 ? m->getTotalNumInputChannels() : 1, 256);
        makeNoise (io, 0.1f, 0.0f, 5);
        m->processBlock (io, midi);
        check (std::isfinite (io.getSample (0, 100)), "mono processing");
    }

    std::printf ("Editor\n");
    {
        setParam (*p, ParamIDs::spotify, 2.0f);
        setParam (*p, ParamIDs::amount, 60.0f);
        p->loadReferenceFile (refFile);
        for (int i = 0; i < 200 && ! p->getSnapshot().refPlayable; ++i) pump (50);
        // learn a bit again so the view has everything
        p->clearLearnedMix();
        p->setLearning (true);
        process (*p, mix, block, pos, 6.0, fs);
        pump (600);
        p->setLearning (false);
        process (*p, mix, block, pos, 2.0, fs);
        pump (300);

        std::unique_ptr<juce::AudioProcessorEditor> ed (p->createEditor());
        ed->setSize (1120, 720);
        pump (300);
        auto img = ed->createComponentSnapshot (ed->getLocalBounds(), true, 2.0f);
        const auto out = juce::File::getCurrentWorkingDirectory().getChildFile ("editor.png");
        out.deleteFile();
        juce::FileOutputStream fos (out);
        juce::PNGImageFormat png;
        check (png.writeImageToStream (img, fos), "editor rendered to " + out.getFullPathName());
        ed.reset();
    }

    p.reset();
    refFile.deleteFile();
    std::printf ("\n%s (%d failures)\n", failures == 0 ? "ALL PASSED" : "FAILED", failures);
    return failures == 0 ? 0 : 1;
}
