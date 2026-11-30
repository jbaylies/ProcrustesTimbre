/*
    ProcrustesTimbre - real-time orthogonal Procrustes timbre mapping
    Copyright (c) 2026 ProcrustesTimbre contributors. MIT License, see LICENSE.
*/

#include "dsp/Fft.h"

#include <cassert>
#include <cmath>
#include <numbers>

namespace procrustes
{

RealFft::RealFft (int fftSize)
    : size (fftSize)
    , half (fftSize / 2)
{
    assert (size >= 4 && (size & (size - 1)) == 0);

    const auto halfSize = static_cast<size_t> (half);
    bitReverse.resize (halfSize);
    int bits = 0;
    while ((1 << bits) < half)
        ++bits;
    for (int i = 0; i < half; ++i)
    {
        int r = 0;
        for (int b = 0; b < bits; ++b)
            if ((i >> b) & 1)
                r |= 1 << (bits - 1 - b);
        bitReverse[static_cast<size_t> (i)] = r;
    }

    twiddles.resize (halfSize / 2 + 1);
    for (size_t k = 0; k < twiddles.size(); ++k)
        twiddles[k] = std::polar (1.0f, static_cast<float> (-2.0 * std::numbers::pi * static_cast<double> (k) / half));

    untangle.resize (halfSize + 1);
    for (size_t k = 0; k < untangle.size(); ++k)
        untangle[k] = std::polar (1.0f, static_cast<float> (-2.0 * std::numbers::pi * static_cast<double> (k) / size));

    work.resize (halfSize);
}

void RealFft::perform (const float* input, std::complex<float>* bins) noexcept
{
    // Even samples as the real part, odd ones as the imaginary part
    for (int i = 0; i < half; ++i)
        work[static_cast<size_t> (bitReverse[static_cast<size_t> (i)])] = { input[2 * i], input[2 * i + 1] };

    for (int length = 2; length <= half; length <<= 1)
    {
        const int step = half / length;
        for (int start = 0; start < half; start += length)
        {
            for (int j = 0; j < length / 2; ++j)
            {
                auto& a = work[static_cast<size_t> (start + j)];
                auto& b = work[static_cast<size_t> (start + j + length / 2)];
                const auto t = b * twiddles[static_cast<size_t> (j * step)];
                b = a - t;
                a = a + t;
            }
        }
    }

    // X[k] = E[k] + e^{-2 pi i k / N} O[k], with E and O recovered from the
    // half-size transform Z: E = (Z[k] + conj Z[N/2-k]) / 2, O = (Z[k] - conj Z[N/2-k]) / 2i
    for (int k = 0; k <= half; ++k)
    {
        const auto zk = work[static_cast<size_t> (k % half)];
        const auto zc = std::conj (work[static_cast<size_t> ((half - k) % half)]);
        const auto even = 0.5f * (zk + zc);
        const auto odd = std::complex<float> (0.0f, -0.5f) * (zk - zc);
        bins[k] = even + untangle[static_cast<size_t> (k)] * odd;
    }
}

} // namespace procrustes
