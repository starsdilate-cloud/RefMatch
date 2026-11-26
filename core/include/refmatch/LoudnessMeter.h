#pragma once

#include <array>
#include <cstdint>
#include <vector>

namespace refmatch
{

/** Two-stage K-weighting filter from ITU-R BS.1770-4, valid at any sample rate. */
class KWeightingFilter
{
public:
    void prepare (double sampleRate);
    void reset() noexcept;
    float process (float x) noexcept;

private:
    struct Biquad
    {
        double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
        double z1 = 0, z2 = 0;
        double process (double x) noexcept
        {
            const double y = b0 * x + z1;
            z1 = b1 * x - a1 * y + z2;
            z2 = b2 * x - a2 * y;
            return y;
        }
    };
    Biquad shelf, highpass;
};

/** True-peak detector: 4x polyphase oversampling as described in BS.1770-4 Annex 2. */
class TruePeakDetector
{
public:
    void prepare (int numChannels);
    void reset() noexcept;
    void process (const float* const* channels, int numChannels, int numSamples) noexcept;

    /** Highest inter-sample peak seen since reset, as linear amplitude. */
    float getPeakLinear() const noexcept { return peak; }
    float getPeakDb() const noexcept;

private:
    static constexpr int phases = 4;
    static constexpr int tapsPerPhase = 16;
    std::array<std::array<float, tapsPerPhase>, phases> coeffs {};
    std::vector<std::array<float, tapsPerPhase>> history; // per channel
    std::vector<int> writePos;
    float peak = 0.0f;
    bool coeffsReady = false;
};

/** Real-time-safe loudness meter implementing ITU-R BS.1770-4 / EBU R128:
      - momentary loudness (400 ms)
      - short-term loudness (3 s)
      - gated integrated loudness
      - loudness range (EBU Tech 3342)
      - true peak (dBTP)

    All memory is allocated in prepare(); process() never allocates. */
class LoudnessMeter
{
public:
    static constexpr double silenceLufs = -144.0;

    void prepare (double sampleRate, int numChannels);
    void reset() noexcept;

    /** Feed audio. channels[c][i]. */
    void process (const float* const* channels, int numChannels, int numSamples) noexcept;

    double getMomentaryLufs() const noexcept;
    double getShortTermLufs() const noexcept;
    double getIntegratedLufs() const noexcept;
    double getLoudnessRange() const noexcept;
    double getTruePeakDb() const noexcept { return truePeak.getPeakDb(); }
    double getSamplePeakDb() const noexcept;

    /** Seconds of audio that have been measured since reset. */
    double getMeasuredSeconds() const noexcept { return (double) totalSamples / sampleRate; }

    /** Highest short-term loudness since reset. */
    double getMaxShortTermLufs() const noexcept { return maxShortTerm; }

private:
    static double energyToLufs (double energy) noexcept;
    void finishSubBlock() noexcept;

    double sampleRate = 48000.0;
    int channels = 0;
    std::vector<KWeightingFilter> filters;
    std::vector<double> channelWeights;
    TruePeakDetector truePeak;
    float samplePeak = 0.0f;

    // 100 ms sub-blocks; ring buffer covers the 3 s short-term window
    static constexpr int subBlocksShortTerm = 30;
    static constexpr int subBlocksMomentary = 4;
    int subBlockLength = 4800;
    int subBlockFill = 0;
    double subBlockEnergy = 0.0;
    std::array<double, subBlocksShortTerm> subBlockRing {};
    int ringPos = 0;
    int subBlocksSeen = 0;
    int64_t totalSamples = 0;
    double maxShortTerm = silenceLufs;

    // Histograms over -70 .. +10 LUFS, 0.01 LU resolution
    static constexpr double histMin = -70.0;
    static constexpr double histMax = 10.0;
    static constexpr double histStep = 0.01;
    static constexpr int histBins = (int) ((histMax - histMin) / histStep) + 1;
    std::vector<double> gatingEnergySum; // integrated: energy sum per bin
    std::vector<uint32_t> gatingCount;
    std::vector<uint32_t> shortTermCount; // LRA
    uint64_t totalGatingBlocks = 0;
    double totalGatingEnergy = 0.0;
    uint64_t totalShortTermBlocks = 0;
    double totalShortTermEnergy = 0.0;
};

/** Offline convenience: measure a whole buffer in one go. */
struct LoudnessReport
{
    double integratedLufs = LoudnessMeter::silenceLufs;
    double loudnessRange = 0.0;
    double truePeakDb = -144.0;
    double samplePeakDb = -144.0;
    double maxShortTermLufs = LoudnessMeter::silenceLufs;
    double seconds = 0.0;
};

LoudnessReport measureLoudness (const float* const* channels, int numChannels, int64_t numSamples, double sampleRate);

} // namespace refmatch
