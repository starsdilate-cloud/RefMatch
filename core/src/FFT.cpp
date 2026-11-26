#include "refmatch/FFT.h"

#include <cmath>
#include <stdexcept>
#include <utility>

namespace refmatch
{

FFT::FFT (int fftOrder) : order (fftOrder), size (1 << fftOrder)
{
    if (fftOrder < 1 || fftOrder > 24)
        throw std::invalid_argument ("FFT order out of range");

    twiddles.resize ((size_t) size / 2);
    for (int i = 0; i < size / 2; ++i)
    {
        const double angle = -2.0 * M_PI * (double) i / (double) size;
        twiddles[(size_t) i] = { std::cos (angle), std::sin (angle) };
    }

    bitReversed.resize ((size_t) size);
    for (int i = 0; i < size; ++i)
    {
        int r = 0;
        for (int b = 0; b < order; ++b)
            if (i & (1 << b))
                r |= 1 << (order - 1 - b);
        bitReversed[(size_t) i] = r;
    }
}

void FFT::forward (std::complex<double>* data) const noexcept { transform (data, false); }

void FFT::inverse (std::complex<double>* data) const noexcept
{
    transform (data, true);
    const double scale = 1.0 / (double) size;
    for (int i = 0; i < size; ++i)
        data[i] *= scale;
}

void FFT::transform (std::complex<double>* data, bool inv) const noexcept
{
    for (int i = 0; i < size; ++i)
    {
        const int j = bitReversed[(size_t) i];
        if (j > i)
            std::swap (data[i], data[j]);
    }

    for (int len = 2; len <= size; len <<= 1)
    {
        const int half = len / 2;
        const int step = size / len;
        for (int start = 0; start < size; start += len)
        {
            for (int k = 0; k < half; ++k)
            {
                auto w = twiddles[(size_t) (k * step)];
                if (inv)
                    w = std::conj (w);
                const auto a = data[start + k];
                const auto b = data[start + k + half] * w;
                data[start + k] = a + b;
                data[start + k + half] = a - b;
            }
        }
    }
}

} // namespace refmatch
