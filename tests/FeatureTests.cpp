/*
    ProcrustesTimbre - real-time orthogonal Procrustes timbre mapping
    Copyright (c) 2026 ProcrustesTimbre contributors. MIT License, see LICENSE.
*/

#include "dsp/Fft.h"
#include "dsp/FeatureExtractor.h"
#include "dsp/MappingEngine.h"

#include <doctest/doctest.h>

#include <cmath>
#include <numbers>
#include <random>

using namespace procrustes;

namespace
{
constexpr double sampleRate = 48000.0;

/** A harmonic tone whose brightness falls with rolloff: harmonic h has
    amplitude h^-rolloff. oddOnly gives a hollow, clarinet-like spectrum. */
std::vector<float> tone (double f0, double rolloff, bool oddOnly, int numSamples, float gain = 0.3f)
{
    std::vector<float> out (static_cast<size_t> (numSamples), 0.0f);
    for (int h = 1; h * f0 < 15000.0; ++h)
    {
        if (oddOnly && h % 2 == 0)
            continue;
        const double amp = std::pow (h, -rolloff);
        const double w = 2.0 * std::numbers::pi * h * f0 / sampleRate;
        for (int i = 0; i < numSamples; ++i)
            out[static_cast<size_t> (i)] += static_cast<float> (amp * std::sin (w * i));
    }
    float peak = 0.0f;
    for (const float x : out)
        peak = std::max (peak, std::abs (x));
    for (auto& x : out)
        x *= gain / peak;
    return out;
}

double distance (const Vec& a, const Vec& b, int dims)
{
    double sum = 0.0;
    for (int i = 0; i < dims; ++i)
        sum += std::pow (a[static_cast<size_t> (i)] - b[static_cast<size_t> (i)], 2.0);
    return std::sqrt (sum);
}
} // namespace

TEST_CASE ("The real FFT matches a direct DFT")
{
    constexpr int n = 512;
    std::mt19937 rng (11);
    std::uniform_real_distribution<float> uniform (-1.0f, 1.0f);
    std::vector<float> x (n);
    for (auto& v : x)
        v = uniform (rng);

    RealFft fft (n);
    std::vector<std::complex<float>> bins (n / 2 + 1);
    fft.perform (x.data(), bins.data());

    double worst = 0.0;
    for (int k = 0; k <= n / 2; ++k)
    {
        std::complex<double> sum;
        for (int i = 0; i < n; ++i)
            sum += static_cast<double> (x[static_cast<size_t> (i)]) * std::polar (1.0, -2.0 * std::numbers::pi * k * i / n);
        worst = std::max (worst, std::abs (sum - std::complex<double> (bins[static_cast<size_t> (k)])));
    }
    CHECK (worst < 1e-3);
}

TEST_CASE ("Spectral descriptors follow the spectrum")
{
    FeatureExtractor fx;
    fx.prepare (sampleRate);

    std::vector<float> pure (2048);
    for (int i = 0; i < 2048; ++i)
        pure[static_cast<size_t> (i)] = 0.5f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 2400.0 * i / sampleRate));
    const auto frame = fx.analyseBuffer (pure.data(), 2048);
    const float centroid = frame.descriptor[numMfcc] / spectralExtrasScale;
    CHECK (centroid == doctest::Approx (2400.0 / 24000.0).epsilon (0.02));
    CHECK (frame.descriptor[numMfcc + 2] / spectralExtrasScale < 0.05f); // a sine is not flat
    CHECK (frame.rmsDb == doctest::Approx (20.0 * std::log10 (0.5 / std::sqrt (2.0))).epsilon (0.02));

    std::mt19937 rng (12);
    std::normal_distribution<float> normal (0.0f, 0.1f);
    std::vector<float> noise (2048);
    for (auto& v : noise)
        v = normal (rng);
    const auto noiseFrame = fx.analyseBuffer (noise.data(), 2048);
    CHECK (noiseFrame.descriptor[numMfcc + 2] / spectralExtrasScale > 0.4f); // white noise is
    CHECK (noiseFrame.descriptor[numMfcc] > frame.descriptor[numMfcc]);
}

TEST_CASE ("MFCCs ignore gain; the level doesn't")
{
    FeatureExtractor fx;
    fx.prepare (sampleRate);
    auto loud = tone (220.0, 1.0, false, 1024, 0.5f);
    auto quiet = loud;
    for (auto& v : quiet)
        v *= 0.1f;
    const auto a = fx.analyseBuffer (loud.data(), 1024);
    const auto b = fx.analyseBuffer (quiet.data(), 1024);
    for (int i = 0; i < maxDims; ++i)
        CHECK (a.descriptor[static_cast<size_t> (i)] == doctest::Approx (b.descriptor[static_cast<size_t> (i)]).epsilon (1e-3).scale (1.0));
    CHECK (a.rmsDb - b.rmsDb == doctest::Approx (20.0f).epsilon (0.01));
}

TEST_CASE ("Streaming produces one frame per hop")
{
    FeatureExtractor fx;
    fx.prepare (sampleRate);
    for (const int hop : FeatureExtractor::hopSizes)
    {
        fx.setFrameSize (1024, hop);
        fx.reset();
        int frames = 0;
        for (int i = 0; i < 48000; ++i)
            frames += fx.push (0.0f) ? 1 : 0;
        CHECK (frames == 48000 / hop);
    }
}

TEST_CASE ("End to end: capture anchors from audio, solve, and map a live source")
{
    // The source is a bright-to-dark sawtooth family; the sidechain target is
    // a hollow odd-harmonic family a fifth up with the same brightness steps
    const std::vector<double> rolloffs { 0.4, 0.8, 1.2, 1.6, 2.0, 2.6 };
    constexpr int seconds = 1;
    const int n = static_cast<int> (sampleRate) * seconds;

    MappingEngine engine;
    engine.prepare (sampleRate, 512);
    EngineParams params;
    params.gateDb = -60.0f;
    TransformModel noModel;

    std::vector<Anchor> anchors;
    for (const double rolloff : rolloffs)
    {
        const auto src = tone (220.0, rolloff, false, n);
        const auto tgt = tone (330.0, rolloff, true, n);
        engine.requestCapture (CaptureKind::pair);
        for (int start = 0; start < n; start += 512)
            engine.process (src.data() + start, nullptr, tgt.data() + start, nullptr, std::min (512, n - start), params, noModel);

        CaptureResult result;
        REQUIRE (engine.captures.pop (result));
        CHECK (result.ok);
        CHECK (result.kind == CaptureKind::pair);
        anchors.push_back (result.anchor);
    }

    SolveOptions options;
    options.sourceDims = options.targetDims = descriptorDims (true);
    const auto solved = solveProcrustes (anchors, options);
    REQUIRE (solved.ok);
    CHECK (solved.rank == 5);
    CHECK (solved.quality > 0.8);

    // A live source like anchor 2 lands nearest target anchor 2
    for (size_t probe = 0; probe < rolloffs.size(); ++probe)
    {
        Vec mapped {};
        std::array<float, 2> xy {};
        solved.model.map (anchors[probe].source, mapped, xy);
        size_t nearest = 0;
        for (size_t i = 1; i < anchors.size(); ++i)
            if (distance (mapped, anchors[i].target, 16) < distance (mapped, anchors[nearest].target, 16))
                nearest = i;
        CHECK (nearest == probe);
    }

    // With the model running, the outputs move and CCs go out
    const auto live = tone (220.0, 0.6, false, n);
    std::vector<float> silence (static_cast<size_t> (n), 0.0f);
    Telemetry last;
    int ccs = 0;
    for (int start = 0; start < n; start += 512)
    {
        engine.process (live.data() + start, nullptr, silence.data() + start, nullptr, std::min (512, n - start), params, solved.model);
        ccs += static_cast<int> (engine.getCcEvents().size());
        while (engine.telemetry.pop (last)) {}
    }
    CHECK (last.mapping);
    CHECK (last.sourceOpen);
    CHECK_FALSE (last.sidechainOpen);
    CHECK (last.outputs == 16);
    CHECK (ccs > 0);
}

TEST_CASE ("A capture below the gate times out and fails")
{
    MappingEngine engine;
    engine.prepare (sampleRate, 256);
    EngineParams params;
    TransformModel noModel;
    std::vector<float> silence (256, 0.0f);
    engine.requestCapture (CaptureKind::source);
    for (int i = 0; i < 48000 * 3 / 256; ++i)
        engine.process (silence.data(), nullptr, nullptr, nullptr, 256, params, noModel);
    CaptureResult result;
    REQUIRE (engine.captures.pop (result));
    CHECK_FALSE (result.ok);
}

TEST_CASE ("Mode B target captures take the control vector at once")
{
    MappingEngine engine;
    engine.prepare (sampleRate, 256);
    EngineParams params;
    params.mode = TargetMode::parameters;
    params.targetVector[0] = 0.25f;
    TransformModel noModel;
    std::vector<float> silence (256, 0.0f);
    engine.requestCapture (CaptureKind::target);
    for (int i = 0; i < 4; ++i)
        engine.process (silence.data(), nullptr, nullptr, nullptr, 256, params, noModel);
    CaptureResult result;
    REQUIRE (engine.captures.pop (result));
    CHECK (result.ok);
    CHECK (result.anchor.target[0] == 0.25f);
}
