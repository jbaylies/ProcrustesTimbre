/*
    ProcrustesTimbre - real-time orthogonal Procrustes timbre mapping
    Copyright (c) 2026 ProcrustesTimbre contributors. MIT License, see LICENSE.
*/

#pragma once

#include "dsp/MappingEngine.h"
#include "dsp/SolverWorker.h"
#include "io/OscSender.h"

#include <yup_audio_processors/yup_audio_processors.h>

#include <array>
#include <atomic>
#include <mutex>
#include <optional>
#include <vector>

namespace procrustes
{

/** FFT and hop sizes offered by their parameters. */
inline constexpr int fftChoices[] = { 512, 1024, 2048 };
inline constexpr int hopChoices[] = { 128, 256, 512 };

/** Stereo main bus in and out (passed through untouched), a stereo sidechain
    that is only analysed, MIDI in (capture triggers and Mode B targets) and
    MIDI out (the mapped CCs).

    The audio thread runs the MappingEngine. Everything else (the anchor
    bank, solve requests, OSC, the Mapped Out parameters) happens on the
    message thread in timerCallback(). */
class ProcrustesProcessor final : public yup::AudioProcessor
                                , private yup::Timer
{
public:
    ProcrustesProcessor();
    ~ProcrustesProcessor() override;

    // Parameters. Their host IDs never change.
    yup::AudioParameter::Ptr gate, smooth, rank, proper, standardize, mode, extras, fftSize, hopSize,
        targetDims, outputShape, midiOut, midiChannel, firstCc, oscOut, captureTrigger;
    std::array<yup::AudioParameter::Ptr, maxDims> mappedOut, targetValue;

    //==============================================================================
    // Message thread

    TargetMode getMode() const noexcept { return mode->getValue() >= 0.5f ? TargetMode::parameters : TargetMode::sidechain; }
    int getSourceDims() const noexcept { return descriptorDims (extras->getValue() >= 0.5f); }
    int getTargetDims() const noexcept;

    /** Starts a capture: a pair, the source half or the target half. */
    void capture (CaptureKind kind, int replaceIndex = -1);
    bool isSourceLatched() const;

    /** The anchors of the current mode. */
    std::vector<Anchor> getAnchors() const;
    void removeAnchor (int index);
    void clearAnchors();

    /** Bumps whenever the anchors, the solve or the last capture changes. */
    std::uint32_t getChangeCount() const noexcept { return changeCount; }

    SolveResult getSolveResult() const { return solver.latestResult(); }
    const Telemetry& getLatestTelemetry() const noexcept { return latest; }

    /** A one-line message about the last capture, for the UI. */
    yup::String getStatusMessage() const { return statusMessage; }

    yup::String getOscHost() const;
    int getOscPort() const;
    void setOscTarget (const yup::String& host, int port);

    /** The whole setup (anchors, settings, OSC target) as JSON, and back. */
    yup::String toJson() const;
    yup::Result fromJson (const yup::String& json);

    //==============================================================================
    void prepareToPlay (const yup::AudioSpec& spec) override;
    void releaseResources() override {}
    void processBlock (yup::AudioProcessContext<float>& context) override;
    void flush() override;

    bool isBusLayoutSupported (const yup::AudioBusLayout& layout) const override;

    bool hasEditor() const override { return true; }
    yup::AudioProcessorEditor* createEditor() override;

    int getCurrentPreset() const noexcept override { return 0; }
    void setCurrentPreset (int) noexcept override {}
    int getNumPresets() const override { return 0; }
    yup::String getPresetName (int) const override { return {}; }
    void setPresetName (int, yup::StringRef) override {}

    bool supportsDataTreeState() const noexcept override { return true; }
    yup::Result saveStateIntoDataTree (yup::DataTree& state) override;
    yup::Result loadStateFromDataTree (const yup::DataTree& state) override;

private:
    void timerCallback() override;
    void applyCapture (const CaptureResult& result);
    void requestSolve();
    SolveOptions currentSolveOptions() const;
    std::vector<Anchor>& bankFor (TargetMode m) { return m == TargetMode::parameters ? anchorsB : anchorsA; }
    const std::vector<Anchor>& bankFor (TargetMode m) const { return m == TargetMode::parameters ? anchorsB : anchorsA; }

    MappingEngine engine;
    SolverWorker solver;
    bool prepared = false;

    // The anchor banks, one per mode. Guarded because hosts may save or load
    // state off the message thread. Never touched by the audio thread.
    mutable std::mutex bankMutex;
    std::vector<Anchor> anchorsA, anchorsB;
    std::optional<Anchor> latchedSourceA, latchedSourceB;
    yup::String oscHost { "127.0.0.1" };
    int oscPort = 9000;

    std::uint32_t changeCount = 0;
    SolveOptions lastRequested;
    bool solveRequestedOnce = false;
    std::uint32_t lastSolveGeneration = 0;
    Telemetry latest;
    yup::String statusMessage { "Play the source and the sidechain target, then capture a pair" };
    int timerTicks = 0;
    Vec lastMappedOut {};
    std::array<float, maxDims> lastTargetParam {};

    // Audio thread -> message thread: Mode B targets learnt from incoming CCs
    std::array<std::atomic<float>, maxDims> learntTarget {};
    std::atomic<std::uint32_t> learntMask { 0 };
    bool lastCaptureTrigger = false;
    std::atomic<bool> reloadPending { false };
    std::atomic<bool> ignoreCaptureEdge { false };
    std::atomic<bool> midiCaptureRequested { false };

    OscSender osc;
    yup::MidiBuffer scratchMidi;

    YUP_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ProcrustesProcessor)
};

} // namespace procrustes
