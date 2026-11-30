/*
    ProcrustesTimbre - real-time orthogonal Procrustes timbre mapping
    Copyright (c) 2026 ProcrustesTimbre contributors. MIT License, see LICENSE.
*/

#include "plugin/ProcrustesProcessor.h"

#include <algorithm>
#include <cmath>

namespace procrustes
{

namespace
{
using Unit = yup::AudioParameter::ParameterUnit;

yup::AudioBusLayout makeBusLayout()
{
    using Bus = yup::AudioBus;
    return yup::AudioBusLayout ({ Bus ("Input", Bus::Audio, Bus::Input, 2),
                                  Bus ("Sidechain", Bus::Audio, Bus::Input, 2, Bus::Role::Auxiliary),
                                  Bus ("MIDI In", Bus::Midi, Bus::Input, 0) },
                                { Bus ("Output", Bus::Audio, Bus::Output, 2),
                                  Bus ("MIDI Out", Bus::Midi, Bus::Output, 0) });
}

yup::AudioParameter::Ptr toggle (const char* id, const char* name, yup::uint32 hostId, bool defaultOn,
                                 const char* offText, const char* onText)
{
    return yup::AudioParameterBuilder()
        .withID (id)
        .withName (name)
        .withHostID (hostId)
        .withRange (yup::NormalisableRange<float> (0.0f, 1.0f, 1.0f))
        .withDefault (defaultOn ? 1.0f : 0.0f)
        .withStepped (true)
        .withEnum (true)
        .withValueToString ([offText, onText] (float v) { return yup::String (v >= 0.5f ? onText : offText); })
        .withStringToValue ([offText, onText] (const yup::String& text)
                            {
                                if (text.equalsIgnoreCase (onText))
                                    return 1.0f;
                                if (text.equalsIgnoreCase (offText))
                                    return 0.0f;
                                return text.getFloatValue() >= 0.5f ? 1.0f : 0.0f;
                            })
        .build();
}

yup::AudioParameter::Ptr integer (const char* id, const char* name, yup::uint32 hostId, int lo, int hi, int def,
                                  std::function<yup::String (int)> format)
{
    return yup::AudioParameterBuilder()
        .withID (id)
        .withName (name)
        .withHostID (hostId)
        .withRange (yup::NormalisableRange<float> (static_cast<float> (lo), static_cast<float> (hi), 1.0f))
        .withDefault (static_cast<float> (def))
        .withStepped (true)
        .withValueToString ([format] (float v) { return format (static_cast<int> (std::lround (v))); })
        .withStringToValue ([lo, hi] (const yup::String& t)
                            {
                                // The number in "k = 8", "CC 20" or "8 dims"
                                const auto digits = t.fromFirstOccurrenceOf ("=", false, false).trim();
                                const auto number = (digits.isNotEmpty() ? digits : t).retainCharacters ("0123456789-");
                                return static_cast<float> (std::clamp (number.getIntValue(), lo, hi));
                            })
        .build();
}

/** A choice among a few sizes, stored as the index. */
template <size_t N>
yup::AudioParameter::Ptr sizeChoice (const char* id, const char* name, yup::uint32 hostId, const int (&choices)[N], int defaultIndex)
{
    return yup::AudioParameterBuilder()
        .withID (id)
        .withName (name)
        .withHostID (hostId)
        .withRange (yup::NormalisableRange<float> (0.0f, static_cast<float> (N - 1), 1.0f))
        .withDefault (static_cast<float> (defaultIndex))
        .withStepped (true)
        .withEnum (true)
        .withValueToString ([&choices] (float v)
                            { return yup::String (choices[static_cast<size_t> (std::clamp (static_cast<int> (std::lround (v)), 0, static_cast<int> (N) - 1))]); })
        .withStringToValue ([&choices] (const yup::String& t)
                            {
                                const int wanted = t.getIntValue();
                                for (size_t i = 0; i < N; ++i)
                                    if (choices[i] >= wanted)
                                        return static_cast<float> (i);
                                return static_cast<float> (N - 1);
                            })
        .build();
}

yup::AudioParameter::Ptr unitValue (const yup::String& id, const yup::String& name, yup::uint32 hostId)
{
    return yup::AudioParameterBuilder()
        .withID (id)
        .withName (name)
        .withHostID (hostId)
        .withRange (0.0f, 1.0f)
        .withDefault (0.0f)
        .withValueToString ([] (float v) { return yup::String (static_cast<double> (v), 3); })
        .withStringToValue ([] (const yup::String& t) { return std::clamp (t.getFloatValue(), 0.0f, 1.0f); })
        .build();
}

template <size_t N>
int choiceValue (const yup::AudioParameter& p, const int (&choices)[N])
{
    return choices[static_cast<size_t> (std::clamp (static_cast<int> (std::lround (p.getValue())), 0, static_cast<int> (N) - 1))];
}

yup::var vecToVar (const Vec& v, int dims)
{
    yup::var array;
    for (int i = 0; i < dims; ++i)
        array.append (static_cast<double> (v[static_cast<size_t> (i)]));
    return array;
}

Vec varToVec (const yup::var& array)
{
    Vec v {};
    if (array.isArray())
        for (int i = 0; i < std::min (array.size(), maxDims); ++i)
            v[static_cast<size_t> (i)] = static_cast<float> (static_cast<double> (array[i]));
    return v;
}

yup::var anchorsToVar (const std::vector<Anchor>& anchors)
{
    yup::var list;
    for (const auto& anchor : anchors)
    {
        auto* object = new yup::DynamicObject();
        object->setProperty ("source", vecToVar (anchor.source, maxDims));
        object->setProperty ("target", vecToVar (anchor.target, maxDims));
        object->setProperty ("sourceDb", static_cast<double> (anchor.sourceDb));
        object->setProperty ("targetDb", static_cast<double> (anchor.targetDb));
        list.append (yup::var (object));
    }
    if (! list.isArray())
        list = yup::Array<yup::var>();
    return list;
}

std::vector<Anchor> varToAnchors (const yup::var& list)
{
    std::vector<Anchor> anchors;
    if (! list.isArray())
        return anchors;
    for (int i = 0; i < list.size(); ++i)
    {
        const auto& item = list[i];
        Anchor anchor;
        anchor.source = varToVec (item["source"]);
        anchor.target = varToVec (item["target"]);
        anchor.sourceDb = static_cast<float> (static_cast<double> (item.getProperty ("sourceDb", -120.0)));
        anchor.targetDb = static_cast<float> (static_cast<double> (item.getProperty ("targetDb", -120.0)));
        anchors.push_back (anchor);
    }
    return anchors;
}

const yup::Identifier stateType ("ProcrustesTimbreState");
const yup::Identifier setupProperty ("setup");
} // namespace

//==============================================================================
ProcrustesProcessor::ProcrustesProcessor()
    : yup::AudioProcessor ("ProcrustesTimbre", makeBusLayout())
{
    gate = yup::AudioParameterBuilder()
               .withID ("gate")
               .withName ("Gate")
               .withHostID (1)
               .withRange (-90.0f, 0.0f)
               .withDefault (-50.0f)
               .withUnit (Unit::Decibels)
               .withValueToString ([] (float v) { return yup::String (static_cast<double> (v), 1) + " dB"; })
               .withStringToValue ([] (const yup::String& t) { return std::clamp (t.getFloatValue(), -90.0f, 0.0f); })
               .build();

    {
        // Skewed so 25 ms sits at the middle of the knob
        const float skew = std::log (0.5f) / std::log ((25.0f - 1.0f) / (250.0f - 1.0f));
        smooth = yup::AudioParameterBuilder()
                     .withID ("smooth")
                     .withName ("Smoothing")
                     .withHostID (2)
                     .withRange (yup::NormalisableRange<float> (1.0f, 250.0f, 0.0f, skew))
                     .withDefault (40.0f)
                     .withUnit (Unit::Milliseconds)
                     .withValueToString ([] (float v) { return yup::String (static_cast<double> (v), v < 10.0f ? 1 : 0) + " ms"; })
                     .withStringToValue ([] (const yup::String& t) { return std::clamp (t.getFloatValue(), 1.0f, 250.0f); })
                     .build();
    }

    rank = integer ("rank", "PCA Rank", 3, 2, maxDims, 8, [] (int v) { return "k = " + yup::String (v); });
    proper = toggle ("proper", "Rotation", 4, true, "O(k)", "SO(k)");
    standardize = toggle ("standardize", "Standardize", 5, true, "Off", "On");
    mode = toggle ("mode", "Target Mode", 6, false, "Sidechain", "Parameters");
    extras = toggle ("extras", "Descriptors", 7, true, "13 MFCC", "16 (MFCC+Spectral)");
    fftSize = sizeChoice ("fft", "FFT Size", 8, fftChoices, 1);
    hopSize = sizeChoice ("hop", "Hop Size", 9, hopChoices, 1);
    targetDims = integer ("targetDims", "Target Dims", 10, 1, maxDims, 8, [] (int v) { return yup::String (v) + (v == 1 ? " dim" : " dims"); });
    outputShape = toggle ("shape", "Output Shape", 11, false, "Clip", "Soft");
    midiOut = toggle ("midiOut", "MIDI CC Out", 12, true, "Off", "On");
    midiChannel = integer ("midiChannel", "MIDI Channel", 13, 1, 16, 1, [] (int v) { return "Ch " + yup::String (v); });
    firstCc = integer ("firstCc", "First CC", 14, 0, 119, 20, [] (int v) { return "CC " + yup::String (v); });
    oscOut = toggle ("oscOut", "OSC Out", 15, false, "Off", "On");
    captureTrigger = toggle ("capture", "Capture Pair", 16, false, "Idle", "Capture");

    for (const auto& p : { gate, smooth, rank, proper, standardize, mode, extras, fftSize, hopSize,
                           targetDims, outputShape, midiOut, midiChannel, firstCc, oscOut, captureTrigger })
        addParameter (p);

    for (int i = 0; i < maxDims; ++i)
    {
        const auto n = yup::String (i + 1);
        mappedOut[static_cast<size_t> (i)] = unitValue ("out" + n, "Mapped Out " + n, static_cast<yup::uint32> (101 + i));
        addParameter (mappedOut[static_cast<size_t> (i)]);
    }
    for (int i = 0; i < maxDims; ++i)
    {
        const auto n = yup::String (i + 1);
        targetValue[static_cast<size_t> (i)] = unitValue ("target" + n, "Target " + n, static_cast<yup::uint32> (201 + i));
        addParameter (targetValue[static_cast<size_t> (i)]);
    }

    for (auto& t : learntTarget)
        t.store (0.0f);

    scratchMidi.ensureSize (4096);
    startTimerHz (60);
}

ProcrustesProcessor::~ProcrustesProcessor()
{
    stopTimer();
}

int ProcrustesProcessor::getTargetDims() const noexcept
{
    return getMode() == TargetMode::parameters ? static_cast<int> (std::lround (targetDims->getValue())) : getSourceDims();
}

bool ProcrustesProcessor::isBusLayoutSupported (const yup::AudioBusLayout& layout) const
{
    // Mono or stereo main bus (same in and out), mono or stereo sidechain
    int mainIn = -1, mainOut = -1;
    for (const auto& bus : layout.getInputBuses())
    {
        if (bus.getType() != yup::AudioBus::Audio)
            continue;
        if (bus.getRole() == yup::AudioBus::Role::Main)
            mainIn = bus.getNumChannels();
        else if (bus.getNumChannels() > 2)
            return false;
    }
    for (const auto& bus : layout.getOutputBuses())
        if (bus.getType() == yup::AudioBus::Audio)
            mainOut = bus.getNumChannels();
    return mainIn == mainOut && (mainIn == 1 || mainIn == 2);
}

//==============================================================================
void ProcrustesProcessor::prepareToPlay (const yup::AudioSpec& spec)
{
    engine.prepare (static_cast<double> (spec.sampleRate), spec.maxBlockSize);
    scratchMidi.ensureSize (4096);
    prepared = true;
    setLatencySamples (0); // analysis only: the audio passes straight through
}

void ProcrustesProcessor::flush()
{
    if (prepared)
        engine.reset();
}

void ProcrustesProcessor::processBlock (yup::AudioProcessContext<float>& context)
{
    const yup::ScopedNoDenormals noDenormals;

    const int numSamples = context.audio.getNumSamples();
    if (! prepared || numSamples == 0)
        return;

    EngineParams params;
    params.gateDb = gate->getValue();
    params.smoothMs = static_cast<double> (smooth->getValue());
    params.fftSize = choiceValue (*fftSize, fftChoices);
    params.hopSize = choiceValue (*hopSize, hopChoices);
    params.mode = getMode();
    params.softClip = outputShape->getValue() >= 0.5f;
    params.midiOut = midiOut->getValue() >= 0.5f;
    params.midiChannel = static_cast<int> (std::lround (midiChannel->getValue()));
    params.firstCc = static_cast<int> (std::lround (firstCc->getValue()));
    for (size_t i = 0; i < maxDims; ++i)
        params.targetVector[i] = targetValue[i]->getValue();

    // ==== MIDI in: a note-on captures a pair; in Mode B the output CCs
    // coming in set the target vector. Everything else passes through.
    scratchMidi.clear();
    for (const auto metadata : context.midi)
    {
        const auto message = metadata.getMessage();
        if (message.isNoteOn())
        {
            midiCaptureRequested.store (true, std::memory_order_relaxed);
            continue;
        }
        if (params.mode == TargetMode::parameters && message.isController() && message.getChannel() == params.midiChannel)
        {
            const int index = message.getControllerNumber() - params.firstCc;
            if (index >= 0 && index < maxDims)
            {
                const float value = static_cast<float> (message.getControllerValue()) / 127.0f;
                learntTarget[static_cast<size_t> (index)].store (value, std::memory_order_relaxed);
                learntMask.fetch_or (1u << index, std::memory_order_release);
                params.targetVector[static_cast<size_t> (index)] = value;
                continue;
            }
        }
        if (message.isNoteOff())
            continue; // the matching note-on was a capture trigger
        scratchMidi.addEvent (message, metadata.samplePosition);
    }
    if (midiCaptureRequested.exchange (false, std::memory_order_relaxed))
        engine.requestCapture (CaptureKind::pair);

    // The Capture Pair parameter triggers on its rising edge, for automation
    const bool trigger = captureTrigger->getValue() >= 0.5f;
    if (trigger && ! lastCaptureTrigger && ! ignoreCaptureEdge.exchange (false, std::memory_order_acquire))
        engine.requestCapture (CaptureKind::pair);
    else if (trigger && lastCaptureTrigger)
        ignoreCaptureEdge.store (false, std::memory_order_relaxed); // it was already on: nothing to ignore
    lastCaptureTrigger = trigger;

    // ==== Analysis. The main input is already in the output buffer (it
    // passes through untouched); the sidechain is only listened to.
    const auto& mainIn = context.getMainInput();
    const float* mainLeft = nullptr;
    const float* mainRight = nullptr;
    if (mainIn.getNumChannels() > 0)
    {
        mainLeft = mainIn.getReadPointer (0);
        mainRight = mainIn.getNumChannels() > 1 ? mainIn.getReadPointer (1) : nullptr;
    }
    else if (context.audio.getNumChannels() > 0)
    {
        mainLeft = context.audio.getReadPointer (0);
        mainRight = context.audio.getNumChannels() > 1 ? context.audio.getReadPointer (1) : nullptr;
    }

    const auto& side = context.getAuxiliaryInput (0);
    const float* sideLeft = side.getNumChannels() > 0 ? side.getReadPointer (0) : nullptr;
    const float* sideRight = side.getNumChannels() > 1 ? side.getReadPointer (1) : nullptr;

    const auto model = solver.readModel();
    engine.process (mainLeft, mainRight, sideLeft, sideRight, numSamples, params, model);

    // ==== MIDI out: the pass-through events, then the mapped CCs
    context.midi.clear();
    context.midi.addEvents (scratchMidi, 0, numSamples, 0);
    for (const auto& cc : engine.getCcEvents())
        context.midi.addEvent (yup::MidiMessage::controllerEvent (cc.channel, cc.controller, cc.value), cc.sampleOffset);
}

//==============================================================================
void ProcrustesProcessor::capture (CaptureKind kind, int replaceIndex)
{
    engine.requestCapture (kind, replaceIndex);
    statusMessage = kind == CaptureKind::target ? "Capturing the target..." : (kind == CaptureKind::source ? "Capturing the source..." : "Capturing...");
    ++changeCount;
}

bool ProcrustesProcessor::isSourceLatched() const
{
    const std::scoped_lock lock (bankMutex);
    return (getMode() == TargetMode::parameters ? latchedSourceB : latchedSourceA).has_value();
}

std::vector<Anchor> ProcrustesProcessor::getAnchors() const
{
    const std::scoped_lock lock (bankMutex);
    return bankFor (getMode());
}

void ProcrustesProcessor::removeAnchor (int index)
{
    {
        const std::scoped_lock lock (bankMutex);
        auto& bank = bankFor (getMode());
        if (index < 0 || index >= static_cast<int> (bank.size()))
            return;
        bank.erase (bank.begin() + index);
    }
    statusMessage = "Removed anchor " + yup::String (index + 1);
    ++changeCount;
    requestSolve();
}

void ProcrustesProcessor::clearAnchors()
{
    {
        const std::scoped_lock lock (bankMutex);
        bankFor (getMode()).clear();
        (getMode() == TargetMode::parameters ? latchedSourceB : latchedSourceA).reset();
    }
    statusMessage = "Cleared the anchors";
    ++changeCount;
    requestSolve();
}

void ProcrustesProcessor::applyCapture (const CaptureResult& result)
{
    if (! result.ok)
    {
        statusMessage = "Capture failed: the input stayed below the gate";
        ++changeCount;
        return;
    }

    {
        const std::scoped_lock lock (bankMutex);
        auto& bank = bankFor (result.mode);
        auto& latched = result.mode == TargetMode::parameters ? latchedSourceB : latchedSourceA;

        std::optional<Anchor> complete;
        if (result.kind == CaptureKind::pair)
        {
            complete = result.anchor;
        }
        else if (result.kind == CaptureKind::source)
        {
            latched = result.anchor;
            statusMessage = "Source latched: now capture the target";
        }
        else if (result.kind == CaptureKind::target)
        {
            if (! latched.has_value())
            {
                statusMessage = "Capture the source first";
            }
            else
            {
                complete = *latched;
                complete->target = result.anchor.target;
                complete->targetDb = result.anchor.targetDb;
                latched.reset();
            }
        }

        if (complete.has_value())
        {
            if (result.replaceIndex >= 0 && result.replaceIndex < static_cast<int> (bank.size()))
            {
                bank[static_cast<size_t> (result.replaceIndex)] = *complete;
                statusMessage = "Recaptured anchor " + yup::String (result.replaceIndex + 1);
            }
            else
            {
                bank.push_back (*complete);
                statusMessage = "Captured anchor " + yup::String (static_cast<int> (bank.size()));
            }
        }
    }
    ++changeCount;
    requestSolve();
}

SolveOptions ProcrustesProcessor::currentSolveOptions() const
{
    SolveOptions options;
    options.sourceDims = getSourceDims();
    options.targetDims = getTargetDims();
    options.rank = static_cast<int> (std::lround (rank->getValue()));
    options.properRotation = proper->getValue() >= 0.5f;
    options.standardize = standardize->getValue() >= 0.5f;
    options.targetIsNormalized = getMode() == TargetMode::parameters;
    return options;
}

void ProcrustesProcessor::requestSolve()
{
    lastRequested = currentSolveOptions();
    solveRequestedOnce = true;
    solver.request (getAnchors(), lastRequested);
}

//==============================================================================
void ProcrustesProcessor::timerCallback()
{
    ++timerTicks;

    if (reloadPending.exchange (false, std::memory_order_acquire))
    {
        statusMessage = "Loaded " + yup::String (static_cast<int> (getAnchors().size())) + " anchors";
        ++changeCount;
        requestSolve();
    }

    // Captures finished on the audio thread
    CaptureResult result;
    while (engine.captures.pop (result))
        applyCapture (result);

    // Settings that change the solve
    const auto options = currentSolveOptions();
    if (! solveRequestedOnce || options.sourceDims != lastRequested.sourceDims || options.targetDims != lastRequested.targetDims
        || options.rank != lastRequested.rank || options.properRotation != lastRequested.properRotation
        || options.standardize != lastRequested.standardize || options.targetIsNormalized != lastRequested.targetIsNormalized)
    {
        requestSolve();
        ++changeCount;
    }
    if (const auto generation = solver.getGeneration(); generation != lastSolveGeneration)
    {
        lastSolveGeneration = generation;
        ++changeCount;
    }

    // Telemetry: keep only the newest frame
    Telemetry t;
    bool fresh = false;
    while (engine.telemetry.pop (t))
        fresh = true;
    if (fresh)
        latest = t;

    // Mode B targets learnt from MIDI become the Target parameters
    if (const auto mask = learntMask.exchange (0, std::memory_order_acquire); mask != 0)
        for (int i = 0; i < maxDims; ++i)
            if ((mask >> i) & 1u)
                targetValue[static_cast<size_t> (i)]->setValueNotifyingHost (learntTarget[static_cast<size_t> (i)].load (std::memory_order_relaxed));

    // The capture parameter is momentary: drop it back once it has fired
    if (captureTrigger->getValue() >= 0.5f && timerTicks % 15 == 0)
        captureTrigger->setValueNotifyingHost (0.0f);

    if (! fresh)
        return;

    // OSC at the timer rate (60 Hz)
    if (oscOut->getValue() >= 0.5f && latest.mapping)
    {
        yup::String host;
        int port = 0;
        {
            const std::scoped_lock lock (bankMutex);
            host = oscHost;
            port = oscPort;
        }
        osc.send (host, port, "/procrustes/mapped", latest.output.data(), latest.outputs);
        osc.send (host, port, "/procrustes/pca", latest.xy.data(), 2);
    }

    // Mapped Out parameters at 30 Hz, only when they move
    if (timerTicks % 2 == 0 && latest.mapping)
    {
        for (int i = 0; i < latest.outputs; ++i)
        {
            const auto d = static_cast<size_t> (i);
            if (std::abs (latest.output[d] - lastMappedOut[d]) > 1.0e-4f)
            {
                lastMappedOut[d] = latest.output[d];
                mappedOut[d]->setValueNotifyingHost (latest.output[d]);
            }
        }
    }
}

//==============================================================================
yup::String ProcrustesProcessor::getOscHost() const
{
    const std::scoped_lock lock (bankMutex);
    return oscHost;
}

int ProcrustesProcessor::getOscPort() const
{
    const std::scoped_lock lock (bankMutex);
    return oscPort;
}

void ProcrustesProcessor::setOscTarget (const yup::String& host, int port)
{
    const std::scoped_lock lock (bankMutex);
    oscHost = host.trim();
    oscPort = std::clamp (port, 1, 65535);
}

yup::String ProcrustesProcessor::toJson() const
{
    auto* root = new yup::DynamicObject();
    root->setProperty ("format", "ProcrustesTimbre");
    root->setProperty ("version", 1);

    auto* settings = new yup::DynamicObject();
    for (const auto& parameter : getParameters())
    {
        settings->setProperty (parameter->getID(), static_cast<double> (parameter->getValue()));
    }
    root->setProperty ("settings", yup::var (settings));

    {
        const std::scoped_lock lock (bankMutex);
        auto* anchors = new yup::DynamicObject();
        anchors->setProperty ("sidechain", anchorsToVar (anchorsA));
        anchors->setProperty ("parameters", anchorsToVar (anchorsB));
        root->setProperty ("anchors", yup::var (anchors));

        auto* oscObject = new yup::DynamicObject();
        oscObject->setProperty ("host", oscHost);
        oscObject->setProperty ("port", oscPort);
        root->setProperty ("osc", yup::var (oscObject));
    }

    // The solved transform, for reference: it is solved again on load
    const auto solved = solver.latestResult();
    if (solved.ok)
    {
        const auto& m = solved.model;
        auto* model = new yup::DynamicObject();
        model->setProperty ("rank", solved.rank);
        model->setProperty ("scale", solved.scale);
        model->setProperty ("quality", solved.quality);
        model->setProperty ("residual", solved.residual);
        model->setProperty ("muA", vecToVar (m.muA, m.sourceDims));
        model->setProperty ("muB", vecToVar (m.muB, m.targetDims));
        yup::var rows;
        for (int i = 0; i < m.targetDims; ++i)
            rows.append (vecToVar (m.T[static_cast<size_t> (i)], m.sourceDims));
        model->setProperty ("transformStandardized", rows);
        root->setProperty ("model", yup::var (model));
    }

    return yup::JSON::toString (yup::var (root));
}

yup::Result ProcrustesProcessor::fromJson (const yup::String& json)
{
    yup::var root;
    if (const auto parsed = yup::JSON::parse (json, root); parsed.failed())
        return parsed;
    if (root["format"].toString() != "ProcrustesTimbre")
        return yup::Result::fail ("Not a ProcrustesTimbre file");

    if (const auto* settings = root["settings"].getDynamicObject())
    {
        for (const auto& parameter : getParameters())
        {
            const auto id = yup::Identifier (parameter->getID());
            if (! settings->hasProperty (id))
                continue;
            const auto value = static_cast<float> (static_cast<double> (settings->getProperty (id)));
            // Restoring the trigger switched on must not fire a capture
            if (parameter == captureTrigger && value >= 0.5f)
                ignoreCaptureEdge.store (true, std::memory_order_release);
            parameter->setValueNotifyingHost (value);
        }
    }

    {
        const std::scoped_lock lock (bankMutex);
        anchorsA = varToAnchors (root["anchors"]["sidechain"]);
        anchorsB = varToAnchors (root["anchors"]["parameters"]);
        latchedSourceA.reset();
        latchedSourceB.reset();
        if (const auto& o = root["osc"]; o.isObject())
        {
            oscHost = o.getProperty ("host", "127.0.0.1").toString();
            oscPort = std::clamp (static_cast<int> (o.getProperty ("port", 9000)), 1, 65535);
        }
    }

    // Hosts may load state off the message thread: the timer picks it up
    reloadPending.store (true, std::memory_order_release);
    return yup::Result::ok();
}

yup::Result ProcrustesProcessor::saveStateIntoDataTree (yup::DataTree& state)
{
    state = yup::DataTree (stateType);
    auto transaction = state.beginTransaction();
    transaction.setProperty ("version", 1);
    transaction.setProperty (setupProperty, toJson());
    return yup::Result::ok();
}

yup::Result ProcrustesProcessor::loadStateFromDataTree (const yup::DataTree& state)
{
    if (state.getType() != stateType)
        return yup::Result::fail ("Not a ProcrustesTimbre state");
    return fromJson (state.getProperty (setupProperty).toString());
}

} // namespace procrustes

//==============================================================================
extern "C" yup::AudioProcessor* createPluginProcessor()
{
    return new procrustes::ProcrustesProcessor();
}
