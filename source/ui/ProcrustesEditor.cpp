/*
    ProcrustesTimbre - real-time orthogonal Procrustes timbre mapping
    Copyright (c) 2026 ProcrustesTimbre contributors. MIT License, see LICENSE.
*/

#include "ui/ProcrustesEditor.h"

#include <algorithm>
#include <cmath>

namespace procrustes
{

namespace
{
constexpr float headerHeight = 58.0f;
constexpr float controlsHeight = 112.0f;
constexpr float footerHeight = 168.0f;
constexpr float bankWidth = 300.0f;
constexpr float margin = 12.0f;
} // namespace

ProcrustesEditor::Content::Content (ProcrustesEditor& editor, ProcrustesProcessor& p)
    : yup::Component ("ProcrustesContent")
    , processor (p)
    , gate (editor, p.gate, "Gate", theme::warn)
    , smooth (editor, p.smooth, "Smoothing", theme::good)
    , rank (editor, p.rank, "PCA Rank", theme::violet)
    , fftSize (editor, p.fftSize, "FFT", theme::dim)
    , hopSize (editor, p.hopSize, "Hop", theme::dim)
    , midiChannel (editor, p.midiChannel, "Channel", theme::dim)
    , firstCc (editor, p.firstCc, "First CC", theme::dim)
    , targetDims (editor, p.targetDims, "Target Dims", theme::target)
    , proper (editor, p.proper, "Rotation", "O(k)", "SO(k)", theme::violet)
    , standardize (editor, p.standardize, "Standardize", "Off", "On", theme::good)
    , mode (editor, p.mode, "Target", "Sidechain", "Params", theme::target)
    , extras (editor, p.extras, "Descriptors", "13 MFCC", "16", theme::warn)
    , midiOut (editor, p.midiOut, "MIDI CC out", "Off", "On", theme::source)
    , oscOut (editor, p.oscOut, "OSC out", "Off", "On", theme::source)
    , outputShape (editor, p.outputShape, "Output", "Clip", "Soft", theme::good)
    , saveButton ("Save JSON", theme::dim)
    , loadButton ("Load JSON", theme::dim)
    , manifold (p)
    , bank (p)
    , meters (p)
{
    setOpaque (true);
    for (auto* c : std::initializer_list<yup::Component*> { &gate, &smooth, &rank, &fftSize, &hopSize, &midiChannel, &firstCc, &targetDims,
                                                           &proper, &standardize, &mode, &extras, &midiOut, &oscOut, &outputShape,
                                                           &saveButton, &loadButton, &manifold, &bank, &meters, &oscField })
        addAndMakeVisible (*c);

    saveButton.onClick = [this] { save(); };
    loadButton.onClick = [this] { load(); };

    using Style = yup::TextEditor::Style;
    oscField.setFont (theme::font (13.0f));
    oscField.setColor (Style::backgroundColorId, theme::panelRaised);
    oscField.setColor (Style::outlineColorId, theme::hairline);
    oscField.setColor (Style::focusedOutlineColorId, theme::source);
    oscField.setColor (Style::textColorId, theme::text);
    oscField.setColor (Style::caretColorId, theme::source);
    oscField.setColor (Style::selectionColorId, theme::source.withAlpha (0.35f));
    oscField.setText (p.getOscHost() + ":" + yup::String (p.getOscPort()), yup::dontSendNotification);
    oscField.onCommit = [this] { commitOscField(); };
}

void ProcrustesEditor::Content::resized()
{
    auto bounds = getLocalBounds();
    bounds.removeFromTop (headerHeight);

    // ==== Analysis and solve controls
    auto controls = bounds.removeFromTop (controlsHeight).reduced (margin + 10.0f, 4.0f);
    for (auto* knob : { &gate, &smooth, &rank, &fftSize, &hopSize })
    {
        knob->setBounds (controls.removeFromLeft (82.0f));
        controls.removeFromLeft (6.0f);
    }
    controls.removeFromLeft (18.0f);
    auto buttons = controls.removeFromRight (110.0f).reduced (0.0f, 16.0f);
    saveButton.setBounds (buttons.removeFromTop (buttons.getHeight() * 0.5f - 4.0f));
    buttons.removeFromTop (8.0f);
    loadButton.setBounds (buttons);
    controls.removeFromRight (18.0f);
    const float switchWidth = (controls.getWidth() - 16.0f) * 0.5f;
    auto left = controls.removeFromLeft (switchWidth);
    controls.removeFromLeft (16.0f);
    auto right = controls;
    left.reduce (0.0f, 6.0f);
    right.reduce (0.0f, 6.0f);
    proper.setBounds (left.removeFromTop (left.getHeight() * 0.5f - 3.0f));
    left.removeFromTop (6.0f);
    standardize.setBounds (left);
    mode.setBounds (right.removeFromTop (right.getHeight() * 0.5f - 3.0f));
    right.removeFromTop (6.0f);
    extras.setBounds (right);

    // ==== Outputs and routing along the bottom
    auto footer = bounds.removeFromBottom (footerHeight).reduced (margin + 10.0f, 12.0f);
    meters.setBounds (footer.removeFromLeft (560.0f));
    footer.removeFromLeft (20.0f);
    for (auto* knob : { &targetDims, &midiChannel, &firstCc })
    {
        knob->setBounds (footer.removeFromLeft (76.0f).withTrimmedTop (12.0f));
        footer.removeFromLeft (4.0f);
    }
    footer.removeFromLeft (12.0f);
    auto switches = footer.reduced (0.0f, 6.0f);
    auto column1 = switches.removeFromLeft (switches.getWidth() * 0.5f - 6.0f);
    switches.removeFromLeft (12.0f);
    auto column2 = switches;
    midiOut.setBounds (column1.removeFromTop (48.0f));
    column1.removeFromTop (14.0f);
    oscOut.setBounds (column1.removeFromTop (48.0f));
    outputShape.setBounds (column2.removeFromTop (48.0f));
    column2.removeFromTop (14.0f);
    column2.removeFromTop (15.0f);
    oscField.setBounds (column2.removeFromTop (30.0f));

    // ==== The manifold and the anchor bank
    auto middle = bounds.reduced (margin, 0.0f);
    bank.setBounds (middle.removeFromRight (bankWidth));
    middle.removeFromRight (margin);
    manifold.setBounds (middle);
}

void ProcrustesEditor::Content::refresh()
{
    const auto& telemetry = processor.getLatestTelemetry();
    if (processor.getChangeCount() != seenChange)
    {
        seenChange = processor.getChangeCount();
        solve = processor.getSolveResult();
    }
    manifold.refresh (solve, telemetry);
    bank.refresh (telemetry);
    meters.refresh (telemetry);

    // Controls that do nothing in the current mode are dimmed
    const bool params = processor.getMode() == TargetMode::parameters;
    targetDims.setDimmed (! params);
    const bool midi = processor.midiOut->getValue() >= 0.5f;
    midiChannel.setDimmed (! midi);
    firstCc.setDimmed (! midi && ! params);
    repaint();
}

void ProcrustesEditor::Content::paint (yup::Graphics& g)
{
    const auto bounds = getLocalBounds();
    g.setFillColor (theme::background);
    g.fillAll();

    // Panels behind the controls row and the footer
    g.setFillColor (theme::panel);
    g.fillRoundedRect (margin, headerHeight, bounds.getWidth() - 2.0f * margin, controlsHeight, 14.0f);
    g.fillRoundedRect (margin, bounds.getBottom() - footerHeight + 4.0f, bounds.getWidth() - 2.0f * margin, footerHeight - 16.0f, 14.0f);

    // Header: the name, then the solve readouts and the last message
    auto header = yup::Rectangle<float> (bounds.getX() + 24.0f, 0.0f, bounds.getWidth() - 48.0f, headerHeight);
    theme::drawText (g, "PROCRUSTES TIMBRE", theme::font (23.0f), header.removeFromLeft (250.0f), theme::text, yup::Justification::centerLeft);
    theme::drawText (g, "closed-form orthogonal timbre mapping", theme::font (13.0f), header.removeFromLeft (260.0f), theme::faint,
                     yup::Justification::centerLeft);

    auto readout = header.reduced (0.0f, 9.0f);
    auto topLine = readout.removeFromTop (readout.getHeight() * 0.55f);
    if (solve.ok)
    {
        const auto qualityPercent = static_cast<int> (std::lround (solve.quality * 100.0));
        const auto qualityColor = solve.quality > 0.8 ? theme::good : (solve.quality > 0.5 ? theme::warn : theme::bad);
        const auto stats = "k = " + yup::String (solve.rank) + "    s = " + yup::String (solve.scale, 2)
                         + "    residual " + yup::String (solve.residual, 2)
                         + "    solve " + yup::String (static_cast<int> (std::lround (solve.solveMicros))) + " \xc2\xb5s    ";
        theme::drawText (g, "ALIGNMENT " + yup::String (qualityPercent) + "%", theme::font (16.0f), topLine.removeFromRight (150.0f), qualityColor,
                         yup::Justification::centerRight);
        theme::drawText (g, stats, theme::font (12.0f), topLine, theme::dim, yup::Justification::centerRight);
    }
    else
    {
        theme::drawText (g, "NOT ALIGNED", theme::font (16.0f), topLine, theme::faint, yup::Justification::centerRight);
    }
    theme::drawText (g, processor.getStatusMessage(), theme::font (11.0f), readout, theme::faint, yup::Justification::centerRight);

    // OSC target caption
    if (const auto field = oscField.getBounds(); field.getWidth() > 0.0f)
        theme::drawText (g, "OSC HOST:PORT", theme::font (10.0f), field.withHeight (13.0f).translated (0.0f, -15.0f), theme::dim,
                         yup::Justification::centerLeft);
}

void ProcrustesEditor::Content::commitOscField()
{
    const auto text = oscField.getText().trim();
    const auto host = text.upToLastOccurrenceOf (":", false, false).trim();
    const int port = text.fromLastOccurrenceOf (":", false, false).getIntValue();
    if (host.isNotEmpty() && port > 0 && port <= 65535)
        processor.setOscTarget (host, port);
    oscField.setText (processor.getOscHost() + ":" + yup::String (processor.getOscPort()), yup::dontSendNotification);
}

void ProcrustesEditor::Content::save()
{
    chooser = yup::FileChooser::create ("Save the ProcrustesTimbre setup",
                                        yup::File::getSpecialLocation (yup::File::userDocumentsDirectory).getChildFile ("ProcrustesTimbre.json"),
                                        "*.json");
    chooser->browseForFileToSave ([this] (bool ok, const yup::Array<yup::File>& files)
                                  {
                                      if (ok && ! files.isEmpty())
                                      {
                                          auto file = files[0];
                                          if (! file.hasFileExtension ("json"))
                                              file = file.withFileExtension ("json");
                                          file.replaceWithText (processor.toJson());
                                      }
                                  },
                                  true);
}

void ProcrustesEditor::Content::load()
{
    chooser = yup::FileChooser::create ("Load a ProcrustesTimbre setup",
                                        yup::File::getSpecialLocation (yup::File::userDocumentsDirectory), "*.json");
    chooser->browseForFileToOpen ([this] (bool ok, const yup::Array<yup::File>& files)
                                  {
                                      if (ok && ! files.isEmpty())
                                          processor.fromJson (files[0].loadFileAsString());
                                      oscField.setText (processor.getOscHost() + ":" + yup::String (processor.getOscPort()),
                                                        yup::dontSendNotification);
                                  });
}

//==============================================================================
ProcrustesEditor::ProcrustesEditor (ProcrustesProcessor& p)
    : processor (p)
{
    setOpaque (true);
    content = std::make_unique<Content> (*this, processor);
    addAndMakeVisible (*content);
    startParameterListening (processor);
    setSize (getPreferredSize().to<float>());
}

ProcrustesEditor::~ProcrustesEditor()
{
    stopParameterListening();
}

void ProcrustesEditor::resized()
{
    const auto design = getPreferredSize().to<float>();
    const float scale = std::max (0.1f, std::min (getWidth() / design.getWidth(), getHeight() / design.getHeight()));
    content->setBounds ({ (getWidth() - design.getWidth() * scale) * 0.5f, (getHeight() - design.getHeight() * scale) * 0.5f,
                          design.getWidth(), design.getHeight() });
    content->setTransform (yup::AffineTransform::scaling (scale));
}

void ProcrustesEditor::paint (yup::Graphics& g)
{
    g.setFillColor (theme::background);
    g.fillAll();
}

void ProcrustesEditor::refreshDisplay (double)
{
    content->refresh();
}

//==============================================================================
yup::AudioProcessorEditor* ProcrustesProcessor::createEditor()
{
    return new ProcrustesEditor (*this);
}

} // namespace procrustes
