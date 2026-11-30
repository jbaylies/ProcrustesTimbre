/*
    ProcrustesTimbre - real-time orthogonal Procrustes timbre mapping
    Copyright (c) 2026 ProcrustesTimbre contributors. MIT License, see LICENSE.
*/

#pragma once

#include <complex>
#include <vector>

namespace procrustes
{

/** A real-input radix-2 FFT for one power-of-two size. All tables are built
    by the constructor; perform() never allocates. Packs the real input into
    a half-size complex FFT and untangles the result. */
class RealFft
{
public:
    explicit RealFft (int size);

    int getSize() const noexcept { return size; }

    /** Transforms size real samples into bins 0..size/2 (size/2 + 1 values). */
    void perform (const float* input, std::complex<float>* bins) noexcept;

private:
    int size, half;
    std::vector<int> bitReverse;
    std::vector<std::complex<float>> twiddles;  // half-size FFT twiddles
    std::vector<std::complex<float>> untangle;  // e^{-2 pi i k / size}
    std::vector<std::complex<float>> work;
};

} // namespace procrustes
