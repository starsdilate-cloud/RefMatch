#include "refmatch/MatchEQ.h"

#include <algorithm>
#include <cmath>
#include <complex>

namespace refmatch
{

double matchRangeWeight (double hz, double lowHz, double highHz) noexcept
{
    constexpr double lowFadeOctaves = 1.0;
    constexpr double highFadeOctaves = 0.5;

    if (hz <= 0.0)
        return 0.0;

    if (hz < lowHz)
    {
        const double oct = std::log2 (lowHz / hz);
        if (oct >= lowFadeOctaves)
            return 0.0;
        return 0.5 + 0.5 * std::cos (M_PI * oct / lowFadeOctaves);
    }
    if (hz > highHz)
    {
        const double oct = std::log2 (hz / highHz);
        if (oct >= highFadeOctaves)
            return 0.0;
        return 0.5 + 0.5 * std::cos (M_PI * oct / highFadeOctaves);
    }
    return 1.0;
}

std::vector<float> computeDifference (const SpectrumProfile& mix,
                                      const SpectrumProfile& reference,
                                      double smoothingOctaves)
{
    std::vector<float> diff;
    if (! mix.isValid() || ! reference.isValid())
        return diff;

    const auto m = mix.smoothed (smoothingOctaves);
    const auto r = reference.smoothed (smoothingOctaves);
    diff.resize ((size_t) SpectrumProfile::numPoints);
    for (int i = 0; i < SpectrumProfile::numPoints; ++i)
        diff[(size_t) i] = r.powerDb[(size_t) i] - m.powerDb[(size_t) i];
    return diff;
}

std::vector<float> computeMatchCurve (const SpectrumProfile& mix,
                                      const SpectrumProfile& reference,
                                      const MatchSettings& s)
{
    auto diff = computeDifference (mix, reference, s.smoothingOctaves);
    if (diff.empty())
        return std::vector<float> ((size_t) SpectrumProfile::numPoints, 0.0f);

    const double low = std::clamp (s.lowHz, 10.0, 20000.0);
    const double high = std::clamp (s.highHz, low * 1.5, 24000.0);

    // Remove the average offset over the core match range (equal weight per octave).
    double wsum = 0.0, dsum = 0.0;
    for (int i = 0; i < SpectrumProfile::numPoints; ++i)
    {
        const double f = SpectrumProfile::frequencyAt (i);
        if (f >= low && f <= high)
        {
            dsum += diff[(size_t) i];
            wsum += 1.0;
        }
    }
    const double offset = wsum > 0.0 ? dsum / wsum : 0.0;

    const double amount = std::clamp (s.amount, 0.0, 1.0);
    for (int i = 0; i < SpectrumProfile::numPoints; ++i)
    {
        const double f = SpectrumProfile::frequencyAt (i);
        double g = (diff[(size_t) i] - offset) * amount;
        g = std::clamp (g, -std::abs (s.maxCutDb), std::abs (s.maxBoostDb));
        diff[(size_t) i] = (float) (g * matchRangeWeight (f, low, high));
    }
    return diff;
}

//==============================================================================
int recommendedFilterLength (double sampleRate) noexcept
{
    // ~170 ms: enough resolution for 1/3-octave detail down to ~40 Hz.
    int n = 1;
    while (n < sampleRate * 0.17)
        n <<= 1;
    return std::clamp (n, 1024, 32768);
}

int filterLatency (int length, PhaseMode mode) noexcept
{
    return mode == PhaseMode::linear ? length / 2 : 0;
}

std::vector<float> makeIdentityFilter (int length, PhaseMode mode)
{
    std::vector<float> ir ((size_t) length, 0.0f);
    ir[(size_t) filterLatency (length, mode)] = 1.0f;
    return ir;
}

static int orderFor (int n)
{
    int o = 0;
    while ((1 << o) < n)
        ++o;
    return o;
}

std::vector<float> designMatchFilter (const std::vector<float>& curveDb,
                                      double sampleRate,
                                      int length,
                                      PhaseMode mode)
{
    length = 1 << orderFor (std::max (length, 16));

    SpectrumProfile curve;
    curve.powerDb = curveDb;
    if (! curve.isValid())
        return makeIdentityFilter (length, mode);

    // Design on a 4x larger grid to keep time-aliasing of the cepstrum low.
    const int designSize = length * 4;
    FFT fft (orderFor (designSize));
    const int half = designSize / 2;

    std::vector<double> magDb ((size_t) half + 1);
    for (int k = 0; k <= half; ++k)
    {
        const double f = (double) k * sampleRate / designSize;
        double g = curve.valueAt (f);
        if (f < SpectrumProfile::minHz)
            g *= f / SpectrumProfile::minHz; // taper to 0 dB at DC
        magDb[(size_t) k] = g;
    }

    std::vector<std::complex<double>> buf ((size_t) designSize);
    std::vector<float> ir ((size_t) length, 0.0f);

    if (mode == PhaseMode::linear)
    {
        for (int k = 0; k <= half; ++k)
        {
            const double m = std::pow (10.0, magDb[(size_t) k] / 20.0);
            buf[(size_t) k] = m;
            if (k > 0 && k < half)
                buf[(size_t) (designSize - k)] = m;
        }
        fft.inverse (buf.data()); // zero-phase, centred on sample 0

        const int centre = length / 2;
        for (int n = 0; n < length; ++n)
        {
            const int idx = ((n - centre) % designSize + designSize) % designSize;
            const double w = 0.5 - 0.5 * std::cos (2.0 * M_PI * (n + 0.5) / length);
            ir[(size_t) n] = (float) (buf[(size_t) idx].real() * w);
        }
    }
    else
    {
        // Homomorphic (cepstral) minimum-phase construction.
        for (int k = 0; k <= half; ++k)
        {
            const double lnMag = magDb[(size_t) k] * std::log (10.0) / 20.0;
            buf[(size_t) k] = lnMag;
            if (k > 0 && k < half)
                buf[(size_t) (designSize - k)] = lnMag;
        }
        fft.inverse (buf.data());
        for (int n = 1; n < half; ++n)
            buf[(size_t) n] *= 2.0;
        for (int n = half + 1; n < designSize; ++n)
            buf[(size_t) n] = 0.0;
        fft.forward (buf.data());
        for (auto& v : buf)
            v = std::exp (v);
        fft.inverse (buf.data());

        // Keep the first `length` samples, tapering the last quarter.
        const int taperStart = length * 3 / 4;
        for (int n = 0; n < length; ++n)
        {
            double w = 1.0;
            if (n >= taperStart)
                w = 0.5 + 0.5 * std::cos (M_PI * (n - taperStart) / (double) (length - taperStart));
            ir[(size_t) n] = (float) (buf[(size_t) n].real() * w);
        }
    }
    return ir;
}

double firResponseDb (const std::vector<float>& ir, double sampleRate, double hz)
{
    std::complex<double> acc = 0.0;
    const double w = -2.0 * M_PI * hz / sampleRate;
    for (size_t n = 0; n < ir.size(); ++n)
        acc += (double) ir[n] * std::polar (1.0, w * (double) n);
    return 20.0 * std::log10 (std::max (std::abs (acc), 1e-12));
}

} // namespace refmatch
