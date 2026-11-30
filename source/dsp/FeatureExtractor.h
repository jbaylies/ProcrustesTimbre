/*
    ProcrustesTimbre - real-time orthogonal Procrustes timbre mapping
    Copyright (c) 2026 ProcrustesTimbre contributors. MIT License, see LICENSE.
*/

#pragma once

#include "dsp/Descriptor.h"
#include "dsp/Fft.h"

#include <complex>
#include <memory>
#include <vector>

namespace procrustes
{

/** One analysis frame of one bus. */
struct FeatureFrame
{
    Vec descriptor {};    // MFCC 1..13, then centroid, spread, flatness (x spectralExtrasScale)
    float rmsDb = -120.0f; // level of the analysis window, dBFS
};

/** STFT -> 26-band mel filterbank (40 Hz - 16 kHz) -> log -> DCT-II, giving
    MFCCs 1..13, plus the normalised spectral centroid, spread and flatness.

    Feed it mono audio in blocks of any size; it produces a frame every hop.
    prepare() builds the tables for every FFT size, so switching size or hop
    on the audio thread never allocates. */
class FeatureExtractor
{
public:
    static constexpr int numMelBands = 26;
    static constexpr float melLowHz = 40.0f;
    static constexpr float melHighHz = 16000.0f;
    static constexpr int maxFftSize = 2048;
    static constexpr int fftSizes[] = { 512, 1024, 2048 };
    static constexpr int hopSizes[] = { 128, 256, 512 };

    FeatureExtractor();
    ~FeatureExtractor();

    /** Allocates. Not on the audio thread. */
    void prepare (double sampleRate);

    /** Clears the history; the next frame comes one hop later. */
    void reset() noexcept;

    /** Takes effect immediately; the history is kept. fftSize must be one of
        fftSizes, hop one of hopSizes. */
    void setFrameSize (int fftSize, int hop) noexcept;

    int getHopSize() const noexcept { return hopSize; }
    int getFftSize() const noexcept { return currentSize; }

    /** Adds one sample. Returns true when a new frame is ready in getFrame(). */
    bool push (float sample) noexcept
    {
        history[static_cast<size_t> (writePos)] = sample;
        writePos = (writePos + 1) & (maxFftSize - 1);
        if (++samplesSinceFrame < hopSize)
            return false;
        samplesSinceFrame = 0;
        analyse();
        return true;
    }

    const FeatureFrame& getFrame() const noexcept { return frame; }

    /** Analyses a whole buffer of exactly fftSize samples at once (tests). */
    FeatureFrame analyseBuffer (const float* samples, int fftSize) noexcept;

private:
    struct SizeTables
    {
        int size = 0;
        std::unique_ptr<RealFft> fft;
        std::vector<float> window;
        float powerScale = 1.0f;  // 1 / (sum of window)^2, scaled for one-sided bins
        int firstBin = 0, lastBin = 0;  // the 40 Hz .. 16 kHz band, for flatness
        std::vector<int> bandStart, bandEnd;  // per mel band, bins [start, end)
        std::vector<float> bandWeights;       // per band, end - start weights, flattened
        std::vector<int> bandWeightOffset;
    };

    void analyse() noexcept;
    void computeFrame (const SizeTables& tables, const float* windowed, float rmsPower) noexcept;
    const SizeTables* tablesFor (int size) const noexcept;

    double sampleRate = 48000.0;
    std::vector<SizeTables> tables;
    std::vector<float> history, windowed, power;
    std::vector<std::complex<float>> bins;
    std::array<std::array<float, numMelBands>, numMfcc> dct {};
    const SizeTables* current = nullptr;
    int currentSize = 1024, hopSize = 256;
    int writePos = 0, samplesSinceFrame = 0;
    FeatureFrame frame;
};

} // namespace procrustes
