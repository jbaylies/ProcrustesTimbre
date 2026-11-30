/*
    ProcrustesTimbre - real-time orthogonal Procrustes timbre mapping
    Copyright (c) 2026 ProcrustesTimbre contributors. MIT License, see LICENSE.
*/

#pragma once

#include "plugin/ProcrustesProcessor.h"
#include "ui/Controls.h"

#include <deque>

namespace procrustes::ui
{

/** The shared manifold: target anchors and the aligned source anchors on the
    top two principal components of the target, residual lines between each
    pair, and the live source as a glowing cursor with a short trail. */
class ManifoldView final : public yup::Component
{
public:
    explicit ManifoldView (ProcrustesProcessor& processor);

    /** Message thread, once per frame. */
    void refresh (const SolveResult& solve, const Telemetry& telemetry);

    void paint (yup::Graphics& g) override;

private:
    yup::Point<float> toScreen (std::array<float, 2> xy, yup::Rectangle<float> area) const;

    ProcrustesProcessor& processor;
    SolveResult solve;
    Telemetry live;
    std::deque<std::array<float, 2>> trail;
};

/** The anchor bank: capture buttons on top, then a scrolling list of the
    anchors with their levels, a recapture and a delete button on each. */
class AnchorBank final : public yup::Component
{
public:
    explicit AnchorBank (ProcrustesProcessor& processor);

    /** Message thread, once per frame. */
    void refresh (const Telemetry& telemetry);

    void resized() override;
    void paint (yup::Graphics& g) override;
    void mouseDown (const yup::MouseEvent& event) override;
    bool mouseWheel (const yup::MouseEvent& event, const yup::MouseWheelData& wheel) override;

private:
    static constexpr float rowHeight = 30.0f;
    yup::Rectangle<float> getListArea() const;
    yup::Rectangle<float> rowBounds (int index) const;
    yup::Rectangle<float> recaptureBounds (yup::Rectangle<float> row) const;
    yup::Rectangle<float> deleteBounds (yup::Rectangle<float> row) const;

    ProcrustesProcessor& processor;
    FlatButton capturePair, captureSource, captureTarget, clearAll;
    std::vector<Anchor> anchors;
    std::uint32_t seenChange = 0;
    float scroll = 0.0f;
    int recapturing = -1;
};

/** The output meters, 0..1 each, with their CC numbers. In Mode B each
    meter also shows its Target value, which can be dragged. */
class MeterStrip final : public yup::Component
{
public:
    explicit MeterStrip (ProcrustesProcessor& processor);

    void refresh (const Telemetry& telemetry);

    void paint (yup::Graphics& g) override;
    void mouseDown (const yup::MouseEvent& event) override;
    void mouseDrag (const yup::MouseEvent& event) override;
    void mouseUp (const yup::MouseEvent& event) override;

private:
    yup::Rectangle<float> meterBounds (int index) const;
    void setTargetFromMouse (yup::Point<float> position);

    ProcrustesProcessor& processor;
    Telemetry live;
    int dragging = -1;
};

/** A one-line text field that reports when editing ends. */
class TextField final : public yup::TextEditor
{
public:
    TextField();
    std::function<void()> onCommit;
    bool keyDown (const yup::KeyPress& key, const yup::Point<float>& position) override;
    void focusLost() override;
};

} // namespace procrustes::ui
