#include "refmatch/Spectrum.h"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <sstream>

namespace refmatch
{

//==============================================================================
double SpectrumProfile::frequencyAt (int index) noexcept
{
    return minHz * std::pow (2.0, (double) index / pointsPerOctave);
}

double SpectrumProfile::indexForFrequency (double hz) noexcept
{
    return std::log2 (std::max (hz, 1e-6) / minHz) * pointsPerOctave;
}

float SpectrumProfile::valueAt (double hz) const noexcept
{
    if (! isValid())
        return 0.0f;
    const double idx = std::clamp (indexForFrequency (hz), 0.0, (double) (numPoints - 1));
    const int i0 = (int) std::floor (idx);
    const int i1 = std::min (i0 + 1, numPoints - 1);
    const double t = idx - i0;
    return (float) ((1.0 - t) * powerDb[(size_t) i0] + t * powerDb[(size_t) i1]);
}

SpectrumProfile SpectrumProfile::smoothed (double octaves) const
{
    SpectrumProfile out = *this;
    if (! isValid() || octaves <= 1.0 / pointsPerOctave)
        return out;

    const int halfWidth = std::max (1, (int) std::lround (octaves * pointsPerOctave / 2.0));
    std::vector<double> power ((size_t) numPoints);
    for (int i = 0; i < numPoints; ++i)
        power[(size_t) i] = std::pow (10.0, powerDb[(size_t) i] / 10.0);

    for (int i = 0; i < numPoints; ++i)
    {
        const int a = std::max (0, i - halfWidth);
        const int b = std::min (numPoints - 1, i + halfWidth);
        double s = 0.0;
        for (int k = a; k <= b; ++k)
            s += power[(size_t) k];
        out.powerDb[(size_t) i] = (float) (10.0 * std::log10 (std::max (s / (b - a + 1), 1e-30)));
    }
    return out;
}

//==============================================================================
std::string ReferenceProfile::serialise() const
{
    std::ostringstream s;
    s << std::setprecision (9);
    s << "refmatch-profile 1\n";
    s << "name=" << name << "\n";
    s << "integrated=" << loudness.integratedLufs << "\n";
    s << "lra=" << loudness.loudnessRange << "\n";
    s << "truepeak=" << loudness.truePeakDb << "\n";
    s << "samplepeak=" << loudness.samplePeakDb << "\n";
    s << "maxshortterm=" << loudness.maxShortTermLufs << "\n";
    s << "seconds=" << loudness.seconds << "\n";
    s << "spectrumseconds=" << spectrum.secondsAnalysed << "\n";
    s << "spectrum=";
    for (size_t i = 0; i < spectrum.powerDb.size(); ++i)
        s << (i ? "," : "") << spectrum.powerDb[i];
    s << "\n";
    return s.str();
}

std::optional<ReferenceProfile> ReferenceProfile::deserialise (const std::string& text)
{
    std::istringstream in (text);
    std::string line;
    if (! std::getline (in, line) || line.rfind ("refmatch-profile", 0) != 0)
        return std::nullopt;

    ReferenceProfile p;
    try
    {
        while (std::getline (in, line))
        {
            if (! line.empty() && line.back() == '\r')
                line.pop_back();
            const auto eq = line.find ('=');
            if (eq == std::string::npos)
                continue;
            const auto key = line.substr (0, eq);
            const auto value = line.substr (eq + 1);

            if (key == "name") p.name = value;
            else if (key == "integrated") p.loudness.integratedLufs = std::stod (value);
            else if (key == "lra") p.loudness.loudnessRange = std::stod (value);
            else if (key == "truepeak") p.loudness.truePeakDb = std::stod (value);
            else if (key == "samplepeak") p.loudness.samplePeakDb = std::stod (value);
            else if (key == "maxshortterm") p.loudness.maxShortTermLufs = std::stod (value);
            else if (key == "seconds") p.loudness.seconds = std::stod (value);
            else if (key == "spectrumseconds") p.spectrum.secondsAnalysed = std::stod (value);
            else if (key == "spectrum")
            {
                std::istringstream vs (value);
                std::string item;
                while (std::getline (vs, item, ','))
                    p.spectrum.powerDb.push_back (std::stof (item));
            }
        }
    }
    catch (...)
    {
        return std::nullopt;
    }

    if (! p.spectrum.isValid())
        return std::nullopt;
    return p;
}

//==============================================================================
void SpectrumAnalyzer::prepare (double fs)
{
    sampleRate = fs;
    // Aim for <= ~6 Hz bin spacing so the low end is resolved properly.
    int order = (int) std::ceil (std::log2 (fs / 6.0));
    order = std::clamp (order, 11, 16);
    fftSize = 1 << order;
    hop = fftSize / 2;
    fft = std::make_unique<FFT> (order);

    window.resize ((size_t) fftSize);
    double wsum = 0.0;
    for (int i = 0; i < fftSize; ++i)
    {
        window[(size_t) i] = (float) (0.5 - 0.5 * std::cos (2.0 * M_PI * i / fftSize));
        wsum += window[(size_t) i];
    }
    // Scale so a full-scale sine reads 0 dB at its bin.
    windowPowerNorm = 4.0 / (wsum * wsum);

    input.assign ((size_t) fftSize, 0.0f);
    work.assign ((size_t) fftSize, {});
    sum.assign ((size_t) fftSize / 2 + 1, 0.0);
    recent.assign ((size_t) fftSize / 2 + 1, 0.0);

    // ~0.6 s time constant for the display spectrum
    const double frameSeconds = hop / fs;
    recentCoeff = std::exp (-frameSeconds / 0.6);
    reset();
}

void SpectrumAnalyzer::reset() noexcept
{
    std::fill (input.begin(), input.end(), 0.0f);
    std::fill (sum.begin(), sum.end(), 0.0);
    std::fill (recent.begin(), recent.end(), 0.0);
    inputPos = 0;
    samplesSinceFrame = 0;
    frames = 0;
}

void SpectrumAnalyzer::process (const float* mono, int numSamples) noexcept
{
    for (int i = 0; i < numSamples; ++i)
    {
        input[(size_t) inputPos] = mono[i];
        inputPos = (inputPos + 1) % fftSize;
        if (++samplesSinceFrame >= hop)
        {
            samplesSinceFrame = 0;
            processFrame();
        }
    }
}

void SpectrumAnalyzer::processFrame() noexcept
{
    double meanSquare = 0.0;
    for (int i = 0; i < fftSize; ++i)
    {
        const float x = input[(size_t) ((inputPos + i) % fftSize)];
        meanSquare += (double) x * x;
        work[(size_t) i] = { (double) (x * window[(size_t) i]), 0.0 };
    }
    meanSquare /= fftSize;

    fft->forward (work.data());

    // Gate out near-silence (below -70 dBFS RMS) from the long-term average so
    // gaps between songs/sections do not dilute it.
    const bool active = meanSquare > 1e-7;
    for (size_t k = 0; k < sum.size(); ++k)
    {
        const double p = std::norm (work[k]) * windowPowerNorm;
        recent[k] = recentCoeff * recent[k] + (1.0 - recentCoeff) * p;
        if (active)
            sum[k] += p;
    }
    if (active)
        ++frames;
}

double SpectrumAnalyzer::getAveragedSeconds() const noexcept
{
    return (double) frames * hop / sampleRate;
}

void SpectrumAnalyzer::copyAverageBins (std::vector<double>& dest) const
{
    dest.resize (sum.size());
    const double inv = frames > 0 ? 1.0 / (double) frames : 0.0;
    for (size_t k = 0; k < sum.size(); ++k)
        dest[k] = sum[k] * inv;
}

void SpectrumAnalyzer::copyRecentBins (std::vector<double>& dest) const
{
    dest = recent;
}

SpectrumProfile SpectrumAnalyzer::binsToProfile (const std::vector<double>& bins, double fs, int size)
{
    SpectrumProfile out;
    if (bins.size() < 4)
        return out;

    out.powerDb.resize ((size_t) SpectrumProfile::numPoints);
    const double binHz = fs / size;
    const int maxBin = (int) bins.size() - 1;
    const double halfBand = std::pow (2.0, 0.5 / SpectrumProfile::pointsPerOctave);

    auto interpBin = [&] (double hz)
    {
        const double b = std::clamp (hz / binHz, 0.0, (double) maxBin);
        const int b0 = (int) std::floor (b);
        const int b1 = std::min (b0 + 1, maxBin);
        const double t = b - b0;
        return (1.0 - t) * bins[(size_t) b0] + t * bins[(size_t) b1];
    };

    for (int i = 0; i < SpectrumProfile::numPoints; ++i)
    {
        const double f = SpectrumProfile::frequencyAt (i);
        const int lo = (int) std::ceil (f / halfBand / binHz);
        const int hi = std::min (maxBin, (int) std::floor (f * halfBand / binHz));
        double p;
        if (f >= fs * 0.5)
            p = bins[(size_t) maxBin];
        else if (hi >= lo && lo >= 0)
        {
            double s = 0.0;
            for (int k = lo; k <= hi; ++k)
                s += bins[(size_t) k];
            p = s / (hi - lo + 1);
        }
        else
            p = interpBin (f); // band narrower than one bin at the very low end

        out.powerDb[(size_t) i] = (float) (10.0 * std::log10 (std::max (p, 1e-30)));
    }
    return out;
}

SpectrumProfile SpectrumAnalyzer::getAverageProfile() const
{
    if (frames == 0)
        return {};
    std::vector<double> bins;
    copyAverageBins (bins);
    auto p = binsToProfile (bins, sampleRate, fftSize);
    p.secondsAnalysed = getAveragedSeconds();
    return p;
}

SpectrumProfile SpectrumAnalyzer::getRecentProfile() const
{
    return binsToProfile (recent, sampleRate, fftSize);
}

SpectrumProfile SpectrumAnalyzer::analyse (const float* mono, int64_t numSamples, double fs)
{
    SpectrumAnalyzer a;
    a.prepare (fs);
    constexpr int chunk = 8192;
    for (int64_t pos = 0; pos < numSamples; pos += chunk)
        a.process (mono + pos, (int) std::min<int64_t> (chunk, numSamples - pos));
    return a.getAverageProfile();
}

} // namespace refmatch
