/*
    ProcrustesTimbre - real-time orthogonal Procrustes timbre mapping
    Copyright (c) 2026 ProcrustesTimbre contributors. MIT License, see LICENSE.
*/

#include "ui/Views.h"

#include <algorithm>
#include <cmath>

namespace procrustes::ui
{

namespace
{
constexpr size_t trailLength = 90;

float dbToUnit (float db) { return std::clamp ((db + 60.0f) / 60.0f, 0.0f, 1.0f); }

void fillCircle (yup::Graphics& g, yup::Point<float> c, float r)
{
    g.fillEllipse (c.getX() - r, c.getY() - r, 2.0f * r, 2.0f * r);
}

void strokeCircle (yup::Graphics& g, yup::Point<float> c, float r)
{
    g.strokeEllipse (c.getX() - r, c.getY() - r, 2.0f * r, 2.0f * r);
}
} // namespace

//==============================================================================
ManifoldView::ManifoldView (ProcrustesProcessor& p)
    : yup::Component ("ManifoldView")
    , processor (p)
{
    setOpaque (false);
}

void ManifoldView::refresh (const SolveResult& newSolve, const Telemetry& telemetry)
{
    if (newSolve.model.generation != solve.model.generation || newSolve.numAnchors != solve.numAnchors || newSolve.ok != solve.ok)
        trail.clear();
    solve = newSolve;
    live = telemetry;
    if (live.mapping && live.sourceOpen)
    {
        trail.push_back (live.xy);
        while (trail.size() > trailLength)
            trail.pop_front();
    }
    repaint();
}

yup::Point<float> ManifoldView::toScreen (std::array<float, 2> xy, yup::Rectangle<float> area) const
{
    const auto& m = solve.model;
    const float scale = 0.5f * std::min (area.getWidth(), area.getHeight()) / std::max (1.0e-6f, m.viewHalfSize[0]);
    return { area.getCenterX() + (xy[0] - m.viewCentre[0]) * scale,
             area.getCenterY() - (xy[1] - m.viewCentre[1]) * scale };
}

void ManifoldView::paint (yup::Graphics& g)
{
    const auto bounds = getLocalBounds();
    g.setFillColor (theme::panel);
    g.fillRoundedRect (bounds, 14.0f);

    theme::drawText (g, "SHARED MANIFOLD", theme::font (11.0f), { bounds.getX() + 16.0f, bounds.getY() + 10.0f, 200.0f, 14.0f },
                     theme::faint, yup::Justification::centerLeft);
    theme::drawText (g, "target PC1 / PC2", theme::font (11.0f), { bounds.getRight() - 216.0f, bounds.getY() + 10.0f, 200.0f, 14.0f },
                     theme::faint, yup::Justification::centerRight);

    const auto area = bounds.reduced (24.0f, 34.0f).translated (0.0f, 6.0f);

    // Crosshair and rings
    g.setStrokeColor (theme::hairline);
    g.setStrokeWidth (1.0f);
    g.strokeLine (area.getX(), area.getCenterY(), area.getRight(), area.getCenterY());
    g.strokeLine (area.getCenterX(), area.getY(), area.getCenterX(), area.getBottom());
    const float ringRadius = 0.5f * std::min (area.getWidth(), area.getHeight());
    for (const float fraction : { 0.33f, 0.66f, 1.0f })
        strokeCircle (g, area.getCenter(), ringRadius * fraction);

    if (! solve.ok)
    {
        const auto anchors = processor.getAnchors();
        const auto line1 = solve.message.empty() ? yup::String ("Capture at least 3 anchors") : yup::String (solve.message.c_str());
        theme::drawText (g, line1, theme::font (18.0f), area.withSizeKeepingCenter (area.getWidth(), 26.0f).translated (0.0f, -14.0f), theme::dim);
        theme::drawText (g, yup::String (static_cast<int> (anchors.size())) + " captured", theme::font (13.0f),
                         area.withSizeKeepingCenter (area.getWidth(), 20.0f).translated (0.0f, 14.0f), theme::faint);
    }
    else
    {
        // Residuals first, then the anchors over them
        g.setStrokeWidth (1.5f);
        for (size_t i = 0; i < solve.targetPoints.size(); ++i)
        {
            g.setStrokeColor (theme::violet.withAlpha (0.55f));
            g.strokeLine (toScreen (solve.alignedPoints[i], area), toScreen (solve.targetPoints[i], area));
        }
        for (size_t i = 0; i < solve.targetPoints.size(); ++i)
        {
            const auto t = toScreen (solve.targetPoints[i], area);
            const auto a = toScreen (solve.alignedPoints[i], area);
            g.setFillColor (theme::target);
            fillCircle (g, t, 5.5f);
            g.setStrokeColor (theme::source);
            g.setStrokeWidth (2.0f);
            strokeCircle (g, a, 4.5f);
            theme::drawText (g, yup::String (static_cast<int> (i) + 1), theme::font (10.0f), { t.getX() + 6.0f, t.getY() - 15.0f, 24.0f, 12.0f },
                             theme::dim, yup::Justification::centerLeft);
        }

        // The live source: a fading trail and a glowing cursor
        if (live.mapping)
        {
            for (size_t i = 1; i < trail.size(); ++i)
            {
                const float age = static_cast<float> (i) / static_cast<float> (trail.size());
                g.setStrokeColor (theme::source.withAlpha (0.6f * age));
                g.setStrokeWidth (1.0f + 2.0f * age);
                g.strokeLine (toScreen (trail[i - 1], area), toScreen (trail[i], area));
            }
            const auto c = toScreen (live.xy, area);
            const float alpha = live.sourceOpen ? 1.0f : 0.35f;
            for (const auto& [radius, a] : { std::pair { 22.0f, 0.06f }, std::pair { 14.0f, 0.12f }, std::pair { 9.0f, 0.25f } })
            {
                g.setFillColor (theme::source.withAlpha (a * alpha));
                fillCircle (g, c, radius);
            }
            g.setFillColor (yup::Color (0xffffffff).withAlpha (alpha));
            fillCircle (g, c, 4.0f);
        }
    }

    // Legend
    auto legend = yup::Rectangle<float> (bounds.getX() + 16.0f, bounds.getBottom() - 24.0f, bounds.getWidth() - 32.0f, 14.0f);
    g.setFillColor (theme::target);
    fillCircle (g, { legend.getX() + 5.0f, legend.getCenterY() }, 4.0f);
    theme::drawText (g, "target anchor", theme::font (11.0f), legend.withTrimmedLeft (14.0f).withWidth (90.0f), theme::dim, yup::Justification::centerLeft);
    g.setStrokeColor (theme::source);
    g.setStrokeWidth (2.0f);
    strokeCircle (g, { legend.getX() + 114.0f, legend.getCenterY() }, 3.5f);
    theme::drawText (g, "aligned source", theme::font (11.0f), legend.withTrimmedLeft (123.0f).withWidth (90.0f), theme::dim, yup::Justification::centerLeft);
    g.setStrokeColor (theme::violet);
    g.strokeLine (legend.getX() + 218.0f, legend.getCenterY(), legend.getX() + 232.0f, legend.getCenterY());
    theme::drawText (g, "residual", theme::font (11.0f), legend.withTrimmedLeft (238.0f).withWidth (60.0f), theme::dim, yup::Justification::centerLeft);
    g.setFillColor (theme::source);
    fillCircle (g, { legend.getX() + 312.0f, legend.getCenterY() }, 4.0f);
    theme::drawText (g, "live source", theme::font (11.0f), legend.withTrimmedLeft (320.0f).withWidth (80.0f), theme::dim, yup::Justification::centerLeft);
}

//==============================================================================
AnchorBank::AnchorBank (ProcrustesProcessor& p)
    : yup::Component ("AnchorBank")
    , processor (p)
    , capturePair ("Capture Pair", theme::source)
    , captureSource ("1  Source", theme::source)
    , captureTarget ("2  Target", theme::target)
    , clearAll ("Clear All", theme::bad)
{
    setOpaque (false);
    capturePair.onClick = [this] { processor.capture (CaptureKind::pair); };
    captureSource.onClick = [this] { processor.capture (CaptureKind::source); };
    captureTarget.onClick = [this] { processor.capture (CaptureKind::target); };
    clearAll.onClick = [this] { processor.clearAnchors(); };
    for (auto* b : { &capturePair, &captureSource, &captureTarget, &clearAll })
        addAndMakeVisible (*b);
}

void AnchorBank::resized()
{
    auto area = getLocalBounds().reduced (14.0f, 12.0f);
    area.removeFromTop (20.0f);
    capturePair.setBounds (area.removeFromTop (44.0f));
    area.removeFromTop (8.0f);
    auto row = area.removeFromTop (32.0f);
    captureSource.setBounds (row.removeFromLeft (row.getWidth() * 0.5f - 4.0f));
    row.removeFromLeft (8.0f);
    captureTarget.setBounds (row);
    clearAll.setBounds (getLocalBounds().reduced (14.0f, 12.0f).removeFromBottom (28.0f));
}

yup::Rectangle<float> AnchorBank::getListArea() const
{
    auto area = getLocalBounds().reduced (14.0f, 12.0f);
    area.removeFromTop (20.0f + 44.0f + 8.0f + 32.0f + 30.0f);
    area.removeFromBottom (28.0f + 10.0f);
    return area;
}

yup::Rectangle<float> AnchorBank::rowBounds (int index) const
{
    const auto list = getListArea();
    return { list.getX(), list.getY() + static_cast<float> (index) * rowHeight - scroll, list.getWidth(), rowHeight - 4.0f };
}

yup::Rectangle<float> AnchorBank::recaptureBounds (yup::Rectangle<float> row) const
{
    return { row.getRight() - 52.0f, row.getY() + 2.0f, 22.0f, row.getHeight() - 4.0f };
}

yup::Rectangle<float> AnchorBank::deleteBounds (yup::Rectangle<float> row) const
{
    return { row.getRight() - 26.0f, row.getY() + 2.0f, 22.0f, row.getHeight() - 4.0f };
}

void AnchorBank::refresh (const Telemetry& telemetry)
{
    if (processor.getChangeCount() != seenChange)
    {
        seenChange = processor.getChangeCount();
        anchors = processor.getAnchors();
        const float maxScroll = std::max (0.0f, static_cast<float> (anchors.size()) * rowHeight - getListArea().getHeight());
        scroll = std::clamp (scroll, 0.0f, maxScroll);
    }

    const bool params = processor.getMode() == TargetMode::parameters;
    const bool capturing = telemetry.captureProgress >= 0.0f;
    if (! capturing)
        recapturing = -1;

    capturePair.setProgress (capturing && recapturing < 0 ? telemetry.captureProgress : -1.0f);
    captureTarget.setLit (processor.isSourceLatched());
    captureTarget.setLabel (params ? "2  Target (values)" : "2  Target");
    captureSource.setActive (telemetry.sourceOpen || capturing);
    capturePair.setActive (telemetry.sourceOpen || capturing);
    repaint();
}

void AnchorBank::paint (yup::Graphics& g)
{
    const auto bounds = getLocalBounds();
    g.setFillColor (theme::panel);
    g.fillRoundedRect (bounds, 14.0f);

    const bool params = processor.getMode() == TargetMode::parameters;
    theme::drawText (g, params ? "ANCHOR BANK  /  MODE B" : "ANCHOR BANK  /  MODE A", theme::font (11.0f),
                     { bounds.getX() + 16.0f, bounds.getY() + 10.0f, bounds.getWidth() - 32.0f, 14.0f }, theme::faint, yup::Justification::centerLeft);

    auto list = getListArea();
    auto header = list.withHeight (20.0f).translated (0.0f, -26.0f);
    theme::drawText (g, yup::String (static_cast<int> (anchors.size())) + (anchors.size() == 1 ? " anchor" : " anchors"),
                     theme::font (13.0f), header, theme::dim, yup::Justification::centerLeft);
    theme::drawText (g, params ? "src   targets" : "src   tgt", theme::font (11.0f), header.withTrimmedRight (56.0f), theme::faint,
                     yup::Justification::centerRight);

    if (anchors.empty())
    {
        theme::drawText (g, params ? "Set the target values, play,\nthen Capture Pair" : "Play source and sidechain,\nthen Capture Pair",
                         theme::font (13.0f), list.withHeight (60.0f), theme::faint);
        return;
    }

    const auto saved = g.saveState();
    g.setClipPath (list);
    const int dims = processor.getTargetDims();
    for (int i = 0; i < static_cast<int> (anchors.size()); ++i)
    {
        const auto row = rowBounds (i);
        if (row.getBottom() < list.getY() || row.getY() > list.getBottom())
            continue;
        const auto& anchor = anchors[static_cast<size_t> (i)];

        g.setFillColor (i == recapturing ? theme::panelRaised.brighter (0.2f) : theme::panelRaised);
        g.fillRoundedRect (row, 6.0f);
        theme::drawText (g, "#" + yup::String (i + 1), theme::font (12.0f), row.withWidth (36.0f).translated (8.0f, 0.0f), theme::dim,
                         yup::Justification::centerLeft);

        // Source level, then the target level or values
        auto bars = row.withTrimmedLeft (46.0f).withTrimmedRight (60.0f).reduced (0.0f, 8.0f);
        const auto sourceBar = bars.removeFromLeft (bars.getWidth() * 0.4f).withTrimmedRight (6.0f);
        g.setFillColor (theme::track);
        g.fillRoundedRect (sourceBar, 2.0f);
        g.setFillColor (theme::source);
        g.fillRoundedRect (sourceBar.withWidth (sourceBar.getWidth() * dbToUnit (anchor.sourceDb)), 2.0f);

        if (params)
        {
            const float w = bars.getWidth() / static_cast<float> (std::max (1, dims));
            for (int d = 0; d < dims; ++d)
            {
                const float v = std::clamp (anchor.target[static_cast<size_t> (d)], 0.0f, 1.0f);
                const auto cell = yup::Rectangle<float> (bars.getX() + static_cast<float> (d) * w, row.getY() + 5.0f, std::max (1.0f, w - 1.0f), row.getHeight() - 10.0f);
                g.setFillColor (theme::track);
                g.fillRect (cell);
                g.setFillColor (theme::target);
                g.fillRect (cell.withTrimmedTop (cell.getHeight() * (1.0f - v)));
            }
        }
        else
        {
            g.setFillColor (theme::track);
            g.fillRoundedRect (bars, 2.0f);
            g.setFillColor (theme::target);
            g.fillRoundedRect (bars.withWidth (bars.getWidth() * dbToUnit (anchor.targetDb)), 2.0f);
        }

        // Recapture: a circular arrow. Delete: a cross.
        const auto rc = recaptureBounds (row);
        const auto c = rc.getCenter();
        g.setStrokeColor (theme::dim);
        g.setStrokeWidth (1.6f);
        yup::Path arrow;
        const float r = 5.0f;
        for (int s = 0; s <= 12; ++s)
        {
            const float angle = 0.6f + 4.9f * static_cast<float> (s) / 12.0f;
            const yup::Point<float> p { c.getX() + r * std::cos (angle), c.getY() + r * std::sin (angle) };
            if (s == 0)
                arrow.moveTo (p);
            else
                arrow.lineTo (p);
        }
        g.strokePath (arrow);
        const yup::Point<float> tip { c.getX() + r * std::cos (5.5f), c.getY() + r * std::sin (5.5f) };
        g.strokeLine (tip, tip.translated (-3.5f, -0.5f));
        g.strokeLine (tip, tip.translated (0.5f, 3.5f));

        const auto dc = deleteBounds (row).getCenter();
        g.setStrokeColor (theme::bad.withAlpha (0.8f));
        g.strokeLine (dc.translated (-4.0f, -4.0f), dc.translated (4.0f, 4.0f));
        g.strokeLine (dc.translated (-4.0f, 4.0f), dc.translated (4.0f, -4.0f));
    }
}

void AnchorBank::mouseDown (const yup::MouseEvent& event)
{
    const auto position = event.getPosition();
    if (! getListArea().contains (position))
        return;
    for (int i = 0; i < static_cast<int> (anchors.size()); ++i)
    {
        const auto row = rowBounds (i);
        if (! row.contains (position))
            continue;
        if (recaptureBounds (row).contains (position))
        {
            recapturing = i;
            processor.capture (CaptureKind::pair, i);
        }
        else if (deleteBounds (row).contains (position))
        {
            processor.removeAnchor (i);
        }
        return;
    }
}

bool AnchorBank::mouseWheel (const yup::MouseEvent&, const yup::MouseWheelData& wheel)
{
    const float maxScroll = std::max (0.0f, static_cast<float> (anchors.size()) * rowHeight - getListArea().getHeight());
    scroll = std::clamp (scroll - wheel.getDeltaY() * 60.0f, 0.0f, maxScroll);
    repaint();
    return true;
}

//==============================================================================
MeterStrip::MeterStrip (ProcrustesProcessor& p)
    : yup::Component ("MeterStrip")
    , processor (p)
{
    setOpaque (false);
}

void MeterStrip::refresh (const Telemetry& telemetry)
{
    live = telemetry;
    repaint();
}

yup::Rectangle<float> MeterStrip::meterBounds (int index) const
{
    const auto area = getLocalBounds().reduced (6.0f, 0.0f).withTrimmedTop (20.0f).withTrimmedBottom (18.0f);
    const float w = area.getWidth() / static_cast<float> (maxDims);
    return { area.getX() + static_cast<float> (index) * w + 3.0f, area.getY(), w - 6.0f, area.getHeight() };
}

void MeterStrip::paint (yup::Graphics& g)
{
    const bool params = processor.getMode() == TargetMode::parameters;
    const int active = processor.getTargetDims();
    const bool midi = processor.midiOut->getValue() >= 0.5f;
    const int firstCc = static_cast<int> (std::lround (processor.firstCc->getValue()));

    theme::drawText (g, params ? "MAPPED OUTPUTS  (drag the white marks to set the target values)" : "MAPPED OUTPUTS", theme::font (11.0f),
                     getLocalBounds().withHeight (14.0f).translated (6.0f, 0.0f), theme::faint, yup::Justification::centerLeft);

    for (int i = 0; i < maxDims; ++i)
    {
        const auto d = static_cast<size_t> (i);
        const auto m = meterBounds (i);
        const bool on = i < active;
        g.setFillColor (theme::track.withAlpha (on ? 1.0f : 0.4f));
        g.fillRoundedRect (m, 3.0f);
        if (on && live.mapping)
        {
            const float v = std::clamp (live.output[d], 0.0f, 1.0f);
            g.setFillColor (theme::outputColor (i));
            g.fillRoundedRect (m.withTrimmedTop (m.getHeight() * (1.0f - v)), 3.0f);
        }
        if (on && params)
        {
            const float y = m.getBottom() - m.getHeight() * processor.targetValue[d]->getValue();
            g.setStrokeColor (yup::Color (0xffffffff));
            g.setStrokeWidth (2.0f);
            g.strokeLine (m.getX() - 2.0f, y, m.getRight() + 2.0f, y);
        }
        const auto label = midi && firstCc + i <= 119 ? "CC" + yup::String (firstCc + i) : yup::String (i + 1);
        theme::drawText (g, label, theme::font (10.0f), { m.getX() - 4.0f, m.getBottom() + 3.0f, m.getWidth() + 8.0f, 13.0f },
                         on ? theme::dim : theme::faint);
    }
}

void MeterStrip::setTargetFromMouse (yup::Point<float> position)
{
    if (dragging < 0)
        return;
    const auto m = meterBounds (dragging);
    const float v = std::clamp ((m.getBottom() - position.getY()) / m.getHeight(), 0.0f, 1.0f);
    processor.targetValue[static_cast<size_t> (dragging)]->setValueNotifyingHost (v);
    repaint();
}

void MeterStrip::mouseDown (const yup::MouseEvent& event)
{
    if (processor.getMode() != TargetMode::parameters)
        return;
    for (int i = 0; i < processor.getTargetDims(); ++i)
    {
        if (meterBounds (i).enlarged (3.0f, 6.0f).contains (event.getPosition()))
        {
            dragging = i;
            processor.targetValue[static_cast<size_t> (i)]->beginChangeGesture();
            setTargetFromMouse (event.getPosition());
            return;
        }
    }
}

void MeterStrip::mouseDrag (const yup::MouseEvent& event)
{
    setTargetFromMouse (event.getPosition());
}

void MeterStrip::mouseUp (const yup::MouseEvent&)
{
    if (dragging >= 0)
        processor.targetValue[static_cast<size_t> (dragging)]->endChangeGesture();
    dragging = -1;
}

//==============================================================================
TextField::TextField()
    : yup::TextEditor ("TextField")
{
    setMultiLine (false);
}

bool TextField::keyDown (const yup::KeyPress& key, const yup::Point<float>& position)
{
    if (key.getKey() == yup::KeyPress::enterKey)
    {
        if (onCommit)
            onCommit();
        return true;
    }
    return yup::TextEditor::keyDown (key, position);
}

void TextField::focusLost()
{
    yup::TextEditor::focusLost();
    if (onCommit)
        onCommit();
}

} // namespace procrustes::ui
