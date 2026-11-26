#include "ReferenceTrack.h"

#include <refmatch/LoudnessMeter.h>

namespace
{
    constexpr double maxSeconds = 15.0 * 60.0;

    // One manager per thread: AudioFormatManager isn't thread-safe and loads run
    // on a background thread while the wildcard is read on the message thread.
    juce::AudioFormatManager& formats()
    {
        thread_local juce::AudioFormatManager manager;
        thread_local bool registered = false;
        if (! registered)
        {
            manager.registerBasicFormats();
            registered = true;
        }
        return manager;
    }
}

juce::String ReferenceLoader::wildcard()
{
    return formats().getWildcardForAllFormats();
}

std::optional<LoadedReference> ReferenceLoader::load (const juce::File& file, juce::String& error)
{
    std::unique_ptr<juce::AudioFormatReader> reader (formats().createReaderFor (file));
    if (reader == nullptr)
    {
        error = "Can't read " + file.getFileName() + " (unsupported or damaged file).";
        return std::nullopt;
    }

    if (reader->sampleRate <= 0 || reader->lengthInSamples <= 0)
    {
        error = file.getFileName() + " contains no audio.";
        return std::nullopt;
    }

    const auto maxLength = (juce::int64) (maxSeconds * reader->sampleRate);
    const auto length = (int) juce::jmin (reader->lengthInSamples, maxLength);

    auto audio = std::make_shared<ReferenceAudio>();
    audio->sampleRate = reader->sampleRate;
    audio->buffer.setSize (2, length);

    // Read stereo; mono files are duplicated, >2 channels use the first two.
    const bool mono = reader->numChannels == 1;
    if (! reader->read (&audio->buffer, 0, length, 0, true, ! mono))
    {
        error = "Failed while decoding " + file.getFileName() + ".";
        return std::nullopt;
    }
    if (mono)
        audio->buffer.copyFrom (1, 0, audio->buffer, 0, 0, length);

    LoadedReference result;
    result.file = file;

    auto& p = result.profile;
    p.name = file.getFileNameWithoutExtension().toStdString();

    const float* channels[] = { audio->buffer.getReadPointer (0), audio->buffer.getReadPointer (1) };
    p.loudness = refmatch::measureLoudness (channels, 2, length, audio->sampleRate);

    std::vector<float> monoMix ((size_t) length);
    for (int i = 0; i < length; ++i)
        monoMix[(size_t) i] = 0.5f * (channels[0][i] + channels[1][i]);
    p.spectrum = refmatch::SpectrumAnalyzer::analyse (monoMix.data(), length, audio->sampleRate);

    if (! p.spectrum.isValid())
    {
        error = file.getFileName() + " is silent, so there's nothing to match.";
        return std::nullopt;
    }

    result.nativeAudio = std::move (audio);
    return result;
}

std::shared_ptr<const ReferenceAudio> ReferenceLoader::resample (const ReferenceAudio& source, double targetRate)
{
    if (std::abs (source.sampleRate - targetRate) < 0.5)
        return std::make_shared<ReferenceAudio> (source);

    const double ratio = source.sampleRate / targetRate;
    const int outLength = (int) std::floor (source.buffer.getNumSamples() / ratio);

    auto out = std::make_shared<ReferenceAudio>();
    out->sampleRate = targetRate;
    out->buffer.setSize (2, juce::jmax (1, outLength));
    out->buffer.clear();

    // ResamplingAudioSource low-pass filters when downsampling, so a 96 kHz
    // reference played in a 44.1 kHz session doesn't alias.
    juce::AudioBuffer<float> copy (source.buffer);
    juce::MemoryAudioSource memory (copy, false, false);
    juce::ResamplingAudioSource resampler (&memory, false, 2);
    resampler.setResamplingRatio (ratio);
    resampler.prepareToPlay (8192, targetRate);

    for (int pos = 0; pos < outLength; pos += 8192)
    {
        const int n = juce::jmin (8192, outLength - pos);
        juce::AudioSourceChannelInfo info (&out->buffer, pos, n);
        resampler.getNextAudioBlock (info);
    }
    resampler.releaseResources();
    return out;
}
