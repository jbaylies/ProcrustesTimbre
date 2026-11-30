/*
    ProcrustesTimbre - real-time orthogonal Procrustes timbre mapping
    Copyright (c) 2026 ProcrustesTimbre contributors. MIT License, see LICENSE.
*/

#include "dsp/FeatureExtractor.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace procrustes
{

namespace
{
double hzToMel (double hz) { return 2595.0 * std::log10 (1.0 + hz / 700.0); }
double melToHz (double mel) { return 700.0 * (std::pow (10.0, mel / 2595.0) - 1.0); }
constexpr float powerFloor = 1.0e-12f;
} // namespace

FeatureExtractor::FeatureExtractor()
{
    for (int n = 0; n < numMfcc; ++n)
        for (int m = 0; m < numMelBands; ++m)
            dct[static_cast<size_t> (n)][static_cast<size_t> (m)]
                = static_cast<float> (std::sqrt (2.0 / numMelBands)
                                      * std::cos (std::numbers::pi * (n + 1) * (m + 0.5) / numMelBands));

    history.assign (maxFftSize, 0.0f);
    windowed.assign (maxFftSize, 0.0f);
    power.assign (maxFftSize / 2 + 1, 0.0f);
    bins.assign (maxFftSize / 2 + 1, {});
}

FeatureExtractor::~FeatureExtractor() = default;

void FeatureExtractor::prepare (double newSampleRate)
{
    sampleRate = newSampleRate > 0.0 ? newSampleRate : 48000.0;
    tables.clear();
    tables.reserve (std::size (fftSizes));

    const double nyquist = 0.5 * sampleRate;
    const double highHz = std::min (static_cast<double> (melHighHz), nyquist * 0.999);
    const double melLow = hzToMel (static_cast<double> (melLowHz)), melHigh = hzToMel (highHz);

    for (const int size : fftSizes)
    {
        auto& t = tables.emplace_back();
        t.size = size;
        t.fft = std::make_unique<RealFft> (size);
        t.window.resize (static_cast<size_t> (size));
        double windowSum = 0.0;
        for (int i = 0; i < size; ++i)
        {
            const double w = 0.5 - 0.5 * std::cos (2.0 * std::numbers::pi * i / size); // periodic Hann
            t.window[static_cast<size_t> (i)] = static_cast<float> (w);
            windowSum += w;
        }
        t.powerScale = static_cast<float> (2.0 / (windowSum * windowSum));

        const double binHz = sampleRate / size;
        const int numBins = size / 2 + 1;
        t.firstBin = std::clamp (static_cast<int> (std::ceil (static_cast<double> (melLowHz) / binHz)), 1, numBins - 1);
        t.lastBin = std::clamp (static_cast<int> (std::floor (highHz / binHz)), t.firstBin, numBins - 1);

        // Triangles evenly spaced in mel. A band narrower than a bin gets the
        // bin nearest its centre, so no band is ever empty.
        t.bandStart.resize (numMelBands);
        t.bandEnd.resize (numMelBands);
        t.bandWeightOffset.resize (numMelBands);
        t.bandWeights.clear();
        for (int m = 0; m < numMelBands; ++m)
        {
            const double lo = melToHz (melLow + (melHigh - melLow) * m / (numMelBands + 1));
            const double mid = melToHz (melLow + (melHigh - melLow) * (m + 1) / (numMelBands + 1));
            const double hi = melToHz (melLow + (melHigh - melLow) * (m + 2) / (numMelBands + 1));
            int start = std::clamp (static_cast<int> (std::ceil (lo / binHz)), 0, numBins - 1);
            int end = std::clamp (static_cast<int> (std::floor (hi / binHz)) + 1, start, numBins);

            t.bandWeightOffset[static_cast<size_t> (m)] = static_cast<int> (t.bandWeights.size());
            bool any = false;
            for (int k = start; k < end; ++k)
            {
                const double f = k * binHz;
                const double w = f <= mid ? (f - lo) / (mid - lo) : (hi - f) / (hi - mid);
                t.bandWeights.push_back (static_cast<float> (std::max (0.0, w)));
                any = any || w > 0.0;
            }
            if (! any)
            {
                start = std::clamp (static_cast<int> (std::lround (mid / binHz)), 0, numBins - 1);
                end = start + 1;
                t.bandWeights.resize (static_cast<size_t> (t.bandWeightOffset[static_cast<size_t> (m)]));
                t.bandWeights.push_back (1.0f);
            }
            t.bandStart[static_cast<size_t> (m)] = start;
            t.bandEnd[static_cast<size_t> (m)] = end;
        }
    }

    current = tablesFor (currentSize);
    reset();
}

void FeatureExtractor::reset() noexcept
{
    std::fill (history.begin(), history.end(), 0.0f);
    writePos = 0;
    samplesSinceFrame = 0;
    frame = {};
}

void FeatureExtractor::setFrameSize (int fftSize, int hop) noexcept
{
    if (const auto* t = tablesFor (fftSize))
    {
        current = t;
        currentSize = fftSize;
    }
    hopSize = std::clamp (hop, hopSizes[0], hopSizes[std::size (hopSizes) - 1]);
}

const FeatureExtractor::SizeTables* FeatureExtractor::tablesFor (int size) const noexcept
{
    for (const auto& t : tables)
        if (t.size == size)
            return &t;
    return nullptr;
}

void FeatureExtractor::analyse() noexcept
{
    if (current == nullptr)
        return;

    const int size = current->size;
    double sumSquares = 0.0;
    int read = (writePos - size) & (maxFftSize - 1);
    for (int i = 0; i < size; ++i)
    {
        const float x = history[static_cast<size_t> (read)];
        sumSquares += static_cast<double> (x) * static_cast<double> (x);
        windowed[static_cast<size_t> (i)] = x * current->window[static_cast<size_t> (i)];
        read = (read + 1) & (maxFftSize - 1);
    }
    computeFrame (*current, windowed.data(), static_cast<float> (sumSquares / size));
}

FeatureFrame FeatureExtractor::analyseBuffer (const float* samples, int fftSize) noexcept
{
    const auto* t = tablesFor (fftSize);
    if (t == nullptr)
        return {};

    double sumSquares = 0.0;
    for (int i = 0; i < fftSize; ++i)
    {
        sumSquares += static_cast<double> (samples[i]) * static_cast<double> (samples[i]);
        windowed[static_cast<size_t> (i)] = samples[i] * t->window[static_cast<size_t> (i)];
    }
    computeFrame (*t, windowed.data(), static_cast<float> (sumSquares / fftSize));
    return frame;
}

void FeatureExtractor::computeFrame (const SizeTables& t, const float* input, float meanSquare) noexcept
{
    t.fft->perform (input, bins.data());
    const int numBins = t.size / 2 + 1;
    for (int k = 0; k < numBins; ++k)
        power[static_cast<size_t> (k)] = std::norm (bins[static_cast<size_t> (k)]) * t.powerScale;

    // Mel log energies, then the DCT. Leaving out c0 makes the MFCCs
    // independent of gain: a level change only shifts every log energy.
    std::array<float, numMelBands> logEnergy {};
    for (int m = 0; m < numMelBands; ++m)
    {
        const auto band = static_cast<size_t> (m);
        const float* w = t.bandWeights.data() + t.bandWeightOffset[band];
        float energy = 0.0f;
        for (int k = t.bandStart[band]; k < t.bandEnd[band]; ++k)
            energy += *w++ * power[static_cast<size_t> (k)];
        logEnergy[band] = std::log (energy + powerFloor);
    }
    for (int n = 0; n < numMfcc; ++n)
    {
        float c = 0.0f;
        for (int m = 0; m < numMelBands; ++m)
            c += dct[static_cast<size_t> (n)][static_cast<size_t> (m)] * logEnergy[static_cast<size_t> (m)];
        frame.descriptor[static_cast<size_t> (n)] = c;
    }

    // Centroid and spread (as fractions of Nyquist) and flatness over 40 Hz .. 16 kHz
    const double binToUnit = 2.0 / t.size;  // bin k is k * 2 / size of Nyquist
    double sum = 0.0, weighted = 0.0, logSum = 0.0;
    for (int k = t.firstBin; k <= t.lastBin; ++k)
    {
        const auto p = static_cast<double> (power[static_cast<size_t> (k)]);
        sum += p;
        weighted += p * k * binToUnit;
        logSum += std::log (p + 1.0e-20);
    }
    const int count = t.lastBin - t.firstBin + 1;
    double centroid = 0.0, spread = 0.0, flatness = 0.0;
    if (sum > 1.0e-15)
    {
        centroid = weighted / sum;
        double variance = 0.0;
        for (int k = t.firstBin; k <= t.lastBin; ++k)
        {
            const double d = k * binToUnit - centroid;
            variance += static_cast<double> (power[static_cast<size_t> (k)]) * d * d;
        }
        spread = std::sqrt (variance / sum);
        flatness = std::clamp (std::exp (logSum / count) / (sum / count), 0.0, 1.0);
    }
    frame.descriptor[numMfcc + 0] = static_cast<float> (centroid) * spectralExtrasScale;
    frame.descriptor[numMfcc + 1] = static_cast<float> (spread) * spectralExtrasScale;
    frame.descriptor[numMfcc + 2] = static_cast<float> (flatness) * spectralExtrasScale;

    frame.rmsDb = 10.0f * std::log10 (meanSquare + powerFloor);
}

} // namespace procrustes
