#pragma once

#include <vector>

namespace refmatch
{

/** Spotify's loudness-normalisation settings (Premium users can pick these;
    "Normal" is the default for everyone). */
enum class SpotifyMode { off = 0, quiet, normal, loud };

double spotifyTargetLufs (SpotifyMode mode) noexcept;
const char* spotifyModeName (SpotifyMode mode) noexcept;

struct SpotifyGain
{
    double gainDb = 0.0;         ///< what Spotify would apply to the track
    double wantedGainDb = 0.0;   ///< gain needed to hit the target exactly
    bool limitedByPeak = false;  ///< positive gain was capped to keep peaks <= -1 dBTP
    bool usesLimiter = false;    ///< Loud mode: Spotify runs a limiter after the gain
};

/** Models Spotify's published normalisation behaviour:
     - Turn the track so its integrated loudness hits the target
       (Quiet -19, Normal -14, Loud -11 LUFS).
     - Quiet/Normal: positive gain is only applied up to the point where the
       true peak reaches -1 dBTP.
     - Loud: full gain, followed by a limiter at -1 dBFS (5 ms attack, 100 ms release). */
SpotifyGain computeSpotifyGain (double integratedLufs, double truePeakDb, SpotifyMode mode) noexcept;

/** Linked peak limiter modelled on the one Spotify describes for "Loud"
    (-1 dBFS ceiling, 5 ms attack, 100 ms release). Uses 5 ms of lookahead so
    the ceiling actually holds; the audio is delayed by getLatencySamples(). */
class SpotifyLimiter
{
public:
    void prepare (double sampleRate, int numChannels);
    void reset() noexcept;
    void process (float* const* channels, int numChannels, int numSamples) noexcept;
    /** Delay only (no limiting), so the signal timing is the same whether or not it's active. */
    void processDelayOnly (float* const* channels, int numChannels, int numSamples) noexcept;
    double getGainReductionDb() const noexcept;
    int getLatencySamples() const noexcept { return lookahead; }

private:
    double threshold = 0.891250938; // -1 dBFS
    double attackCoeff = 0.0, releaseCoeff = 0.0;
    double gain = 1.0;
    int lookahead = 240;
    int pos = 0;
    int targetPos = 0;
    std::vector<std::vector<float>> delay;
    std::vector<double> targets;
};

} // namespace refmatch
