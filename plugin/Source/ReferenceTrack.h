#pragma once

#include <juce_audio_formats/juce_audio_formats.h>
#include <refmatch/Spectrum.h>

#include <memory>
#include <optional>

/** Decoded reference audio at one sample rate, shared read-only with the audio thread. */
struct ReferenceAudio
{
    juce::AudioBuffer<float> buffer; // always 2 channels
    double sampleRate = 0.0;
};

/** Result of loading a reference file: the audio (kept only in memory, for A/B
    listening) plus the measurements the match EQ and level match use. */
struct LoadedReference
{
    juce::File file;
    std::shared_ptr<const ReferenceAudio> nativeAudio;
    refmatch::ReferenceProfile profile;
};

namespace ReferenceLoader
{
    /** Formats the loader can open, for a FileChooser pattern. */
    juce::String wildcard();

    /** Decode and analyse a file. Runs on a background thread. */
    std::optional<LoadedReference> load (const juce::File& file, juce::String& error);

    /** High-quality sample rate conversion for playback at the host rate. */
    std::shared_ptr<const ReferenceAudio> resample (const ReferenceAudio& source, double targetRate);
}
