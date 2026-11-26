#include "refmatch/LoudnessMeter.h"

#include <algorithm>
#include <cmath>

namespace refmatch
{

//==============================================================================
// K-weighting: coefficients derived from the analogue prototype so they are
// correct at any sample rate (matches the BS.1770 tables exactly at 48 kHz).
void KWeightingFilter::prepare (double fs)
{
    {
        const double f0 = 1681.974450955533;
        const double G = 3.999843853973347;
        const double Q = 0.7071752369554196;
        const double K = std::tan (M_PI * f0 / fs);
        const double Vh = std::pow (10.0, G / 20.0);
        const double Vb = std::pow (Vh, 0.4996667741545416);
        const double a0 = 1.0 + K / Q + K * K;
        shelf.b0 = (Vh + Vb * K / Q + K * K) / a0;
        shelf.b1 = 2.0 * (K * K - Vh) / a0;
        shelf.b2 = (Vh - Vb * K / Q + K * K) / a0;
        shelf.a1 = 2.0 * (K * K - 1.0) / a0;
        shelf.a2 = (1.0 - K / Q + K * K) / a0;
    }
    {
        const double f0 = 38.13547087602444;
        const double Q = 0.5003270373238773;
        const double K = std::tan (M_PI * f0 / fs);
        const double a0 = 1.0 + K / Q + K * K;
        highpass.b0 = 1.0;
        highpass.b1 = -2.0;
        highpass.b2 = 1.0;
        highpass.a1 = 2.0 * (K * K - 1.0) / a0;
        highpass.a2 = (1.0 - K / Q + K * K) / a0;
    }
    reset();
}

void KWeightingFilter::reset() noexcept
{
    shelf.z1 = shelf.z2 = highpass.z1 = highpass.z2 = 0.0;
}

float KWeightingFilter::process (float x) noexcept
{
    return (float) highpass.process (shelf.process ((double) x));
}

//==============================================================================
void TruePeakDetector::prepare (int numChannels)
{
    if (! coeffsReady)
    {
        // 64-tap windowed-sinc interpolator, split into 4 polyphase branches.
        constexpr int total = phases * tapsPerPhase;
        const double centre = (total - 1) / 2.0;
        const double cutoff = 0.92; // fraction of the original Nyquist
        const double beta = 7.0;    // Kaiser window

        auto besselI0 = [] (double x)
        {
            double sum = 1.0, term = 1.0;
            for (int k = 1; k < 30; ++k)
            {
                term *= (x / (2.0 * k)) * (x / (2.0 * k));
                sum += term;
            }
            return sum;
        };

        for (int n = 0; n < total; ++n)
        {
            const double t = (n - centre) / (double) phases;
            const double x = M_PI * cutoff * t;
            const double sinc = std::abs (x) < 1e-12 ? 1.0 : std::sin (x) / x;
            const double r = (n - centre) / centre;
            const double w = besselI0 (beta * std::sqrt (std::max (0.0, 1.0 - r * r))) / besselI0 (beta);
            coeffs[(size_t) (n % phases)][(size_t) (n / phases)] = (float) (cutoff * sinc * w);
        }
        coeffsReady = true;
    }

    history.assign ((size_t) numChannels, {});
    writePos.assign ((size_t) numChannels, 0);
    reset();
}

void TruePeakDetector::reset() noexcept
{
    for (auto& h : history)
        h.fill (0.0f);
    std::fill (writePos.begin(), writePos.end(), 0);
    peak = 0.0f;
}

void TruePeakDetector::process (const float* const* channels, int numChannels, int numSamples) noexcept
{
    numChannels = std::min (numChannels, (int) history.size());
    for (int c = 0; c < numChannels; ++c)
    {
        auto& h = history[(size_t) c];
        int pos = writePos[(size_t) c];
        const float* in = channels[c];

        for (int i = 0; i < numSamples; ++i)
        {
            h[(size_t) pos] = in[i];
            peak = std::max (peak, std::abs (in[i]));

            for (int p = 0; p < phases; ++p)
            {
                float acc = 0.0f;
                int idx = pos;
                for (int k = 0; k < tapsPerPhase; ++k)
                {
                    acc += coeffs[(size_t) p][(size_t) k] * h[(size_t) idx];
                    idx = (idx == 0) ? tapsPerPhase - 1 : idx - 1;
                }
                peak = std::max (peak, std::abs (acc));
            }

            pos = (pos + 1) % tapsPerPhase;
        }
        writePos[(size_t) c] = pos;
    }
}

float TruePeakDetector::getPeakDb() const noexcept
{
    return peak > 0.0f ? 20.0f * std::log10 (peak) : -144.0f;
}

//==============================================================================
double LoudnessMeter::energyToLufs (double energy) noexcept
{
    return energy > 1e-20 ? -0.691 + 10.0 * std::log10 (energy) : silenceLufs;
}

void LoudnessMeter::prepare (double fs, int numChannels)
{
    sampleRate = fs;
    channels = numChannels;
    filters.assign ((size_t) numChannels, {});
    for (auto& f : filters)
        f.prepare (fs);

    // BS.1770 channel weights for 5.1 order L R C LFE Ls Rs (LFE excluded).
    channelWeights.assign ((size_t) numChannels, 1.0);
    if (numChannels >= 6)
    {
        channelWeights[3] = 0.0;
        channelWeights[4] = 1.41;
        channelWeights[5] = 1.41;
    }

    truePeak.prepare (numChannels);
    subBlockLength = std::max (1, (int) std::lround (fs * 0.1));

    gatingEnergySum.assign ((size_t) histBins, 0.0);
    gatingCount.assign ((size_t) histBins, 0);
    shortTermCount.assign ((size_t) histBins, 0);
    reset();
}

void LoudnessMeter::reset() noexcept
{
    for (auto& f : filters)
        f.reset();
    truePeak.reset();
    samplePeak = 0.0f;
    subBlockFill = 0;
    subBlockEnergy = 0.0;
    subBlockRing.fill (0.0);
    ringPos = 0;
    subBlocksSeen = 0;
    totalSamples = 0;
    maxShortTerm = silenceLufs;
    std::fill (gatingEnergySum.begin(), gatingEnergySum.end(), 0.0);
    std::fill (gatingCount.begin(), gatingCount.end(), 0u);
    std::fill (shortTermCount.begin(), shortTermCount.end(), 0u);
    totalGatingBlocks = 0;
    totalGatingEnergy = 0.0;
    totalShortTermBlocks = 0;
    totalShortTermEnergy = 0.0;
}

void LoudnessMeter::process (const float* const* in, int numChannels, int numSamples) noexcept
{
    numChannels = std::min (numChannels, channels);
    truePeak.process (in, numChannels, numSamples);

    int i = 0;
    while (i < numSamples)
    {
        const int todo = std::min (numSamples - i, subBlockLength - subBlockFill);
        for (int c = 0; c < numChannels; ++c)
        {
            const double w = channelWeights[(size_t) c];
            auto& filter = filters[(size_t) c];
            const float* x = in[c] + i;
            double sum = 0.0;
            for (int n = 0; n < todo; ++n)
            {
                samplePeak = std::max (samplePeak, std::abs (x[n]));
                const double y = filter.process (x[n]);
                sum += y * y;
            }
            subBlockEnergy += w * sum;
        }
        subBlockFill += todo;
        i += todo;
        totalSamples += todo;

        if (subBlockFill >= subBlockLength)
            finishSubBlock();
    }
}

void LoudnessMeter::finishSubBlock() noexcept
{
    subBlockRing[(size_t) ringPos] = subBlockEnergy / (double) subBlockLength;
    ringPos = (ringPos + 1) % subBlocksShortTerm;
    subBlockEnergy = 0.0;
    subBlockFill = 0;
    ++subBlocksSeen;

    auto addToHistogram = [] (double lufs) -> int
    {
        if (lufs < histMin)
            return -1;
        return std::min (histBins - 1, (int) std::lround ((lufs - histMin) / histStep));
    };

    if (subBlocksSeen >= subBlocksMomentary)
    {
        // 400 ms gating block, 75 % overlap (a new one every 100 ms)
        double e = 0.0;
        for (int k = 1; k <= subBlocksMomentary; ++k)
            e += subBlockRing[(size_t) ((ringPos - k + subBlocksShortTerm) % subBlocksShortTerm)];
        e /= subBlocksMomentary;

        const int bin = addToHistogram (energyToLufs (e));
        if (bin >= 0)
        {
            gatingEnergySum[(size_t) bin] += e;
            ++gatingCount[(size_t) bin];
            totalGatingEnergy += e;
            ++totalGatingBlocks;
        }
    }

    if (subBlocksSeen >= subBlocksShortTerm)
    {
        double e = 0.0;
        for (double v : subBlockRing)
            e += v;
        e /= subBlocksShortTerm;
        const double st = energyToLufs (e);
        maxShortTerm = std::max (maxShortTerm, st);

        const int bin = addToHistogram (st);
        if (bin >= 0)
        {
            ++shortTermCount[(size_t) bin];
            totalShortTermEnergy += e;
            ++totalShortTermBlocks;
        }
    }
}

double LoudnessMeter::getMomentaryLufs() const noexcept
{
    double e = 0.0;
    for (int k = 1; k <= subBlocksMomentary; ++k)
        e += subBlockRing[(size_t) ((ringPos - k + subBlocksShortTerm) % subBlocksShortTerm)];
    return energyToLufs (e / subBlocksMomentary);
}

double LoudnessMeter::getShortTermLufs() const noexcept
{
    double e = 0.0;
    for (double v : subBlockRing)
        e += v;
    return energyToLufs (e / subBlocksShortTerm);
}

double LoudnessMeter::getIntegratedLufs() const noexcept
{
    if (totalGatingBlocks == 0)
        return silenceLufs;

    const double relativeGate = energyToLufs (totalGatingEnergy / (double) totalGatingBlocks) - 10.0;
    const int firstBin = std::max (0, (int) std::ceil ((relativeGate - histMin) / histStep - 0.5));

    double sum = 0.0;
    uint64_t count = 0;
    for (int b = firstBin; b < histBins; ++b)
    {
        sum += gatingEnergySum[(size_t) b];
        count += gatingCount[(size_t) b];
    }
    return count > 0 ? energyToLufs (sum / (double) count) : silenceLufs;
}

double LoudnessMeter::getLoudnessRange() const noexcept
{
    if (totalShortTermBlocks == 0)
        return 0.0;

    const double relativeGate = energyToLufs (totalShortTermEnergy / (double) totalShortTermBlocks) - 20.0;
    const int firstBin = std::max (0, (int) std::ceil ((relativeGate - histMin) / histStep - 0.5));

    uint64_t count = 0;
    for (int b = firstBin; b < histBins; ++b)
        count += shortTermCount[(size_t) b];
    if (count == 0)
        return 0.0;

    auto percentile = [&] (double p)
    {
        const auto target = (uint64_t) std::floor (p * (double) (count - 1));
        uint64_t seen = 0;
        for (int b = firstBin; b < histBins; ++b)
        {
            seen += shortTermCount[(size_t) b];
            if (seen > target)
                return histMin + b * histStep;
        }
        return histMax;
    };

    return std::max (0.0, percentile (0.95) - percentile (0.10));
}

double LoudnessMeter::getSamplePeakDb() const noexcept
{
    return samplePeak > 0.0f ? 20.0 * std::log10 (samplePeak) : -144.0;
}

//==============================================================================
LoudnessReport measureLoudness (const float* const* channels, int numChannels, int64_t numSamples, double sampleRate)
{
    LoudnessMeter meter;
    meter.prepare (sampleRate, numChannels);

    constexpr int chunk = 4096;
    std::vector<const float*> ptrs ((size_t) numChannels);
    for (int64_t pos = 0; pos < numSamples; pos += chunk)
    {
        const int n = (int) std::min<int64_t> (chunk, numSamples - pos);
        for (int c = 0; c < numChannels; ++c)
            ptrs[(size_t) c] = channels[c] + pos;
        meter.process (ptrs.data(), numChannels, n);
    }

    LoudnessReport r;
    r.integratedLufs = meter.getIntegratedLufs();
    r.loudnessRange = meter.getLoudnessRange();
    r.truePeakDb = meter.getTruePeakDb();
    r.samplePeakDb = meter.getSamplePeakDb();
    r.maxShortTermLufs = meter.getMaxShortTermLufs();
    r.seconds = meter.getMeasuredSeconds();
    return r;
}

} // namespace refmatch
