#pragma once

#include "refmatch/FFT.h"
#include "refmatch/LoudnessMeter.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace refmatch
{

/** A long-term average spectrum on a fixed log-frequency grid (1/24 octave,
    20 Hz - 20 kHz). The grid does not depend on sample rate or FFT size, so
    profiles taken from a file, a live input or a saved profile are comparable. */
struct SpectrumProfile
{
    static constexpr double minHz = 20.0;
    static constexpr int pointsPerOctave = 24;
    static constexpr int numPoints = 240;

    static double frequencyAt (int index) noexcept;
    static double indexForFrequency (double hz) noexcept;

    std::vector<float> powerDb; // numPoints values, empty when invalid
    double secondsAnalysed = 0.0;

    bool isValid() const noexcept { return (int) powerDb.size() == numPoints; }

    /** Linear interpolation in dB at an arbitrary frequency (clamped at the ends). */
    float valueAt (double hz) const noexcept;

    /** Returns a copy smoothed with a fractional-octave window (power domain). */
    SpectrumProfile smoothed (double octaves) const;
};

/** Everything we keep about a reference track: no audio, only measurements. */
struct ReferenceProfile
{
    std::string name;
    SpectrumProfile spectrum;
    LoudnessReport loudness;

    std::string serialise() const;
    static std::optional<ReferenceProfile> deserialise (const std::string& text);
};

/** Streaming FFT analyser producing a long-term (energy) average spectrum plus a
    short-time smoothed spectrum for display. Real-time safe after prepare(). */
class SpectrumAnalyzer
{
public:
    void prepare (double sampleRate);
    void reset() noexcept;

    /** Feed mono samples. */
    void process (const float* mono, int numSamples) noexcept;

    /** Frames that contributed to the long-term average (silence is gated out). */
    int64_t getAveragedFrameCount() const noexcept { return frames; }
    double getAveragedSeconds() const noexcept;

    /** Fast copies of the raw bin data so callers can hold a lock only briefly. */
    void copyAverageBins (std::vector<double>& dest) const;
    void copyRecentBins (std::vector<double>& dest) const;

    int getFftSize() const noexcept { return fftSize; }
    double getSampleRate() const noexcept { return sampleRate; }

    /** Convert per-bin power (already averaged) to a grid profile. */
    static SpectrumProfile binsToProfile (const std::vector<double>& bins, double sampleRate, int fftSize);

    SpectrumProfile getAverageProfile() const;
    SpectrumProfile getRecentProfile() const;

    /** One-shot offline analysis of a mono buffer. */
    static SpectrumProfile analyse (const float* mono, int64_t numSamples, double sampleRate);

private:
    void processFrame() noexcept;

    double sampleRate = 48000.0;
    int fftSize = 8192;
    int hop = 4096;
    std::unique_ptr<FFT> fft;
    std::vector<float> window;
    double windowPowerNorm = 1.0;
    std::vector<float> input;
    int inputPos = 0;
    int samplesSinceFrame = 0;
    std::vector<std::complex<double>> work;
    std::vector<double> sum;
    std::vector<double> recent;
    double recentCoeff = 0.8;
    int64_t frames = 0;
};

} // namespace refmatch
