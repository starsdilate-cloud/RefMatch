#pragma once

#include "refmatch/Spectrum.h"

#include <vector>

namespace refmatch
{

struct MatchSettings
{
    double amount = 0.5;               ///< 0..1, how much of the difference to apply
    double smoothingOctaves = 1.0 / 3; ///< fractional-octave smoothing of both spectra
    double maxBoostDb = 6.0;
    double maxCutDb = 6.0;
    double lowHz = 40.0;               ///< below this the match fades out
    double highHz = 16000.0;           ///< above this the match fades out
};

enum class PhaseMode { minimum, linear };

/** Target EQ curve (dB, on the SpectrumProfile grid) that moves `mix` towards
    `reference`. The average level difference inside the match range is removed,
    so the curve only changes tonal balance, not loudness. */
std::vector<float> computeMatchCurve (const SpectrumProfile& mix,
                                      const SpectrumProfile& reference,
                                      const MatchSettings& settings);

/** Raw (unsmoothed, unscaled) difference reference - mix, for display. */
std::vector<float> computeDifference (const SpectrumProfile& mix,
                                      const SpectrumProfile& reference,
                                      double smoothingOctaves);

/** Weight 0..1 used to fade the match in/out at the band edges. */
double matchRangeWeight (double hz, double lowHz, double highHz) noexcept;

/** Design an FIR filter realising a grid curve. Linear phase has a latency of
    length/2 samples; minimum phase has effectively zero latency. */
std::vector<float> designMatchFilter (const std::vector<float>& curveDb,
                                      double sampleRate,
                                      int length,
                                      PhaseMode mode);

/** A unit impulse with the same latency as a designed filter (for bypass). */
std::vector<float> makeIdentityFilter (int length, PhaseMode mode);

int recommendedFilterLength (double sampleRate) noexcept;
int filterLatency (int length, PhaseMode mode) noexcept;

/** Magnitude response (dB) of an FIR at one frequency. */
double firResponseDb (const std::vector<float>& ir, double sampleRate, double hz);

} // namespace refmatch
