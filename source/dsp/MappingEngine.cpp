/*
    ProcrustesTimbre - real-time orthogonal Procrustes timbre mapping
    Copyright (c) 2026 ProcrustesTimbre contributors. MIT License, see LICENSE.
*/

#include "dsp/MappingEngine.h"

#include <algorithm>
#include <cmath>

namespace procrustes
{

namespace
{
/** Maps the calibrated range to 0..1 with a hard clip, or squashes it into
    0.12..0.88 with a tanh that saturates smoothly beyond. */
float shapeOutput (float normalized, bool soft) noexcept
{
    if (! std::isfinite (normalized))
        return 0.5f;
    if (soft)
        return 0.5f + 0.5f * std::tanh (2.0f * (normalized - 0.5f));
    return std::clamp (normalized, 0.0f, 1.0f);
}
} // namespace

void MappingEngine::prepare (double newSampleRate, int maxBlockSize)
{
    sampleRate = newSampleRate > 0.0 ? newSampleRate : 48000.0;
    sourceAnalysis.prepare (sampleRate);
    sidechainAnalysis.prepare (sampleRate);

    // At most one frame per smallest hop in a block, each with every output
    const int framesPerBlock = std::max (1, maxBlockSize) / FeatureExtractor::hopSizes[0] + 2;
    maxCcEvents = static_cast<size_t> (framesPerBlock * maxDims);
    ccEvents.clear();
    ccEvents.reserve (maxCcEvents);
    lastFftSize = lastHopSize = 0;
    reset();
}

void MappingEngine::reset() noexcept
{
    sourceAnalysis.reset();
    sidechainAnalysis.reset();
    for (auto& s : smoothers)
        s.reset (0.0);
    for (auto& c : cursor)
        c.reset (0.0);
    outputTargets = {};
    cursorTarget = {};
    lastSent.fill (-1);
    capture = {};
}

void MappingEngine::requestCapture (CaptureKind kind, int replaceIndex) noexcept
{
    requestedIndex.store (replaceIndex, std::memory_order_relaxed);
    requestedKind.store (static_cast<int> (kind), std::memory_order_release);
}

void MappingEngine::process (const float* mainLeft, const float* mainRight,
                             const float* sideLeft, const float* sideRight,
                             int numSamples, const EngineParams& params, const TransformModel& model) noexcept
{
    ccEvents.clear();

    if (params.fftSize != lastFftSize || params.hopSize != lastHopSize)
    {
        // Both buses share one frame clock, so their frames line up
        sourceAnalysis.setFrameSize (params.fftSize, params.hopSize);
        sidechainAnalysis.setFrameSize (params.fftSize, params.hopSize);
        lastFftSize = params.fftSize;
        lastHopSize = params.hopSize;
    }

    if (model.generation != lastGeneration)
    {
        lastGeneration = model.generation;
        lastSent.fill (-1); // the outputs may mean something else now
    }
    if (resendCcs.exchange (false, std::memory_order_relaxed))
        lastSent.fill (-1);

    for (int i = 0; i < numSamples; ++i)
    {
        const float a = mainLeft == nullptr ? 0.0f : (mainRight == nullptr ? mainLeft[i] : 0.5f * (mainLeft[i] + mainRight[i]));
        const float b = sideLeft == nullptr ? 0.0f : (sideRight == nullptr ? sideLeft[i] : 0.5f * (sideLeft[i] + sideRight[i]));
        const bool frameReady = sourceAnalysis.push (a);
        sidechainAnalysis.push (b);
        if (frameReady)
            handleFrame (i, params, model);
    }
}

void MappingEngine::handleFrame (int sampleOffset, const EngineParams& params, const TransformModel& model) noexcept
{
    const auto& a = sourceAnalysis.getFrame();
    const auto& b = sidechainAnalysis.getFrame();
    const bool openA = a.rmsDb >= params.gateDb;
    const bool openB = b.rmsDb >= params.gateDb;

    advanceCapture (a, b, openA, openB, params);

    // While the source is gated the outputs hold where they were, so pauses
    // and room noise never drag the target around
    const bool mapping = model.valid;
    const int outputs = mapping ? model.targetDims : 0;
    if (mapping && openA)
    {
        Vec target {};
        model.map (a.descriptor, target, cursorTarget);
        for (int i = 0; i < outputs; ++i)
        {
            const auto d = static_cast<size_t> (i);
            const float range = model.hi[d] - model.lo[d];
            outputTargets[d] = shapeOutput ((target[d] - model.lo[d]) / (range != 0.0f ? range : 1.0f), params.softClip);
        }
    }

    const double dt = params.hopSize / sampleRate;
    const double tau = std::clamp (params.smoothMs, 1.0, 250.0) * 0.001;
    Telemetry t;
    for (int i = 0; i < maxDims; ++i)
    {
        const auto d = static_cast<size_t> (i);
        const double value = smoothers[d].step (static_cast<double> (outputTargets[d]), dt, tau);
        t.output[d] = std::clamp (static_cast<float> (value), 0.0f, 1.0f);
    }
    t.xy = { static_cast<float> (cursor[0].step (static_cast<double> (cursorTarget[0]), dt, tau)),
             static_cast<float> (cursor[1].step (static_cast<double> (cursorTarget[1]), dt, tau)) };

    if (params.midiOut && outputs > 0)
    {
        const auto channel = static_cast<std::uint8_t> (std::clamp (params.midiChannel, 1, 16));
        for (int i = 0; i < outputs; ++i)
        {
            const int cc = params.firstCc + i;
            const auto d = static_cast<size_t> (i);
            const int value = static_cast<int> (std::lround (t.output[d] * 127.0f));
            if (cc > 119 || value == lastSent[d] || ccEvents.size() >= maxCcEvents)
                continue; // 120..127 are channel mode messages
            lastSent[d] = value;
            ccEvents.push_back ({ sampleOffset, channel, static_cast<std::uint8_t> (cc), static_cast<std::uint8_t> (value) });
        }
    }

    t.source = a.descriptor;
    t.sidechain = b.descriptor;
    t.sourceDb = a.rmsDb;
    t.sidechainDb = b.rmsDb;
    t.sourceOpen = openA;
    t.sidechainOpen = openB;
    t.mapping = mapping;
    t.outputs = outputs;
    t.modelGeneration = model.generation;
    if (capture.kind != CaptureKind::none)
    {
        const double needed = std::ceil (captureSeconds * sampleRate / params.hopSize);
        t.captureProgress = static_cast<float> (std::min (1.0, capture.frames / needed));
    }
    telemetry.push (t);
}

void MappingEngine::advanceCapture (const FeatureFrame& a, const FeatureFrame& b, bool openA, bool openB,
                                    const EngineParams& params) noexcept
{
    if (const int requested = requestedKind.exchange (0, std::memory_order_acquire); requested != 0)
    {
        capture = {};
        capture.kind = static_cast<CaptureKind> (requested);
        capture.replaceIndex = requestedIndex.load (std::memory_order_relaxed);
    }
    if (capture.kind == CaptureKind::none)
        return;

    const bool sidechainTarget = params.mode == TargetMode::sidechain;
    const bool needsSource = capture.kind != CaptureKind::target;
    const bool needsSidechain = sidechainTarget && capture.kind != CaptureKind::source;

    CaptureResult result;
    result.kind = capture.kind;
    result.mode = params.mode;
    result.replaceIndex = capture.replaceIndex;

    // A Mode B target is the control vector as it is now: nothing to listen to
    if (! needsSource && ! needsSidechain)
    {
        result.ok = true;
        result.anchor.target = params.targetVector;
        capture = {};
        captures.push (result);
        return;
    }

    ++capture.elapsed;
    if ((! needsSource || openA) && (! needsSidechain || openB))
    {
        ++capture.frames;
        for (size_t d = 0; d < maxDims; ++d)
        {
            capture.sumA[d] += static_cast<double> (a.descriptor[d]);
            capture.sumB[d] += static_cast<double> (b.descriptor[d]);
        }
        capture.sumDbA += static_cast<double> (a.rmsDb);
        capture.sumDbB += static_cast<double> (b.rmsDb);
    }

    const int needed = std::max (3, static_cast<int> (std::ceil (captureSeconds * sampleRate / params.hopSize)));
    const int timeout = static_cast<int> (std::ceil (captureTimeoutSeconds * sampleRate / params.hopSize));
    if (capture.frames < needed && capture.elapsed < timeout)
        return;

    result.ok = capture.frames >= needed;
    if (result.ok)
    {
        const double count = capture.frames;
        for (size_t d = 0; d < maxDims; ++d)
        {
            result.anchor.source[d] = static_cast<float> (capture.sumA[d] / count);
            result.anchor.target[d] = sidechainTarget ? static_cast<float> (capture.sumB[d] / count) : params.targetVector[d];
        }
        result.anchor.sourceDb = static_cast<float> (capture.sumDbA / count);
        result.anchor.targetDb = sidechainTarget ? static_cast<float> (capture.sumDbB / count) : 0.0f;
    }
    capture = {};
    captures.push (result);
}

} // namespace procrustes
