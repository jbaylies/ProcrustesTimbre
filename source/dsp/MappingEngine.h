/*
    ProcrustesTimbre - real-time orthogonal Procrustes timbre mapping
    Copyright (c) 2026 ProcrustesTimbre contributors. MIT License, see LICENSE.
*/

#pragma once

#include "dsp/FeatureExtractor.h"
#include "dsp/ProcrustesSolver.h"
#include "dsp/SmoothCD.h"
#include "dsp/SpscQueue.h"

#include <atomic>
#include <cstdint>
#include <vector>

namespace procrustes
{

/** The engine's settings for one block, read from the parameters. */
struct EngineParams
{
    float gateDb = -50.0f;
    double smoothMs = 40.0;
    int fftSize = 1024;
    int hopSize = 256;
    TargetMode mode = TargetMode::sidechain;
    bool softClip = false;
    bool midiOut = true;
    int midiChannel = 1;   // 1..16
    int firstCc = 20;      // output i goes to CC firstCc + i
    Vec targetVector {};   // Mode B: the control values to pair with (0..1)
};

enum class CaptureKind : int
{
    none = 0,
    pair,    // source and target together
    source,  // first half of the two-step latch
    target   // second half
};

/** A finished capture, handed to the message thread. */
struct CaptureResult
{
    CaptureKind kind = CaptureKind::none;
    TargetMode mode = TargetMode::sidechain;
    int replaceIndex = -1; // -1 appends
    bool ok = false;
    Anchor anchor;
};

/** What the UI, OSC and the host parameters see of each analysis frame. */
struct Telemetry
{
    Vec source {};          // live source descriptor
    Vec sidechain {};       // live sidechain descriptor
    Vec output {};          // smoothed outputs, 0..1
    std::array<float, 2> xy {}; // smoothed cursor in the manifold view
    float sourceDb = -120.0f, sidechainDb = -120.0f;
    bool sourceOpen = false, sidechainOpen = false;
    bool mapping = false;   // a valid model is driving the outputs
    int outputs = 0;        // how many outputs are in use
    float captureProgress = -1.0f; // 0..1 while capturing, else -1
    std::uint32_t modelGeneration = 0;
};

/** A MIDI CC to send, at a sample offset within the block. */
struct CcEvent
{
    int sampleOffset = 0;
    std::uint8_t channel = 1, controller = 0, value = 0;
};

/** Everything that runs on the audio thread: analysis of both buses, anchor
    capture, the mapping, smoothing and CC generation. No allocations, locks
    or system calls after prepare(). */
class MappingEngine
{
public:
    /** How long a capture averages the descriptors for. */
    static constexpr double captureSeconds = 0.15;
    /** A capture that can't collect enough frames above the gate gives up. */
    static constexpr double captureTimeoutSeconds = 2.0;

    /** Allocates. Not on the audio thread. */
    void prepare (double sampleRate, int maxBlockSize);
    void reset() noexcept;

    /** Any thread: starts a capture at the next frame. */
    void requestCapture (CaptureKind kind, int replaceIndex = -1) noexcept;

    /** Analyses one block. The right channels may be null (mono buses); a
        null sidechain is silence. CC events land in getCcEvents(). */
    void process (const float* mainLeft, const float* mainRight,
                  const float* sideLeft, const float* sideRight,
                  int numSamples, const EngineParams& params, const TransformModel& model) noexcept;

    const std::vector<CcEvent>& getCcEvents() const noexcept { return ccEvents; }

    /** Forces every active output to be sent again at the next frame. */
    void resendAllCcs() noexcept { resendCcs.store (true, std::memory_order_relaxed); }

    /** Message thread only. */
    SpscQueue<Telemetry, 256> telemetry;
    SpscQueue<CaptureResult, 32> captures;

private:
    void handleFrame (int sampleOffset, const EngineParams& params, const TransformModel& model) noexcept;
    void advanceCapture (const FeatureFrame& a, const FeatureFrame& b, bool openA, bool openB,
                         const EngineParams& params) noexcept;

    struct Capture
    {
        CaptureKind kind = CaptureKind::none;
        int replaceIndex = -1;
        int frames = 0, elapsed = 0;
        std::array<double, maxDims> sumA {}, sumB {};
        double sumDbA = 0.0, sumDbB = 0.0;
    };

    double sampleRate = 48000.0;
    FeatureExtractor sourceAnalysis, sidechainAnalysis;
    std::array<SmoothCD, maxDims> smoothers;
    std::array<SmoothCD, 2> cursor;
    Vec outputTargets {};
    std::array<float, 2> cursorTarget {};
    std::array<int, maxDims> lastSent {};
    std::atomic<bool> resendCcs { true };
    std::vector<CcEvent> ccEvents;
    size_t maxCcEvents = 0;

    std::atomic<int> requestedKind { 0 }, requestedIndex { -1 };
    Capture capture;
    std::uint32_t lastGeneration = 0;
    int lastFftSize = 0, lastHopSize = 0;
};

} // namespace procrustes
