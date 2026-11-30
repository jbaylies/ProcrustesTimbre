/*
    ProcrustesTimbre - real-time orthogonal Procrustes timbre mapping
    Copyright (c) 2026 ProcrustesTimbre contributors. MIT License, see LICENSE.
*/

#pragma once

#include "plugin/ProcrustesProcessor.h"
#include "ui/Controls.h"
#include "ui/Views.h"

#include <memory>

namespace procrustes
{

/** The window: the alignment readouts and analysis controls along the top,
    the shared manifold in the middle with the anchor bank beside it, and the
    output meters and routing along the bottom.

    The layout is designed at getPreferredSize() and scaled to fit, keeping
    its aspect ratio. */
class ProcrustesEditor final : public yup::AudioProcessorEditor
{
public:
    explicit ProcrustesEditor (ProcrustesProcessor& processor);
    ~ProcrustesEditor() override;

    bool isResizable() const override { return true; }
    yup::Size<int> getPreferredSize() const override { return { 1120, 740 }; }
    bool shouldPreserveAspectRatio() const override { return true; }

    void resized() override;
    void paint (yup::Graphics& g) override;
    void refreshDisplay (double lastFrameTimeSeconds);

private:
    /** Holds the controls at the design size; the editor scales it. */
    class Content final : public yup::Component
    {
    public:
        Content (ProcrustesEditor& editor, ProcrustesProcessor& processor);
        void resized() override;
        void paint (yup::Graphics& g) override;
        void refresh();

        ProcrustesProcessor& processor;
        ui::ParamKnob gate, smooth, rank, fftSize, hopSize, midiChannel, firstCc, targetDims;
        ui::ParamSwitch proper, standardize, mode, extras, midiOut, oscOut, outputShape;
        ui::FlatButton saveButton, loadButton;
        ui::ManifoldView manifold;
        ui::AnchorBank bank;
        ui::MeterStrip meters;
        ui::TextField oscField;
        SolveResult solve;
        std::uint32_t seenChange = ~0u;

    private:
        void save();
        void load();
        void commitOscField();
        yup::FileChooser::Ptr chooser;
    };

    ProcrustesProcessor& processor;
    std::unique_ptr<Content> content;

    // Calls refreshDisplay() on every frame of the window this is in. Last, so
    // it stops before any of the members above are destroyed.
    yup::FrameAttachment frameAttachment { *this, yup::bindFront (&ProcrustesEditor::refreshDisplay, this) };

    YUP_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ProcrustesEditor)
};

} // namespace procrustes
