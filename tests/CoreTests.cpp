// Self-contained tests for the RefMatch analysis core.
// Loudness cases follow EBU Tech 3341 / 3342 conformance signals.

#include "refmatch/LoudnessMeter.h"
#include "refmatch/MatchEQ.h"
#include "refmatch/Spectrum.h"
#include "refmatch/SpotifyPreview.h"

#include <cmath>
#include <cstdio>
#include <functional>
#include <random>
#include <string>
#include <vector>

using namespace refmatch;

static int failures = 0;
static int checks = 0;

#define CHECK_NEAR(actual, expected, tol, what)                                              \
    do {                                                                                     \
        ++checks;                                                                            \
        const double a_ = (actual), e_ = (expected);                                         \
        if (! (std::abs (a_ - e_) <= (tol))) {                                               \
            ++failures;                                                                      \
            std::printf ("  FAIL %s: got %.3f, expected %.3f +/- %.3f\n", what, a_, e_, (double) (tol)); \
        } else {                                                                             \
            std::printf ("  ok   %s: %.3f\n", what, a_);                                     \
        }                                                                                    \
    } while (0)

#define CHECK(cond, what)                                    \
    do {                                                     \
        ++checks;                                            \
        if (! (cond)) { ++failures; std::printf ("  FAIL %s\n", what); } \
        else std::printf ("  ok   %s\n", what);              \
    } while (0)

struct Stereo
{
    std::vector<float> l, r;
    void append (double seconds, double dbfs, double hz, double fs, double phase = 0.0)
    {
        const double amp = std::pow (10.0, dbfs / 20.0);
        const auto n = (size_t) std::lround (seconds * fs);
        const size_t start = l.size();
        for (size_t i = 0; i < n; ++i)
        {
            const float v = (float) (amp * std::sin (2.0 * M_PI * hz * (double) (start + i) / fs + phase));
            l.push_back (v);
            r.push_back (v);
        }
    }
    LoudnessReport measure (double fs) const
    {
        const float* ch[] = { l.data(), r.data() };
        return measureLoudness (ch, 2, (int64_t) l.size(), fs);
    }
};

static void testLoudness (double fs)
{
    std::printf ("Loudness @ %.0f Hz\n", fs);
    char label[128];

    {   // EBU 3341 case 1: 1 kHz stereo sine at -23 dBFS -> -23 LUFS
        Stereo s; s.append (20, -23, 1000, fs);
        std::snprintf (label, sizeof label, "case1 integrated");
        CHECK_NEAR (s.measure (fs).integratedLufs, -23.0, 0.1, label);
    }
    {   // case 2: -33 dBFS -> -33 LUFS
        Stereo s; s.append (20, -33, 1000, fs);
        CHECK_NEAR (s.measure (fs).integratedLufs, -33.0, 0.1, "case2 integrated");
    }
    {   // case 3: -36 / -23 / -36 dBFS, 10 s / 60 s / 10 s -> -23 (relative gate)
        Stereo s; s.append (10, -36, 1000, fs); s.append (60, -23, 1000, fs); s.append (10, -36, 1000, fs);
        CHECK_NEAR (s.measure (fs).integratedLufs, -23.0, 0.1, "case3 relative gate");
    }
    {   // case 4: -72/-36/-23/-36/-72 dBFS, 10/10/60/10/10 s -> -23 (absolute gate)
        Stereo s; s.append (10, -72, 1000, fs); s.append (10, -36, 1000, fs); s.append (60, -23, 1000, fs);
        s.append (10, -36, 1000, fs); s.append (10, -72, 1000, fs);
        CHECK_NEAR (s.measure (fs).integratedLufs, -23.0, 0.1, "case4 absolute gate");
    }
    {   // case 5: -26 / -20 / -26 dBFS, 20 s / 20.1 s / 20 s -> -23
        Stereo s; s.append (20, -26, 1000, fs); s.append (20.1, -20, 1000, fs); s.append (20, -26, 1000, fs);
        CHECK_NEAR (s.measure (fs).integratedLufs, -23.0, 0.1, "case5 integrated");
    }
    {   // EBU 3342 case 1: -20 then -30 dBFS, 20 s each -> LRA 10 LU
        Stereo s; s.append (20, -20, 1000, fs); s.append (20, -30, 1000, fs);
        CHECK_NEAR (s.measure (fs).loudnessRange, 10.0, 1.0, "LRA case1");
    }
    {   // EBU 3342 case 3: -40 then -20 dBFS -> LRA 20 LU
        Stereo s; s.append (20, -40, 1000, fs); s.append (20, -20, 1000, fs);
        CHECK_NEAR (s.measure (fs).loudnessRange, 20.0, 1.0, "LRA case3");
    }
    {   // EBU 3341 case 9 style: short-term of a steady -20 dBFS sine
        Stereo s; s.append (5, -20, 1000, fs);
        const float* ch[] = { s.l.data(), s.r.data() };
        LoudnessMeter m; m.prepare (fs, 2); m.process (ch, 2, (int) s.l.size());
        CHECK_NEAR (m.getShortTermLufs(), -20.0, 0.1, "short-term steady");
        CHECK_NEAR (m.getMomentaryLufs(), -20.0, 0.1, "momentary steady");
    }
    {   // True peak: 0 dBFS sine at fs/4 with 45 deg phase: sample peak -3.01 dB, true peak 0 dBTP
        Stereo s; s.append (2, 0.0, fs / 4.0, fs, M_PI / 4.0);
        const auto r = s.measure (fs);
        CHECK_NEAR (r.samplePeakDb, -3.01, 0.05, "sample peak fs/4");
        CHECK_NEAR (r.truePeakDb, 0.0, 0.3, "true peak fs/4");
    }
    {   // EBU 3341 case 15-ish: -6 dBFS 1 kHz sine -> true peak -6 dBTP
        Stereo s; s.append (2, -6.0, 1000, fs);
        CHECK_NEAR (s.measure (fs).truePeakDb, -6.0, 0.2, "true peak 1 kHz");
    }
}

static void testSpectrumAndMatch()
{
    std::printf ("Spectrum + match EQ\n");
    const double fs = 48000.0;

    // White-ish noise
    std::mt19937 rng (1234);
    std::normal_distribution<float> dist (0.0f, 0.1f);
    const int n = (int) (fs * 20);
    std::vector<float> noise ((size_t) n);
    for (auto& v : noise)
        v = dist (rng);

    // "Reference" = noise through a known EQ curve: +6 dB tilt-ish bump around 100 Hz
    // and -4 dB around 3 kHz, built with the same FIR designer and verified independently.
    std::vector<float> truth ((size_t) SpectrumProfile::numPoints);
    for (int i = 0; i < SpectrumProfile::numPoints; ++i)
    {
        const double f = SpectrumProfile::frequencyAt (i);
        const double o1 = std::log2 (f / 100.0), o2 = std::log2 (f / 3000.0);
        truth[(size_t) i] = (float) (6.0 * std::exp (-o1 * o1 / 0.5) - 4.0 * std::exp (-o2 * o2 / 0.5));
    }

    for (auto mode : { PhaseMode::minimum, PhaseMode::linear })
    {
        const char* name = mode == PhaseMode::minimum ? "min-phase" : "linear-phase";
        const int len = recommendedFilterLength (fs);
        const auto ir = designMatchFilter (truth, fs, len, mode);

        double worst = 0.0;
        for (double f : { 40.0, 60.0, 100.0, 200.0, 500.0, 1000.0, 3000.0, 6000.0, 12000.0 })
        {
            const double expected = SpectrumProfile { truth, 0 }.valueAt (f);
            worst = std::max (worst, std::abs (firResponseDb (ir, fs, f) - expected));
        }
        std::string label = std::string (name) + " FIR worst error (dB)";
        CHECK_NEAR (worst, 0.0, 0.5, label.c_str());

        if (mode == PhaseMode::linear)
        {
            // symmetric around length/2
            double asym = 0.0;
            for (int k = 1; k < len / 2; ++k)
                asym = std::max (asym, (double) std::abs (ir[(size_t) (len / 2 + k)] - ir[(size_t) (len / 2 - k)]));
            CHECK (asym < 1e-5, "linear-phase IR is symmetric");
        }
        else
        {
            // energy concentrated at the start
            double head = 0.0, total = 0.0;
            for (int k = 0; k < len; ++k)
            {
                total += ir[(size_t) k] * ir[(size_t) k];
                if (k < len / 8) head += ir[(size_t) k] * ir[(size_t) k];
            }
            CHECK (head / total > 0.99, "min-phase IR energy is front-loaded");
        }

        // Filter the noise -> reference, then check that analysis + match recovers the curve.
        std::vector<float> filtered ((size_t) n, 0.0f);
        // direct convolution on a 6 s excerpt is enough for the average
        const int m = (int) (fs * 6);
        for (int i = 0; i < m; ++i)
        {
            double acc = 0.0;
            const int kmax = std::min (i + 1, len);
            for (int k = 0; k < kmax; ++k)
                acc += (double) ir[(size_t) k] * noise[(size_t) (i - k)];
            filtered[(size_t) i] = (float) acc;
        }
        // skip the filter warm-up
        const int skip = len;
        const auto mixProfile = SpectrumAnalyzer::analyse (noise.data() + skip, m - skip, fs);
        const auto refProfile = SpectrumAnalyzer::analyse (filtered.data() + skip, m - skip, fs);
        CHECK (mixProfile.isValid() && refProfile.isValid(), "profiles valid");

        MatchSettings s;
        s.amount = 1.0;
        s.smoothingOctaves = 1.0 / 3.0;
        s.maxBoostDb = 12; s.maxCutDb = 12;
        s.lowHz = 40; s.highHz = 16000;
        const auto curve = computeMatchCurve (mixProfile, refProfile, s);

        // curve has its mean removed, so compare shapes after removing truth's in-range mean too
        double tmean = 0.0; int cnt = 0;
        for (int i = 0; i < SpectrumProfile::numPoints; ++i)
        {
            const double f = SpectrumProfile::frequencyAt (i);
            if (f >= 40 && f <= 16000) { tmean += truth[(size_t) i]; ++cnt; }
        }
        tmean /= cnt;
        double worstMatch = 0.0;
        for (double f : { 80.0, 100.0, 150.0, 400.0, 1000.0, 3000.0, 8000.0 })
        {
            const SpectrumProfile c { curve, 0 };
            const SpectrumProfile t { truth, 0 };
            const double expected = t.smoothed (1.0 / 3.0).valueAt (f) - tmean;
            worstMatch = std::max (worstMatch, std::abs (c.valueAt (f) - expected));
        }
        label = std::string (name) + " recovered match curve worst error (dB)";
        CHECK_NEAR (worstMatch, 0.0, 1.0, label.c_str());
    }

    {   // amount, clamping and range fading
        SpectrumProfile a, b;
        a.powerDb.assign (SpectrumProfile::numPoints, -40.0f);
        b.powerDb.assign (SpectrumProfile::numPoints, -40.0f);
        for (int i = 0; i < SpectrumProfile::numPoints; ++i)
            if (SpectrumProfile::frequencyAt (i) > 1000) b.powerDb[(size_t) i] = -20.0f; // +20 dB highs
        MatchSettings s; s.amount = 0.5; s.maxBoostDb = 3; s.maxCutDb = 3; s.smoothingOctaves = 0; s.highHz = 12000;
        const auto c = computeMatchCurve (a, b, s);
        double mx = -100, mn = 100;
        for (float v : c) { mx = std::max (mx, (double) v); mn = std::min (mn, (double) v); }
        CHECK (mx <= 3.0001 && mn >= -3.0001, "match curve respects max boost/cut");
        CHECK_NEAR (SpectrumProfile ({ c, 0 }).valueAt (20000.0), 0.0, 0.01, "match fades out above high limit");
        CHECK_NEAR (SpectrumProfile ({ c, 0 }).valueAt (20.0), 0.0, 0.01, "match fades out below low limit");
    }

    {   // profile round trip
        ReferenceProfile p;
        p.name = "Test ref";
        p.spectrum.powerDb.assign (SpectrumProfile::numPoints, -12.5f);
        p.spectrum.powerDb[10] = -3.25f;
        p.loudness.integratedLufs = -9.4;
        p.loudness.truePeakDb = 0.3;
        const auto q = ReferenceProfile::deserialise (p.serialise());
        CHECK (q.has_value(), "profile deserialises");
        CHECK (q && q->name == "Test ref" && q->spectrum.powerDb[10] == -3.25f
                 && std::abs (q->loudness.integratedLufs + 9.4) < 1e-9, "profile round trip");
        CHECK (! ReferenceProfile::deserialise ("garbage").has_value(), "garbage rejected");
    }

    {   // a 1 kHz full-scale sine reads ~0 dB at 1 kHz in the profile (+ band averaging)
        std::vector<float> sine ((size_t) fs * 4);
        for (size_t i = 0; i < sine.size(); ++i)
            sine[i] = (float) std::sin (2.0 * M_PI * 1000.0 * (double) i / fs);
        const auto p = SpectrumAnalyzer::analyse (sine.data(), (int64_t) sine.size(), fs);
        double peak = -200; double peakHz = 0;
        for (int i = 0; i < SpectrumProfile::numPoints; ++i)
            if (p.powerDb[(size_t) i] > peak) { peak = p.powerDb[(size_t) i]; peakHz = SpectrumProfile::frequencyAt (i); }
        CHECK_NEAR (std::log2 (peakHz / 1000.0) * 24, 0.0, 1.0, "sine peak at 1 kHz (grid steps)");
    }
}

static void testSpotify()
{
    std::printf ("Spotify normalisation\n");
    {   auto g = computeSpotifyGain (-8.0, -0.2, SpotifyMode::normal);
        CHECK_NEAR (g.gainDb, -6.0, 1e-9, "loud master turned down 6 dB in Normal"); }
    {   auto g = computeSpotifyGain (-18.0, -6.0, SpotifyMode::normal);
        CHECK_NEAR (g.gainDb, 4.0, 1e-9, "quiet master turned up 4 dB when headroom allows"); }
    {   auto g = computeSpotifyGain (-18.0, -3.0, SpotifyMode::normal);
        CHECK_NEAR (g.gainDb, 2.0, 1e-9, "positive gain capped at -1 dBTP");
        CHECK (g.limitedByPeak, "flags peak limiting"); }
    {   auto g = computeSpotifyGain (-18.0, -3.0, SpotifyMode::loud);
        CHECK_NEAR (g.gainDb, 7.0, 1e-9, "Loud mode applies full gain");
        CHECK (g.usesLimiter, "Loud mode uses limiter"); }
    {   auto g = computeSpotifyGain (-8.0, 0.0, SpotifyMode::quiet);
        CHECK_NEAR (g.gainDb, -11.0, 1e-9, "Quiet mode target -19"); }
    {   auto g = computeSpotifyGain (-8.0, 0.0, SpotifyMode::off);
        CHECK_NEAR (g.gainDb, 0.0, 1e-9, "Off does nothing"); }
    {
        SpotifyLimiter lim; lim.prepare (48000, 1);
        std::vector<float> x (48000);
        for (size_t i = 0; i < x.size(); ++i) x[i] = (float) (2.0 * std::sin (2.0 * M_PI * 100.0 * i / 48000.0));
        float* ch[] = { x.data() };
        lim.process (ch, 1, (int) x.size());
        float pk = 0; for (size_t i = 24000; i < x.size(); ++i) pk = std::max (pk, std::abs (x[i]));
        CHECK_NEAR (20 * std::log10 (pk), -1.0, 0.05, "limiter holds -1 dBFS ceiling");
    }
}

int main()
{
    testLoudness (48000.0);
    testLoudness (44100.0);
    testLoudness (96000.0);
    testSpectrumAndMatch();
    testSpotify();
    std::printf ("\n%d/%d checks passed\n", checks - failures, checks);
    return failures == 0 ? 0 : 1;
}
