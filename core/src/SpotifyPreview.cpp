#include "refmatch/SpotifyPreview.h"

#include <algorithm>
#include <cmath>

namespace refmatch
{

double spotifyTargetLufs (SpotifyMode mode) noexcept
{
    switch (mode)
    {
        case SpotifyMode::quiet: return -19.0;
        case SpotifyMode::loud:  return -11.0;
        case SpotifyMode::normal:
        case SpotifyMode::off:
        default:                 return -14.0;
    }
}

const char* spotifyModeName (SpotifyMode mode) noexcept
{
    switch (mode)
    {
        case SpotifyMode::quiet:  return "Quiet (-19 LUFS)";
        case SpotifyMode::normal: return "Normal (-14 LUFS)";
        case SpotifyMode::loud:   return "Loud (-11 LUFS)";
        case SpotifyMode::off:
        default:                  return "Off";
    }
}

SpotifyGain computeSpotifyGain (double integratedLufs, double truePeakDb, SpotifyMode mode) noexcept
{
    SpotifyGain g;
    if (mode == SpotifyMode::off || integratedLufs <= -70.0)
        return g;

    g.wantedGainDb = spotifyTargetLufs (mode) - integratedLufs;
    g.gainDb = g.wantedGainDb;

    if (g.wantedGainDb > 0.0)
    {
        if (mode == SpotifyMode::loud)
        {
            g.usesLimiter = true;
        }
        else
        {
            const double headroom = std::max (0.0, -1.0 - truePeakDb);
            if (g.wantedGainDb > headroom)
            {
                g.gainDb = headroom;
                g.limitedByPeak = true;
            }
        }
    }
    return g;
}

//==============================================================================
void SpotifyLimiter::prepare (double sampleRate, int numChannels)
{
    lookahead = std::max (1, (int) std::lround (0.005 * sampleRate));
    // The gain must fall within the lookahead window, so the attack smoothing is short.
    attackCoeff = 1.0 - std::exp (-1.0 / (0.001 * sampleRate));
    releaseCoeff = 1.0 - std::exp (-1.0 / (0.100 * sampleRate));
    delay.assign ((size_t) numChannels, std::vector<float> ((size_t) lookahead, 0.0f));
    targets.assign ((size_t) lookahead + 1, 1.0); // covers the delayed sample too
    reset();
}

void SpotifyLimiter::reset() noexcept
{
    gain = 1.0;
    pos = 0;
    targetPos = 0;
    for (auto& d : delay)
        std::fill (d.begin(), d.end(), 0.0f);
    std::fill (targets.begin(), targets.end(), 1.0);
}

void SpotifyLimiter::process (float* const* ch, int numChannels, int numSamples) noexcept
{
    numChannels = std::min (numChannels, (int) delay.size());
    for (int i = 0; i < numSamples; ++i)
    {
        double peak = 0.0;
        for (int c = 0; c < numChannels; ++c)
            peak = std::max (peak, (double) std::abs (ch[c][i]));
        targets[(size_t) targetPos] = peak > threshold ? threshold / peak : 1.0;
        targetPos = (targetPos + 1) % (int) targets.size();

        // lowest gain needed anywhere in the lookahead window
        double needed = 1.0;
        for (double t : targets)
            needed = std::min (needed, t);

        gain += (needed - gain) * (needed < gain ? attackCoeff : releaseCoeff);
        const double g = std::min (gain, needed); // never let a peak through

        for (int c = 0; c < numChannels; ++c)
        {
            auto& d = delay[(size_t) c];
            const float delayed = d[(size_t) pos];
            d[(size_t) pos] = ch[c][i];
            const double y = delayed * g;
            ch[c][i] = (float) std::clamp (y, -threshold, threshold);
        }
        pos = (pos + 1) % lookahead;
    }
}

void SpotifyLimiter::processDelayOnly (float* const* ch, int numChannels, int numSamples) noexcept
{
    numChannels = std::min (numChannels, (int) delay.size());
    gain = 1.0;
    for (int i = 0; i < numSamples; ++i)
    {
        targets[(size_t) targetPos] = 1.0;
        targetPos = (targetPos + 1) % (int) targets.size();
        for (int c = 0; c < numChannels; ++c)
        {
            auto& d = delay[(size_t) c];
            const float delayed = d[(size_t) pos];
            d[(size_t) pos] = ch[c][i];
            ch[c][i] = delayed;
        }
        pos = (pos + 1) % lookahead;
    }
}

double SpotifyLimiter::getGainReductionDb() const noexcept
{
    return 20.0 * std::log10 (std::max (gain, 1e-6));
}

} // namespace refmatch
