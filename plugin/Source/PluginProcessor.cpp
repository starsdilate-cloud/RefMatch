#include "PluginProcessor.h"
#include "PluginEditor.h"

namespace
{
    const juce::StringArray smoothingNames { "1/12 oct", "1/6 oct", "1/3 oct", "1/2 oct", "1 oct" };
    constexpr double smoothingValues[] = { 1.0 / 12, 1.0 / 6, 1.0 / 3, 1.0 / 2, 1.0 };

    float dbToGain (float db) { return juce::Decibels::decibelsToGain (db, -144.0f); }

    juce::String profileToString (const refmatch::SpectrumProfile& spectrum)
    {
        refmatch::ReferenceProfile p;
        p.name = "mix";
        p.spectrum = spectrum;
        return p.serialise();
    }
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout RefMatchProcessor::createLayout()
{
    using namespace juce;
    std::vector<std::unique_ptr<RangedAudioParameter>> p;

    auto hz = [] (float v, int) { return v >= 1000.0f ? String (v / 1000.0f, 1) + " kHz" : String (roundToInt (v)) + " Hz"; };
    auto db = [] (float v, int) { return String (v, 1) + " dB"; };

    p.push_back (std::make_unique<AudioParameterBool> (ParameterID { ParamIDs::matchOn, 1 }, "Match EQ", true));
    p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { ParamIDs::amount, 1 }, "Match Amount",
        NormalisableRange<float> (0.0f, 100.0f, 1.0f), 50.0f,
        AudioParameterFloatAttributes().withLabel ("%")));
    p.push_back (std::make_unique<AudioParameterChoice> (ParameterID { ParamIDs::smoothing, 1 }, "Smoothing", smoothingNames, 2));
    p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { ParamIDs::maxBoost, 1 }, "Max Boost",
        NormalisableRange<float> (0.0f, 12.0f, 0.1f), 6.0f,
        AudioParameterFloatAttributes().withStringFromValueFunction (db)));
    p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { ParamIDs::maxCut, 1 }, "Max Cut",
        NormalisableRange<float> (0.0f, 12.0f, 0.1f), 6.0f,
        AudioParameterFloatAttributes().withStringFromValueFunction (db)));

    NormalisableRange<float> lowRange (20.0f, 500.0f, 1.0f);
    lowRange.setSkewForCentre (80.0f);
    p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { ParamIDs::lowHz, 1 }, "Match Low Limit", lowRange, 40.0f,
        AudioParameterFloatAttributes().withStringFromValueFunction (hz)));

    NormalisableRange<float> highRange (2000.0f, 20000.0f, 10.0f);
    highRange.setSkewForCentre (8000.0f);
    p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { ParamIDs::highHz, 1 }, "Match High Limit", highRange, 16000.0f,
        AudioParameterFloatAttributes().withStringFromValueFunction (hz)));

    p.push_back (std::make_unique<AudioParameterChoice> (ParameterID { ParamIDs::phase, 1 }, "Phase",
        StringArray { "Minimum phase", "Linear phase" }, 0));
    p.push_back (std::make_unique<AudioParameterBool> (ParameterID { ParamIDs::levelMatch, 1 }, "Level Match", true));
    p.push_back (std::make_unique<AudioParameterChoice> (ParameterID { ParamIDs::monitor, 1 }, "Monitor",
        StringArray { "Mix", "Reference" }, 0));
    p.push_back (std::make_unique<AudioParameterChoice> (ParameterID { ParamIDs::spotify, 1 }, "Spotify Preview",
        StringArray { "Off", "Quiet (-19 LUFS)", "Normal (-14 LUFS)", "Loud (-11 LUFS)" }, 0));
    p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { ParamIDs::outputGain, 1 }, "Output Gain",
        NormalisableRange<float> (-24.0f, 24.0f, 0.1f), 0.0f,
        AudioParameterFloatAttributes().withStringFromValueFunction (db)));

    return { p.begin(), p.end() };
}

RefMatchProcessor::RefMatchProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput ("Input", juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)
                          .withInput ("Reference (sidechain)", juce::AudioChannelSet::stereo(), false)),
      apvts (*this, nullptr, "RefMatchParams", createLayout())
{
    matchCurve.assign ((size_t) refmatch::SpectrumProfile::numPoints, 0.0f);
    startTimerHz (15);
}

RefMatchProcessor::~RefMatchProcessor()
{
    stopTimer();
    backgroundJobs.removeAllJobs (true, 10000);
}

bool RefMatchProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto in = layouts.getMainInputChannelSet();
    const auto out = layouts.getMainOutputChannelSet();
    if (in != out)
        return false;
    if (out != juce::AudioChannelSet::mono() && out != juce::AudioChannelSet::stereo())
        return false;

    if (layouts.inputBuses.size() > 1)
    {
        const auto sc = layouts.getChannelSet (true, 1);
        if (! sc.isDisabled() && sc != juce::AudioChannelSet::mono() && sc != juce::AudioChannelSet::stereo())
            return false;
    }
    return true;
}

//==============================================================================
void RefMatchProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    const int channels = juce::jmax (1, getMainBusNumOutputChannels());
    const bool rateChanged = std::abs (sampleRate - currentSampleRate) > 0.5;
    currentSampleRate = sampleRate;
    preparedBlockSize = juce::jmax (1, samplesPerBlock);

    juce::dsp::ProcessSpec spec { sampleRate, (juce::uint32) juce::jmax (1, samplesPerBlock), (juce::uint32) channels };
    matchFilter.prepare (spec);
    limiter.prepare (sampleRate, channels);

    {
        const juce::SpinLock::ScopedLockType lock (analysisLock);
        // Keep running measurements across transport restarts; only rebuild when the format changes.
        if (rateChanged || channels != preparedChannels)
        {
            preparedChannels = channels;
            mixMeter.prepare (sampleRate, channels);
            refMeter.prepare (sampleRate, 2);
            mixLearn.prepare (sampleRate);
            mixDisplay.prepare (sampleRate);
            refLearn.prepare (sampleRate);
            refDisplay.prepare (sampleRate);
        }
    }

    for (auto* s : { &outputGain, &mixGain, &refGain, &refBlend })
        s->reset (sampleRate, 0.05);
    outputGain.setCurrentAndTargetValue (dbToGain (param (ParamIDs::outputGain)));
    mixGain.setCurrentAndTargetValue (dbToGain (mixGainTargetDb.load()));
    refGain.setCurrentAndTargetValue (dbToGain (refGainTargetDb.load()));
    refBlend.setCurrentAndTargetValue (param (ParamIDs::monitor) > 0.5f ? 1.0f : 0.0f);

    refScratch.setSize (2, juce::jmax (1, samplesPerBlock));
    monoScratch.assign ((size_t) juce::jmax (1, samplesPerBlock), 0.0f);

    if (juce::MessageManager::existsAndIsCurrentThread())
    {
        matchKey = {}; // IR is designed for a specific sample rate
        updateMatchFilter();
        if (nativeReference != nullptr && (playbackHolder == nullptr || std::abs (playbackHolder->sampleRate - sampleRate) > 0.5))
            schedulePlaybackResample();
    }
}

void RefMatchProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;

    auto main = getBusBuffer (buffer, false, 0);
    const int numCh = main.getNumChannels();
    const int n = buffer.getNumSamples();
    if (numCh == 0 || n == 0)
        return;

    for (int c = getTotalNumInputChannels(); c < getTotalNumOutputChannels(); ++c)
        buffer.clear (c, 0, n);

    // Hosts occasionally send bigger blocks than promised.
    if ((int) monoScratch.size() < n)
        monoScratch.resize ((size_t) n);
    if (refScratch.getNumSamples() < n)
        refScratch.setSize (2, n, false, false, true);

    juce::AudioBuffer<float> sidechain;
    if (getBusCount (true) > 1 && getBus (true, 1)->isEnabled())
        sidechain = getBusBuffer (buffer, true, 1);
    const bool haveSidechain = sidechain.getNumChannels() > 0;

    auto toMono = [&] (const juce::AudioBuffer<float>& src)
    {
        const int chs = src.getNumChannels();
        const float scale = 1.0f / (float) chs;
        for (int i = 0; i < n; ++i)
        {
            float s = 0.0f;
            for (int c = 0; c < chs; ++c)
                s += src.getSample (c, i);
            monoScratch[(size_t) i] = s * scale;
        }
    };

    // 1. Learn the mix spectrum *before* the match EQ so the EQ doesn't chase itself.
    if (learning.load())
    {
        toMono (main);
        const juce::SpinLock::ScopedLockType lock (analysisLock);
        mixLearn.process (monoScratch.data(), n);
    }

    // 2. Match EQ (the IR is an identity impulse when matching is off)
    {
        // juce::dsp::Convolution must never see more than the prepared block size,
        // and some hosts send larger blocks than they announced, so chunk it.
        juce::dsp::AudioBlock<float> block (main);
        for (int start = 0; start < n; start += preparedBlockSize)
        {
            auto sub = block.getSubBlock ((size_t) start, (size_t) juce::jmin (preparedBlockSize, n - start));
            matchFilter.process (juce::dsp::ProcessContextReplacing<float> (sub));
        }
    }

    // 3. Output gain
    outputGain.setTargetValue (dbToGain (param (ParamIDs::outputGain)));
    if (outputGain.isSmoothing())
    {
        for (int i = 0; i < n; ++i)
        {
            const float g = outputGain.getNextValue();
            for (int c = 0; c < numCh; ++c)
                main.getWritePointer (c)[i] *= g;
        }
    }
    else
        main.applyGain (outputGain.getTargetValue());

    // 4. Meters + live spectra (this is what you'd bounce)
    {
        toMono (main);
        const juce::SpinLock::ScopedLockType lock (analysisLock);
        if (resetMixMeterRequested.exchange (false))
            mixMeter.reset();
        mixMeter.process (main.getArrayOfReadPointers(), numCh, n);
        mixDisplay.process (monoScratch.data(), n);
    }

    // 5. Sidechain reference: analysed live; nothing is stored except the measurements.
    if (haveSidechain)
    {
        toMono (sidechain);
        const juce::SpinLock::ScopedLockType lock (analysisLock);
        refDisplay.process (monoScratch.data(), n);
        if (capturing.load())
        {
            refLearn.process (monoScratch.data(), n);
            refMeter.process (sidechain.getArrayOfReadPointers(), juce::jmin (2, sidechain.getNumChannels()), n);
        }
    }

    // 6. Build the reference signal for A/B listening
    refBlend.setTargetValue (param (ParamIDs::monitor) > 0.5f ? 1.0f : 0.0f);
    const bool refAudible = refBlend.getCurrentValue() > 0.0f || refBlend.getTargetValue() > 0.0f;
    bool haveRef = false;

    if (refAudible)
    {
        if (sidechainActive.load())
        {
            if (haveSidechain)
            {
                for (int c = 0; c < 2; ++c)
                    refScratch.copyFrom (c, 0, sidechain, juce::jmin (c, sidechain.getNumChannels() - 1), 0, n);
                haveRef = true;
            }
        }
        else if (const auto* ref = playbackAudio.load())
        {
            bool transportRolling = true;
            if (auto* head = getPlayHead())
                if (auto pos = head->getPosition())
                    transportRolling = pos->getIsPlaying();

            if (restartRequested.exchange (false))
                refPlayPosition = 0;

            const int len = ref->buffer.getNumSamples();
            if (transportRolling && len > 0)
            {
                for (int done = 0; done < n;)
                {
                    refPlayPosition %= len;
                    const int todo = juce::jmin (n - done, (int) (len - refPlayPosition));
                    for (int c = 0; c < 2; ++c)
                        refScratch.copyFrom (c, done, ref->buffer, c, (int) refPlayPosition, todo);
                    refPlayPosition += todo;
                    done += todo;
                }
                haveRef = true;
            }
            refPositionForUi = refPlayPosition;
        }
    }

    // 7. Mix / reference crossfade with level-match and Spotify gains
    mixGain.setTargetValue (dbToGain (mixGainTargetDb.load()));
    refGain.setTargetValue (dbToGain (refGainTargetDb.load()));

    for (int i = 0; i < n; ++i)
    {
        const float blend = refBlend.getNextValue();
        const float gm = mixGain.getNextValue() * (1.0f - blend);
        const float gr = refGain.getNextValue() * blend;
        for (int c = 0; c < numCh; ++c)
        {
            float* d = main.getWritePointer (c);
            float refSample = 0.0f;
            if (haveRef)
                refSample = numCh == 1 ? 0.5f * (refScratch.getSample (0, i) + refScratch.getSample (1, i))
                                       : refScratch.getSample (juce::jmin (c, 1), i);
            d[i] = d[i] * gm + refSample * gr;
        }
    }

    // 8. Spotify "Loud" limiter (always runs so latency stays constant)
    if (limiterEnabled.load())
        limiter.process (main.getArrayOfWritePointers(), numCh, n);
    else
    {
        // Same delay, no gain change, so switching modes doesn't shift timing.
        limiter.processDelayOnly (main.getArrayOfWritePointers(), numCh, n);
    }
}

//==============================================================================
void RefMatchProcessor::timerCallback()
{
    // Pick up background job results
    {
        std::optional<LoadedReference> loaded;
        std::shared_ptr<const ReferenceAudio> playback;
        juce::String error;
        {
            const juce::ScopedLock sl (pendingLock);
            std::swap (loaded, pendingReference);
            std::swap (playback, pendingPlayback);
            std::swap (error, pendingError);
        }
        if (loaded)
            applyLoadedReference (std::move (*loaded));
        if (playback != nullptr && nativeReference != nullptr)
        {
            setPlaybackAudio (playback);
            loading = false;
            statusMessage = {};
        }
        if (error.isNotEmpty())
        {
            loading = false;
            statusMessage = error;
        }
    }

    // Refresh learned profiles a couple of times a second while learning/capturing
    static constexpr int refreshTicks = 7;
    if (++refreshTick >= refreshTicks)
    {
        refreshTick = 0;
        std::vector<double> bins;
        double fs = currentSampleRate;
        int fftSize = 0;
        double seconds = 0;

        if (learning.load())
        {
            {
                const juce::SpinLock::ScopedLockType lock (analysisLock);
                mixLearn.copyAverageBins (bins);
                fftSize = mixLearn.getFftSize();
                seconds = mixLearn.getAveragedSeconds();
            }
            if (seconds > 0.5)
            {
                learnedMix = refmatch::SpectrumAnalyzer::binsToProfile (bins, fs, fftSize);
                learnedMix.secondsAnalysed = seconds;
                ++profileVersion;
            }
        }

        if (capturing.load())
        {
            MeterValues m;
            {
                const juce::SpinLock::ScopedLockType lock (analysisLock);
                refLearn.copyAverageBins (bins);
                fftSize = refLearn.getFftSize();
                seconds = refLearn.getAveragedSeconds();
                m = readMeter (refMeter);
            }
            if (seconds > 0.5)
            {
                referenceProfile.spectrum = refmatch::SpectrumAnalyzer::binsToProfile (bins, fs, fftSize);
                referenceProfile.spectrum.secondsAnalysed = seconds;
                referenceProfile.loudness.integratedLufs = m.integrated;
                referenceProfile.loudness.loudnessRange = m.lra;
                referenceProfile.loudness.truePeakDb = m.truePeak;
                referenceProfile.loudness.samplePeakDb = m.samplePeak;
                referenceProfile.loudness.seconds = m.seconds;
                ++profileVersion;
            }
        }
    }

    updateMatchFilter();
    updateGains();
}

void RefMatchProcessor::updateMatchFilter()
{
    const bool on = param (ParamIDs::matchOn) > 0.5f;
    const int smoothingIndex = juce::jlimit (0, 4, (int) param (ParamIDs::smoothing));
    const auto phase = param (ParamIDs::phase) > 0.5f ? refmatch::PhaseMode::linear : refmatch::PhaseMode::minimum;

    refmatch::MatchSettings s;
    s.amount = param (ParamIDs::amount) / 100.0;
    s.smoothingOctaves = smoothingValues[smoothingIndex];
    s.maxBoostDb = param (ParamIDs::maxBoost);
    s.maxCutDb = param (ParamIDs::maxCut);
    s.lowHz = param (ParamIDs::lowHz);
    s.highHz = param (ParamIDs::highHz);

    const bool canMatch = on && learnedMix.isValid() && referenceProfile.spectrum.isValid();

    juce::String key;
    key << (int) canMatch << "|" << (int) phase << "|" << currentSampleRate;
    if (canMatch)
        key << "|" << profileVersion << "|" << s.amount << "|" << smoothingIndex << "|" << s.maxBoostDb
            << "|" << s.maxCutDb << "|" << s.lowHz << "|" << s.highHz;
    if (key == matchKey)
        return;
    matchKey = key;

    const int length = refmatch::recommendedFilterLength (currentSampleRate);
    std::vector<float> ir;
    if (canMatch)
    {
        matchCurve = refmatch::computeMatchCurve (learnedMix, referenceProfile.spectrum, s);
        ir = refmatch::designMatchFilter (matchCurve, currentSampleRate, length, phase);
    }
    else
    {
        matchCurve.assign ((size_t) refmatch::SpectrumProfile::numPoints, 0.0f);
        ir = refmatch::makeIdentityFilter (length, phase);
    }

    juce::AudioBuffer<float> irBuffer (1, (int) ir.size());
    std::copy (ir.begin(), ir.end(), irBuffer.getWritePointer (0));
    matchFilter.loadImpulseResponse (std::move (irBuffer), currentSampleRate,
                                     juce::dsp::Convolution::Stereo::no,
                                     juce::dsp::Convolution::Trim::no,
                                     juce::dsp::Convolution::Normalise::no);

    const int lookahead = (int) std::lround (0.005 * currentSampleRate);
    const int latency = refmatch::filterLatency (length, phase) + lookahead;
    if (latency != getLatencySamples())
        setLatencySamples (latency);
}

double RefMatchProcessor::mixLufsForMatching (const MeterValues& m) const
{
    // Integrated loudness is the right number, but it needs a few seconds to mean anything.
    if (m.seconds >= 3.0 && m.integrated > -70.0)
        return m.integrated;
    if (m.shortTerm > -70.0)
        return m.shortTerm;
    return -144.0;
}

void RefMatchProcessor::updateGains()
{
    MeterValues mix;
    {
        const juce::SpinLock::ScopedLockType lock (analysisLock);
        mix = readMeter (mixMeter);
    }

    const double mixLufs = mixLufsForMatching (mix);
    const double refLufs = referenceProfile.spectrum.isValid() ? referenceProfile.loudness.integratedLufs : -144.0;
    const auto mode = (refmatch::SpotifyMode) juce::jlimit (0, 3, (int) param (ParamIDs::spotify));

    lastSpotifyMix = refmatch::computeSpotifyGain (mixLufs, mix.truePeak, mode);
    lastSpotifyRef = refmatch::computeSpotifyGain (refLufs, referenceProfile.loudness.truePeakDb, mode);

    double mixDb = 0.0, refDb = 0.0;
    if (mode != refmatch::SpotifyMode::off)
    {
        // Hear both exactly as Spotify would play them
        mixDb = lastSpotifyMix.gainDb;
        refDb = lastSpotifyRef.gainDb;
    }
    else if (param (ParamIDs::levelMatch) > 0.5f && mixLufs > -70.0 && refLufs > -70.0)
    {
        // Bring the reference to your mix's loudness so you compare tone, not volume
        refDb = juce::jlimit (-40.0, 24.0, mixLufs - refLufs);
    }

    lastMixGainDb = mixDb;
    lastRefGainDb = refDb;
    mixGainTargetDb = (float) mixDb;
    refGainTargetDb = (float) refDb;
    limiterEnabled = mode == refmatch::SpotifyMode::loud;
}

MeterValues RefMatchProcessor::readMeter (const refmatch::LoudnessMeter& m) const
{
    MeterValues v;
    v.momentary = m.getMomentaryLufs();
    v.shortTerm = m.getShortTermLufs();
    v.integrated = m.getIntegratedLufs();
    v.lra = m.getLoudnessRange();
    v.truePeak = m.getTruePeakDb();
    v.samplePeak = m.getSamplePeakDb();
    v.seconds = m.getMeasuredSeconds();
    return v;
}

//==============================================================================
void RefMatchProcessor::loadReferenceFile (const juce::File& file)
{
    setSidechainCapture (false);
    loading = true;
    statusMessage = "Analysing " + file.getFileName() + "...";
    const int generation = ++loadGeneration;
    const double targetRate = currentSampleRate;

    backgroundJobs.addJob ([this, file, generation, targetRate]
    {
        juce::String error;
        auto loaded = ReferenceLoader::load (file, error);
        std::shared_ptr<const ReferenceAudio> playback;
        if (loaded)
            playback = ReferenceLoader::resample (*loaded->nativeAudio, targetRate);

        const juce::ScopedLock sl (pendingLock);
        if (generation != loadGeneration)
            return; // superseded by a newer load
        if (loaded)
        {
            pendingReference = std::move (loaded);
            pendingPlayback = std::move (playback);
        }
        else
            pendingError = error;
    });
}

void RefMatchProcessor::applyLoadedReference (LoadedReference&& loaded)
{
    referenceFile = loaded.file;
    nativeReference = loaded.nativeAudio;
    referenceProfile = std::move (loaded.profile);
    refSource = RefSource::file;
    sidechainActive = false;
    ++profileVersion;
    restartRequested = true;
}

void RefMatchProcessor::schedulePlaybackResample()
{
    if (nativeReference == nullptr)
        return;
    setPlaybackAudio (nullptr);
    loading = true;
    statusMessage = "Preparing reference for " + juce::String (currentSampleRate / 1000.0, 1) + " kHz...";

    auto source = nativeReference;
    const double rate = currentSampleRate;
    const int generation = loadGeneration.load();
    backgroundJobs.addJob ([this, source, rate, generation]
    {
        auto playback = ReferenceLoader::resample (*source, rate);
        const juce::ScopedLock sl (pendingLock);
        if (generation == loadGeneration)
            pendingPlayback = std::move (playback);
    });
}

void RefMatchProcessor::setPlaybackAudio (std::shared_ptr<const ReferenceAudio> audio)
{
    // The audio thread only sees a raw pointer; we keep the previous buffer alive
    // for one more swap so it can never be freed while a block is still reading it.
    playbackAudio = audio.get();
    previousPlaybackHolder = std::move (playbackHolder);
    playbackHolder = std::move (audio);
}

bool RefMatchProcessor::saveReferenceProfile (const juce::File& file, juce::String& error) const
{
    if (! referenceProfile.spectrum.isValid())
    {
        error = "There's no reference to save yet.";
        return false;
    }
    if (! file.replaceWithText (referenceProfile.serialise()))
    {
        error = "Couldn't write " + file.getFullPathName();
        return false;
    }
    return true;
}

bool RefMatchProcessor::loadReferenceProfile (const juce::File& file, juce::String& error)
{
    auto p = refmatch::ReferenceProfile::deserialise (file.loadFileAsString().toStdString());
    if (! p)
    {
        error = file.getFileName() + " isn't a RefMatch profile.";
        return false;
    }
    setSidechainCapture (false);
    ++loadGeneration; // cancel any file load in flight
    loading = false;
    statusMessage = {};
    referenceProfile = std::move (*p);
    referenceFile = juce::File();
    nativeReference = nullptr;
    setPlaybackAudio (nullptr);
    refSource = RefSource::file;
    sidechainActive = false;
    ++profileVersion;
    return true;
}

void RefMatchProcessor::setSidechainCapture (bool shouldCapture)
{
    if (shouldCapture == capturing.load())
        return;

    if (shouldCapture)
    {
        ++loadGeneration;
        loading = false;
        {
            const juce::SpinLock::ScopedLockType lock (analysisLock);
            refLearn.reset();
            refMeter.reset();
        }
        referenceProfile = {};
        referenceProfile.name = "Sidechain capture";
        referenceFile = juce::File();
        nativeReference = nullptr;
        setPlaybackAudio (nullptr);
        refSource = RefSource::sidechain;
        sidechainActive = true;
        statusMessage = {};
        ++profileVersion;
    }
    capturing = shouldCapture;
}

void RefMatchProcessor::setLearning (bool shouldLearn)
{
    if (shouldLearn && ! learning.load() && ! learnedMix.isValid())
    {
        const juce::SpinLock::ScopedLockType lock (analysisLock);
        mixLearn.reset();
    }
    learning = shouldLearn;
}

void RefMatchProcessor::clearLearnedMix()
{
    {
        const juce::SpinLock::ScopedLockType lock (analysisLock);
        mixLearn.reset();
    }
    learnedMix = {};
    ++profileVersion;
}

void RefMatchProcessor::resetMixMeter()
{
    resetMixMeterRequested = true;
}

DisplaySnapshot RefMatchProcessor::getSnapshot()
{
    DisplaySnapshot s;
    std::vector<double> mixBins, refBins;
    int mixFft = 0, refFft = 0;
    {
        const juce::SpinLock::ScopedLockType lock (analysisLock);
        mixDisplay.copyRecentBins (mixBins);
        refDisplay.copyRecentBins (refBins);
        mixFft = mixDisplay.getFftSize();
        refFft = refDisplay.getFftSize();
        s.mix = readMeter (mixMeter);
        s.learnedSeconds = learning.load() ? mixLearn.getAveragedSeconds() : learnedMix.secondsAnalysed;
    }

    s.mixLive = refmatch::SpectrumAnalyzer::binsToProfile (mixBins, currentSampleRate, mixFft);
    s.sidechainConnected = getBusCount (true) > 1 && getBus (true, 1)->isEnabled();
    if (refSource == RefSource::sidechain && s.sidechainConnected)
        s.refLive = refmatch::SpectrumAnalyzer::binsToProfile (refBins, currentSampleRate, refFft);

    s.mixLearned = learnedMix;
    s.refProfile = referenceProfile.spectrum;
    s.matchCurve = matchCurve;
    s.mixLufsForMatching = mixLufsForMatching (s.mix);

    const auto& L = referenceProfile.loudness;
    s.ref.integrated = L.integratedLufs;
    s.ref.lra = L.loudnessRange;
    s.ref.truePeak = L.truePeakDb;
    s.ref.samplePeak = L.samplePeakDb;
    s.ref.shortTerm = L.maxShortTermLufs; // for a file we show the loudest 3 s section
    s.ref.seconds = L.seconds;

    s.learning = learning.load();
    s.capturing = capturing.load();
    s.loading = loading;
    s.refSource = refSource;
    s.refName = referenceProfile.spectrum.isValid() || refSource == RefSource::sidechain
                    ? juce::String (referenceProfile.name) : juce::String();
    s.status = statusMessage;
    s.refPlayable = playbackHolder != nullptr || refSource == RefSource::sidechain;
    if (playbackHolder != nullptr)
    {
        s.refLengthSeconds = playbackHolder->buffer.getNumSamples() / playbackHolder->sampleRate;
        s.refPositionSeconds = (double) refPositionForUi.load() / playbackHolder->sampleRate;
    }
    s.spotifyMode = (refmatch::SpotifyMode) juce::jlimit (0, 3, (int) param (ParamIDs::spotify));
    s.spotifyMix = lastSpotifyMix;
    s.spotifyRef = lastSpotifyRef;
    s.limiterReductionDb = limiter.getGainReductionDb();
    s.appliedMixGainDb = lastMixGainDb;
    s.appliedRefGainDb = lastRefGainDb;
    s.latencySamples = getLatencySamples();
    s.sampleRate = currentSampleRate;
    return s;
}

//==============================================================================
void RefMatchProcessor::getStateInformation (juce::MemoryBlock& dest)
{
    juce::XmlElement root ("RefMatchState");
    if (auto params = apvts.copyState().createXml())
        root.addChildElement (params.release());

    auto* extra = root.createNewChildElement ("Session");
    extra->setAttribute ("refSource", (int) refSource);
    extra->setAttribute ("refFile", referenceFile.getFullPathName());
    if (referenceProfile.spectrum.isValid())
        extra->setAttribute ("refProfile", juce::String (referenceProfile.serialise()));
    if (learnedMix.isValid())
        extra->setAttribute ("mixProfile", profileToString (learnedMix));

    copyXmlToBinary (root, dest);
}

void RefMatchProcessor::setStateInformation (const void* data, int size)
{
    auto root = getXmlFromBinary (data, size);
    if (root == nullptr || ! root->hasTagName ("RefMatchState"))
        return;

    if (auto* params = root->getChildByName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*params));

    if (auto* extra = root->getChildByName ("Session"))
    {
        if (auto mix = refmatch::ReferenceProfile::deserialise (extra->getStringAttribute ("mixProfile").toStdString()))
            learnedMix = mix->spectrum;

        if (auto ref = refmatch::ReferenceProfile::deserialise (extra->getStringAttribute ("refProfile").toStdString()))
        {
            referenceProfile = std::move (*ref);
            refSource = RefSource::file;
        }
        ++profileVersion;

        // Re-open the reference audio for A/B if the file is still there.
        const juce::File file (extra->getStringAttribute ("refFile"));
        if ((RefSource) extra->getIntAttribute ("refSource") == RefSource::file && file.existsAsFile())
            loadReferenceFile (file);
        else if ((RefSource) extra->getIntAttribute ("refSource") == RefSource::sidechain)
        {
            refSource = RefSource::sidechain;
            sidechainActive = true;
        }
    }
}

juce::AudioProcessorEditor* RefMatchProcessor::createEditor()
{
    return new RefMatchEditor (*this);
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new RefMatchProcessor();
}
