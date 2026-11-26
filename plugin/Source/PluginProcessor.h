#pragma once

#include "ReferenceTrack.h"

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_dsp/juce_dsp.h>

#include <refmatch/LoudnessMeter.h>
#include <refmatch/MatchEQ.h>
#include <refmatch/Spectrum.h>
#include <refmatch/SpotifyPreview.h>

#include <atomic>

namespace ParamIDs
{
    inline constexpr const char* matchOn     = "matchOn";
    inline constexpr const char* amount      = "amount";
    inline constexpr const char* smoothing   = "smoothing";
    inline constexpr const char* maxBoost    = "maxBoost";
    inline constexpr const char* maxCut      = "maxCut";
    inline constexpr const char* lowHz       = "lowHz";
    inline constexpr const char* highHz      = "highHz";
    inline constexpr const char* phase       = "phase";
    inline constexpr const char* levelMatch  = "levelMatch";
    inline constexpr const char* monitor     = "monitor";
    inline constexpr const char* spotify     = "spotify";
    inline constexpr const char* outputGain  = "outputGain";
}

struct MeterValues
{
    double momentary = -144, shortTerm = -144, integrated = -144;
    double lra = 0, truePeak = -144, samplePeak = -144, seconds = 0;
    bool valid() const noexcept { return integrated > -70.0; }
};

enum class RefSource { none, file, sidechain };

/** Everything the editor needs to draw one frame. */
struct DisplaySnapshot
{
    refmatch::SpectrumProfile mixLearned, mixLive, refProfile, refLive;
    std::vector<float> matchCurve;
    MeterValues mix, ref;
    double mixLufsForMatching = -144; // integrated, or short-term while integrated settles
    double learnedSeconds = 0;
    bool learning = false, capturing = false, loading = false, sidechainConnected = false;
    RefSource refSource = RefSource::none;
    juce::String refName, status;
    bool refPlayable = false;
    double refPositionSeconds = 0, refLengthSeconds = 0;
    refmatch::SpotifyGain spotifyMix, spotifyRef;
    refmatch::SpotifyMode spotifyMode = refmatch::SpotifyMode::off;
    double limiterReductionDb = 0;
    double appliedMixGainDb = 0, appliedRefGainDb = 0;
    int latencySamples = 0;
    double sampleRate = 48000;
};

class RefMatchProcessor : public juce::AudioProcessor, private juce::Timer
{
public:
    RefMatchProcessor();
    ~RefMatchProcessor() override;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout&) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return JucePlugin_Name; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.2; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;

    juce::AudioProcessorValueTreeState apvts;

    //==============================================================================
    // Editor actions (message thread only)
    void loadReferenceFile (const juce::File& file);
    bool saveReferenceProfile (const juce::File& file, juce::String& error) const;
    bool loadReferenceProfile (const juce::File& file, juce::String& error);
    void setSidechainCapture (bool shouldCapture);
    void setLearning (bool shouldLearn);
    void clearLearnedMix();
    void resetMixMeter();
    void restartReference() { restartRequested = true; }
    bool hasReferenceProfile() const { return referenceProfile.spectrum.isValid(); }

    DisplaySnapshot getSnapshot();

private:
    void timerCallback() override;
    void updateMatchFilter();
    void updateGains();
    void applyLoadedReference (LoadedReference&& loaded);
    void schedulePlaybackResample();
    void setPlaybackAudio (std::shared_ptr<const ReferenceAudio> audio);
    double mixLufsForMatching (const MeterValues& m) const;
    MeterValues readMeter (const refmatch::LoudnessMeter& m) const;
    float param (const char* id) const { return apvts.getRawParameterValue (id)->load(); }

    static juce::AudioProcessorValueTreeState::ParameterLayout createLayout();

    //==============================================================================
    // Audio-thread state
    double currentSampleRate = 48000.0;
    int preparedChannels = 0;
    int preparedBlockSize = 512;
    juce::dsp::Convolution matchFilter;
    refmatch::SpotifyLimiter limiter;
    juce::SmoothedValue<float> outputGain, mixGain, refGain, refBlend;
    juce::AudioBuffer<float> refScratch;
    std::vector<float> monoScratch;
    juce::int64 refPlayPosition = 0;
    std::atomic<juce::int64> refPositionForUi { 0 };
    std::atomic<bool> restartRequested { false };
    std::atomic<const ReferenceAudio*> playbackAudio { nullptr };

    // Analysis (guarded by analysisLock; audio thread holds it briefly per block)
    juce::SpinLock analysisLock;
    refmatch::LoudnessMeter mixMeter, refMeter;
    refmatch::SpectrumAnalyzer mixLearn, mixDisplay, refLearn, refDisplay;
    std::atomic<bool> learning { false }, capturing { false }, sidechainActive { false };
    std::atomic<bool> resetMixMeterRequested { false };

    // Gains computed on the message thread, applied on the audio thread
    std::atomic<float> mixGainTargetDb { 0.0f }, refGainTargetDb { 0.0f };
    std::atomic<bool> limiterEnabled { false };

    //==============================================================================
    // Message-thread state
    RefSource refSource = RefSource::none;
    refmatch::ReferenceProfile referenceProfile;
    refmatch::SpectrumProfile learnedMix;
    juce::File referenceFile;
    std::shared_ptr<const ReferenceAudio> nativeReference;
    std::shared_ptr<const ReferenceAudio> playbackHolder, previousPlaybackHolder;
    std::vector<float> matchCurve;
    int profileVersion = 0;
    juce::String matchKey;
    juce::String statusMessage;
    bool loading = false;
    refmatch::SpotifyGain lastSpotifyMix, lastSpotifyRef;
    double lastMixGainDb = 0, lastRefGainDb = 0;

    juce::CriticalSection pendingLock;
    std::optional<LoadedReference> pendingReference;
    std::shared_ptr<const ReferenceAudio> pendingPlayback;
    juce::String pendingError;
    std::atomic<int> loadGeneration { 0 };
    int refreshTick = 0;

    // Keep last: destroyed first, so background jobs finish before members go away.
    juce::ThreadPool backgroundJobs { 1 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (RefMatchProcessor)
};
