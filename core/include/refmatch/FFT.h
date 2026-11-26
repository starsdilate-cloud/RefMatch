#pragma once

#include <complex>
#include <cstddef>
#include <vector>

namespace refmatch
{

/** Small, allocation-free (after construction) radix-2 complex FFT.
    Kept dependency-free so the analysis core can be unit-tested without JUCE. */
class FFT
{
public:
    explicit FFT (int order);

    int getSize() const noexcept { return size; }
    int getOrder() const noexcept { return order; }

    /** In-place forward transform (no scaling). data.size() must equal getSize(). */
    void forward (std::complex<double>* data) const noexcept;

    /** In-place inverse transform, scaled by 1/N. */
    void inverse (std::complex<double>* data) const noexcept;

private:
    void transform (std::complex<double>* data, bool inverse) const noexcept;

    int order = 0;
    int size = 0;
    std::vector<std::complex<double>> twiddles;
    std::vector<int> bitReversed;
};

} // namespace refmatch
